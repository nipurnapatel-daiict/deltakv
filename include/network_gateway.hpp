#pragma once

#include <cstdint>
#include <functional>
#include <poll.h>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace deltakv {

class NetworkGateway {
public: 
    // callback invoked for each completed cmd ending with '\n'
    using CommandHandler = std::function<std::string(std::string_view)>;
    
    // callback invoked periodically (eg every 100ms)
    using TickHandler = std::function<void()>;

    NetworkGateway(uint16_t port, CommandHandler handler, TickHandler on_tick = nullptr);
    ~NetworkGateway();

    // stars single threaded poll() event loop
    void run();

    void stop();

private:
    uint16_t port_;
    CommandHandler handler_;
    TickHandler on_tick_;
    int server_fd_ = -1;
    bool running_ = false;

    std::vector<struct pollfd> poll_fds_;
    std::unordered_map<int, std::string> client_buffers_;
    std::unordered_map<int, std::string> write_buffers_;

    bool initServerSocket();
    void setNonBlocking(int fd);
    void acceptNewClients();
    void handleClientData(size_t index);
    void handleClientWrite(size_t index);
    void closeClient(size_t index);
    //void sendAll(int fd, std::string_view data);
    void queueResponse(size_t index, std::string_view data);
};

}
