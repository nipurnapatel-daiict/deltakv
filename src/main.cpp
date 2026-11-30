#include "disk_logger.hpp"
#include "network_gateway.hpp"
#include "protocol_parser.hpp"
#include "storage_engine.hpp"

#include <csignal>
#include <iostream>
#include <string>

using namespace deltakv;

namespace {
NetworkGateway* g_gateway = nullptr;

void handle_signal(int) {
    if (g_gateway) {
        g_gateway->stop();
    }
}
} // namespace

int main(int argc, char* argv[]) {
    uint16_t port = 8080;
    std::string log_file = "deltakv.aol";
    size_t max_keys = 100000;

    if (argc >= 2) {
        port = static_cast<uint16_t>(std::stoi(argv[1]));
    }
    if (argc >= 3) {
        log_file = argv[2];
    }
    if (argc >= 4) {
        max_keys = static_cast<size_t>(std::stoull(argv[3]));
    }

    StorageEngine engine(max_keys);
    DiskLogger logger(log_file);

    // 1. Recover previous state from disk on startup
    size_t recovered = logger.recover(engine);
    std::cout << "[DeltaKV] Recovered " << recovered << " operations from '" << log_file
              << "' (" << engine.size() << " active keys).\n";

    // 2. Define the request pipeline: Parse -> Persist -> Mutate -> Reply
    auto handle_command = [&](std::string_view raw_line) -> std::string {
        ParserCommand cmd = ProtocolParser::parse(raw_line);

        switch (cmd.type) {
            case CommandType::SET: {
                if (!logger.appendSet(cmd.key, cmd.value)) {
                    return "ERR disk write failed\r\n";
                }
                auto evicted = engine.set(cmd.key, cmd.value);
                if (evicted.has_value()) {
                    logger.appendDelete(evicted.value());
                }
                return "OK\r\n";
            }
            
            case CommandType::GET: {
                auto val = engine.get(cmd.key);
                if (!val.has_value()) {
                    return "(nil)\r\n";
                }
                return val.value() + "\r\n";
            }

            case CommandType::DEL: {
                if (!logger.appendDelete(cmd.key)) {
                    return "ERR disk write failed\r\n";
                }
                return engine.remove(cmd.key) ? "1\r\n" : "0\r\n";
            }

            case CommandType::PREFIX: {
                auto keys = engine.prefixSearch(cmd.key);
                if (keys.empty()) {
                    return "(empty)\r\n";
                }
                std::string out;
                for (size_t i = 0; i < keys.size(); ++i) {
                    out += std::to_string(i + 1) + ") " + keys[i] + "\r\n";
                }
                return out;
            }

            case CommandType::EXPIRE: {
                try {
                    uint64_t secs = std::stoull(std::string(cmd.value));
                    return engine.expire(cmd.key, secs) ? "1\r\n" : "0\r\n";
                } catch (...) {
                    return "ERR invalid TTL seconds\r\n";
                }
            }

            case CommandType::TTL:
                return std::to_string(engine.ttl(cmd.key)) + "\r\n";

            case CommandType::COMPACT:
                return logger.compact(engine) ? "OK\r\n" : "ERR compaction failed\r\n";

            case CommandType::INVALID:
            default:
                return "ERR invalid command (expected: SET <k> <v> | GET <k> | DEL <k>)\r\n";
        }
    };

    auto on_tick = [&]() {
        engine.purgeExpired();
    };

    NetworkGateway gateway(port, handle_command, on_tick);
    g_gateway = &gateway;
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    // 3. Run the event loop
    gateway.run();
    std::cout << "[DeltaKV] Server shut down cleanly.\n";
    return 0;
}

