#include "minikv/cached_kv_store.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace {

constexpr int kMaxEvents = 64;

void set_nonblocking(int descriptor) {
    const int flags = fcntl(descriptor, F_GETFL, 0);
    if (flags < 0 || fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) < 0) {
        throw std::runtime_error("failed to set nonblocking mode");
    }
}

void send_all(int descriptor, const std::string& response) {
    // TCP send 可能只发送一部分数据，因此循环直到响应发完或连接异常。
    std::size_t sent = 0;
    while (sent < response.size()) {
        const auto count = send(descriptor, response.data() + sent, response.size() - sent, MSG_NOSIGNAL);
        if (count > 0) {
            sent += static_cast<std::size_t>(count);
        } else if (count < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

std::string execute(minikv::CachedKVStore& store, const std::string& line) {
    std::istringstream input(line);
    std::string command;
    input >> command;
    if (command == "PUT") {
        std::string key;
        std::string value;
        input >> key;
        std::getline(input >> std::ws, value);
        if (key.empty()) {
            return "ERROR missing key\n";
        }
        store.put(key, value);
        return "OK\n";
    }
    if (command == "GET") {
        std::string key;
        input >> key;
        const auto value = store.get(key);
        return value ? "VALUE " + *value + "\n" : "NOT_FOUND\n";
    }
    if (command == "DEL") {
        std::string key;
        input >> key;
        return store.erase(key) ? "OK\n" : "NOT_FOUND\n";
    }
    if (command == "COMPACT") {
        store.compact();
        return "OK\n";
    }
    if (command == "STATS") {
        const auto stats = store.stats();
        const auto cache = store.cache_stats();
        std::ostringstream output;
        output << "live_keys=" << stats.live_keys << " puts=" << stats.puts
               << " gets=" << stats.gets << " deletes=" << stats.deletes
               << " recovered_records=" << stats.recovered_records
               << " truncated_bytes=" << stats.truncated_bytes
               << " log_bytes=" << stats.log_bytes << " disk_reads=" << stats.disk_reads
               << " cache_size=" << store.cache_size() << " cache_hits=" << cache.hits
               << " cache_misses=" << cache.misses << " cache_evictions=" << cache.evictions
               << '\n';
        return output.str();
    }
    return "ERROR unknown command\n";
}

}  // namespace

int main(int argc, char** argv) {
    const int port = argc > 1 ? std::stoi(argv[1]) : 7379;
    minikv::Options options;
    if (argc > 2) {
        options.directory = argv[2];
    }
    minikv::CachedKVStore store(options, 1024);
    store.open();

    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) {
        throw std::runtime_error("socket failed");
    }
    int reuse = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    set_nonblocking(listener);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0 ||
        listen(listener, SOMAXCONN) < 0) {
        close(listener);
        throw std::runtime_error("bind/listen failed");
    }

    const int epoll = epoll_create1(0);
    epoll_event listener_event{};
    listener_event.events = EPOLLIN;
    listener_event.data.fd = listener;
    epoll_ctl(epoll, EPOLL_CTL_ADD, listener, &listener_event);

    // TCP 是字节流，每个连接单独保留未组成完整一行的半包数据。
    std::unordered_map<int, std::string> buffers;
    std::array<epoll_event, kMaxEvents> events{};
    std::cout << "MiniKV server listening on 0.0.0.0:" << port << '\n';

    while (true) {
        const int ready = epoll_wait(epoll, events.data(), kMaxEvents, -1);
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready < 0) {
            throw std::runtime_error("epoll_wait failed");
        }
        for (int i = 0; i < ready; ++i) {
            const int descriptor = events[static_cast<std::size_t>(i)].data.fd;
            if (descriptor == listener) {
                // listener 已设为非阻塞：一次事件尽量 accept 完所有待处理连接。
                while (true) {
                    const int client = accept(listener, nullptr, nullptr);
                    if (client < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                        break;
                    }
                    if (client < 0) {
                        break;
                    }
                    set_nonblocking(client);
                    epoll_event client_event{};
                    client_event.events = EPOLLIN | EPOLLRDHUP;
                    client_event.data.fd = client;
                    epoll_ctl(epoll, EPOLL_CTL_ADD, client, &client_event);
                    buffers.emplace(client, std::string{});
                }
                continue;
            }

            bool closed = (events[static_cast<std::size_t>(i)].events & (EPOLLHUP | EPOLLRDHUP)) != 0;
            std::array<char, 4096> chunk{};
            while (!closed) {
                const auto count = recv(descriptor, chunk.data(), chunk.size(), 0);
                if (count > 0) {
                    buffers[descriptor].append(chunk.data(), static_cast<std::size_t>(count));
                } else if (count == 0) {
                    closed = true;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    // 当前可读数据已经取完，回到 epoll_wait 等待下一次事件。
                    break;
                } else if (errno != EINTR) {
                    closed = true;
                }
            }

            auto& buffer = buffers[descriptor];
            std::size_t newline = 0;
            // 用换行符定义应用层消息边界，同时处理 TCP 粘包和半包。
            while ((newline = buffer.find('\n')) != std::string::npos) {
                std::string line = buffer.substr(0, newline);
                buffer.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                try {
                    send_all(descriptor, execute(store, line));
                } catch (const std::exception& error) {
                    send_all(descriptor, std::string("ERROR ") + error.what() + "\n");
                }
            }

            if (closed) {
                epoll_ctl(epoll, EPOLL_CTL_DEL, descriptor, nullptr);
                close(descriptor);
                buffers.erase(descriptor);
            }
        }
    }
}
