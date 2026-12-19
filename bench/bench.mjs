/**
 * Benchmark harness: compares the C++ epoll server against the from-scratch
 * Node.js server and Node's built-in http module using autocannon.
 *
 * Environment overrides:
 *   DURATION_MS   per-run duration (default 5000)
 *   WARMUP_MS     warm-up duration (default 1000)
 *   CONNECTIONS   comma-separated concurrency levels (default 10,50,100,200)
 *   REPS          repetitions per level (default 2)
 *   ROUTES        comma-separated routes (default /json,/static/index.html)
 *   CPP_THREADS   reactor threads for the C++ server (default 1)
 *   SERVERS       comma-separated subset of cpp,cpp-multi,from-scratch,node:http
 */

import { spawn } from 'node:child_process';
import { createRequire } from 'node:module';
import net from 'node:net';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const NODE_ROOT = path.resolve(ROOT, '../http-server-js-raw');
const require = createRequire(import.meta.url);
const autocannon = require(path.join(NODE_ROOT, 'node_modules/autocannon'));

const DURATION = int('DURATION_MS', 5_000);
const WARMUP = int('WARMUP_MS', 1_000);
const CONNECTIONS = (process.env.CONNECTIONS || '10,50,100,200').split(',').map(Number);
const REPS = int('REPS', 2);
const ROUTES = (process.env.ROUTES || '/json,/static/index.html').split(',');
const CPP_THREADS = int('CPP_THREADS', 1);
const SERVERS = (process.env.SERVERS || 'cpp,cpp-multi,from-scratch,node:http').split(',');
const RESULTS_DIR = path.join(ROOT, 'results');

function int(name, fallback) {
  const v = Number(process.env[name]);
  return Number.isFinite(v) && v > 0 ? Math.floor(v) : fallback;
}

function freePort() {
  return new Promise((resolve, reject) => {
    const s = net.createServer();
    s.once('error', reject);
    s.listen(0, '127.0.0.1', () => {
      const { port } = s.address();
      s.close(() => resolve(port));
    });
  });
}

function waitForPort(port, timeout = 8000) {
  return new Promise((resolve, reject) => {
    const start = Date.now();
    const attempt = () => {
      const s = net.connect(port, '127.0.0.1');
      s.once('connect', () => { s.destroy(); resolve(); });
      s.once('error', () => {
        s.destroy();
        if (Date.now() - start > timeout) reject(new Error('server did not start'));
        else setTimeout(attempt, 25);
      });
    };
    attempt();
  });
}

async function startServer(kind) {
  const port = await freePort();
  const env = { ...process.env, PORT: String(port), HOST: '127.0.0.1' };
  let child;
  let cwd = ROOT;
  if (kind === 'cpp' || kind === 'cpp-multi') {
    env.THREADS = String(kind === 'cpp-multi' ? os.cpus().length : CPP_THREADS);
    env.STATIC_DIR = path.join(ROOT, 'public');
    child = spawn(path.join(ROOT, 'http_server'), [], { cwd, env, stdio: ['ignore', 'pipe', 'pipe'] });
  } else if (kind === 'from-scratch') {
    cwd = NODE_ROOT;
    env.WORKERS = '1';
    child = spawn(process.execPath, ['src/master.js'], { cwd, env, stdio: ['ignore', 'pipe', 'pipe'] });
  } else if (kind === 'node:http') {
    cwd = NODE_ROOT;
    child = spawn(process.execPath, ['bench/baseline-http.js'], { cwd, env, stdio: ['ignore', 'pipe', 'pipe'] });
  } else {
    throw new Error(`unknown server: ${kind}`);
  }

  let stderr = '';
  child.stderr.on('data', (d) => { stderr += d.toString(); });
  try {
    await waitForPort(port);
    return { kind, child, port, stderr: () => stderr };
  } catch (err) {
    child.kill('SIGKILL');
    throw new Error(`${kind} failed to start: ${err.message}\n${stderr}`);
  }
}

async function stopServer(server) {
  if (!server || server.child.exitCode !== null) return;
  server.child.kill('SIGTERM');
  await new Promise((resolve) => {
    const timer = setTimeout(() => { server.child.kill('SIGKILL'); resolve(); }, 3000);
    server.child.once('exit', () => { clearTimeout(timer); resolve(); });
  });
}

