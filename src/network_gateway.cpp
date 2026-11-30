#include "network_gateway.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <netinet/tcp.h>

namespace deltakv {

NetworkGateway::NetworkGateway(uint16_t port, CommandHandler handler, TickHandler on_tick) 
    : port_(port), handler_(std::move(handler)), on_tick_(std::move(on_tick)) {}

NetworkGateway::~NetworkGateway() {
    for (const auto& pdf: poll_fds_) {
        if(pdf.fd >= 0) {
            close(pdf.fd);
        }
    }
}

void NetworkGateway::setNonBlocking(int fd) {
    int flag = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags != -1) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

bool NetworkGateway::initServerSocket() {
    server_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd_ < 0) {
        std::perror("socket");
        return false;
    }

    int opt = 1;
    if (setsockopt(server_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        std::perror("setsocketopt");
        close(server_fd_);
        return false;
    }

    setNonBlocking(server_fd_);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY; // listen on 0.0.0.0
    addr.sin_port = htons(port_);

    if(bind(server_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        std::perror("bind");
        close(server_fd_);
        return false;
    }

    if(listen(server_fd_, SOMAXCONN) < 0) {
        std::perror("listen");
        close(server_fd_);
        return false;
    }

    poll_fds_.push_back({server_fd_, POLLIN, 0});
    return true;
}

void NetworkGateway::run() {
    if(!initServerSocket()) {
        return;
    }

    running_ = true;
    std::cout << "[DeltaKV] Listening on TCP port " << port_ << " (poll event loop active)...\n";

    while(running_) {
        int ready = poll(poll_fds_.data(), poll_fds_.size(), 100);
        if (ready < 0) {
            if (errno == EINTR) {
                continue; // inturruption (eg. CTRL + C)
            }
            std::perror("poll");
            break;
        }
        
        if (on_tick_) {
            on_tick_();
        }

        if (ready == 0) {
            continue;
        }

        // check index 0 first for listening server socket
        if (poll_fds_[0].revents & POLLIN) {
            acceptNewClients();
        }

        for (size_t i = poll_fds_.size(); i > 1; i--) {
            size_t idx = i -1;
            int fd = poll_fds_[idx].fd;
            short revents = poll_fds_[idx].revents;

            if(revents & (POLLERR | POLLHUP | POLLNVAL)) {
                closeClient(idx);
                continue;
            }
            if (revents & POLLIN) { 
                handleClientData(idx);
                if (idx >= poll_fds_.size() || poll_fds_[idx].fd != fd) {
                    continue;
                }
            }
            if (revents & POLLOUT) {
                handleClientWrite(idx);
            }
        }
    }
}

void NetworkGateway::stop() {
    running_ = false;
}


void NetworkGateway::acceptNewClients() {
    while (true) {
        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);
        int client_fd = accept(server_fd_, reinterpret_cast<sockaddr*>(&client_addr), &client_len);

        if (client_fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break; // pending connection accepted
            }
            std::perror("accept");
            break;
        }

        setNonBlocking(client_fd);
        poll_fds_.push_back({client_fd, POLLIN, 0});
        client_buffers_[client_fd] = "";
    }
}

void NetworkGateway::handleClientData(size_t index) {
    int fd = poll_fds_[index].fd;
    char temp_buf[4096];

    while (true) {
        ssize_t bytes_read = recv(fd, temp_buf, sizeof(temp_buf), 0);

        if (bytes_read > 0) {
            client_buffers_[fd].append(temp_buf, static_cast<size_t>(bytes_read));
        } else if (bytes_read == 0) {
            closeClient(index);
            return;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            closeClient(index);
            return;
        }
    }

    // extract and process all terminated ('\n') lines in the client's buffer
    std::string& buffer = client_buffers_[fd];
    size_t newline_pos = 0;
    size_t start = 0;

    while ((newline_pos = buffer.find('\n', start)) != std::string::npos) {
        std::string_view line(buffer.data() + start, newline_pos - start);
        std::string response = handler_(line);
        queueResponse(index, response);

        if (client_buffers_.find(fd) == client_buffers_.end()) {
            return;
        }
        start = newline_pos + 1;
    }

    if (start > 0) {
        buffer.erase(0, start);
    }
}

void NetworkGateway::closeClient(size_t index) {
    int fd = poll_fds_[index].fd;
    close(fd);
    client_buffers_.erase(fd);
    write_buffers_.erase(fd);

    poll_fds_[index] = poll_fds_.back();
    poll_fds_.pop_back();
}

void NetworkGateway::queueResponse(size_t index, std::string_view data) {
    if (data.empty()) return;

    int fd = poll_fds_[index].fd;
    write_buffers_[fd].append(data);
    poll_fds_[index].events |= POLLOUT;
    handleClientWrite(index); // fast path: flush immediately if OS send buffer has room
}

void NetworkGateway::handleClientWrite(size_t index) {
    int fd = poll_fds_[index].fd;
    std::string& out_buf = write_buffers_[fd];

    while (!out_buf.empty()) {
        ssize_t sent = send(fd, out_buf.data(), out_buf.size(), MSG_NOSIGNAL);
        if (sent > 0) {
            out_buf.erase(0, static_cast<size_t>(sent));
        } else if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return; // kernel send buffer full; wait for next POLLOUT wakeup
        } else {
            closeClient(index);
            return;
        }
    }

    // all bytes drained: clear POLLOUT to prevent busy-wakeup spin
    poll_fds_[index].events &= ~POLLOUT;
}


}