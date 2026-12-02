#include "net.hpp"
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string>

int main(int argc, char* argv[]) {
    try {
        bool loopback = false;
        int port = 27860;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--local") loopback = true;
            else if (arg == "--port" && i + 1 < argc) port = std::stoi(argv[++i]);
            else throw std::runtime_error("Usage: Makyou Relay [--local] [--port number]");
        }
        if (port < 1 || port > 65535) throw std::runtime_error("Use a UDP port between 1 and 65535.");
        return runRelay(static_cast<uint16_t>(port), loopback);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
