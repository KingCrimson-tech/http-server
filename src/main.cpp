#include "config.hpp"
#include "server.hpp"

#include <exception>
#include <iostream>

int main() {
    try {
        const http::Config cfg = http::Config::from_env();
        http::Server server(cfg);
        return server.run();
    } catch (const std::exception& ex) {
        std::cerr << "[server] fatal: " << ex.what() << '\n';
        return 1;
    }
}