async function measure(port, route, connections) {
  const result = await autocannon({
    url: `http://127.0.0.1:${port}${route}`,
    connections,
    duration: DURATION / 1000,
    warmup: WARMUP / 1000,
    pipelining: 1,
    timeout: 10,
  });
  return {
    throughput: result.requests.average,
    p50: result.latency.p50,
    p99: result.latency.p99,
    max: result.latency.max,
    avg: result.latency.average,
    errors: result.errors,
    non2xx: result.non2xx,
    timeouts: result.timeouts,
  };
}

function median(values) {
  const sorted = [...values].sort((a, b) => a - b);
  return sorted[Math.floor(sorted.length / 2)];
}

function summarize(reps) {
  return {
    throughput: Math.round(median(reps.map((r) => r.throughput))),
    p50: median(reps.map((r) => r.p50)),
    p99: median(reps.map((r) => r.p99)),
    max: Math.round(median(reps.map((r) => r.max))),
    avg: median(reps.map((r) => r.avg)),
    errors: Math.round(median(reps.map((r) => r.errors))),
    non2xx: Math.round(median(reps.map((r) => r.non2xx))),
    timeouts: Math.round(median(reps.map((r) => r.timeouts))),
  };
}

function markdownTable(results) {
  const lines = [
    '| Server | Route | Connections | Req/s (median) | Avg ms | p50 ms | p99 ms | Max ms | Errors | Non-2xx |',
    '|---|---|---:|---:|---:|---:|---:|---:|---:|---:|',
  ];
  for (const row of results) {
    const m = row.m;
    lines.push(`| ${row.server} | \`${row.route}\` | ${row.connections} | ${m.throughput.toLocaleString()} | ${m.avg.toFixed(2)} | ${m.p50.toFixed(2)} | ${m.p99.toFixed(2)} | ${m.max} | ${m.errors} | ${m.non2xx} |`);
  }
  return lines.join('\n');
}

async function main() {
  console.log('Starting servers…');
  const servers = new Map();
  for (const kind of SERVERS) {
    servers.set(kind, await startServer(kind));
  }
  const results = [];

  try {
    for (const route of ROUTES) {
      for (const connections of CONNECTIONS) {
        for (const kind of SERVERS) {
          const server = servers.get(kind);
          const reps = [];
          for (let i = 0; i < REPS; ++i) {
            process.stdout.write(`  ${kind} ${route} c=${connections} rep ${i + 1}/${REPS}… `);
            const r = await measure(server.port, route, connections);
            reps.push(r);
            console.log(`${r.throughput.toFixed(0)} req/s`);
          }
          results.push({ server: kind, route, connections, m: summarize(reps) });
        }
      }
    }
  } finally {
    await Promise.all([...servers.values()].map(stopServer));
  }

  const system = [
    `Date: ${new Date().toISOString()}`,
    `Node: ${process.version}`,
    `g++: ${(await import('node:child_process')).execSync('g++ --version | head -1').toString().trim()}`,
    `CPU: ${os.cpus()[0]?.model || 'unknown'} (${os.cpus().length} logical cores)`,
    `RAM: ${(os.totalmem() / 1024 ** 3).toFixed(1)} GiB`,
    `OS: ${os.platform()} ${os.release()}`,
    `Duration: ${DURATION / 1000}s/run, ${WARMUP / 1000}s warm-up, ${REPS} reps (median)`,
    `C++ reactor threads (cpp): ${CPP_THREADS}, (cpp-multi): ${os.cpus().length}`,
  ].join('\n');

  const table = markdownTable(results);
  const report = `# Benchmark Results\n\n## System\n\n\`\`\`\n${system}\n\`\`\`\n\n## Results\n\n${table}\n\n## Notes\n\n- \`cpp\` uses 1 reactor thread; \`cpp-multi\` uses SO_REUSEPORT with one epoll reactor per logical core; Node servers use 1 worker for a fair single-core comparison.\n- Routes: \`/json\` (no disk I/O) and \`/static/index.html\` (cached static file).\n- \`req/s\` is requests per second; latency values are in milliseconds.\n- Errors / non-2xx are absolute counts reported by autocannon.\n`;

  fs.mkdirSync(RESULTS_DIR, { recursive: true });
  fs.writeFileSync(path.join(RESULTS_DIR, 'benchmark.md'), report);
  fs.writeFileSync(path.join(RESULTS_DIR, 'benchmark.json'), JSON.stringify({ system, results }, null, 2));
  console.log('\n' + table);
  console.log(`\nWrote ${path.join(RESULTS_DIR, 'benchmark.md')}`);
}

main().catch((err) => { console.error(err); process.exit(1); });
