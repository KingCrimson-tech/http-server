#include "config.hpp"

#include <iostream>

int main() {
    const http::Config cfg = http::Config::from_env();
    std::cout << "config: " << cfg.host << ':' << cfg.port
              << " threads=" << cfg.threads << '\n';
    return 0;
}
