#include "storage_engine.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cassert>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>
#include <netinet/tcp.h>

using namespace deltakv;

void verify_radix_tree() {
    StorageEngine db;
    std::unordered_map<std::string, std::string> ref;
    std::mt19937 rng(1337);

    std::vector<std::string> keys;
    for (int i = 0; i < 500; ++i) {
        keys.push_back("tenant:acme:user:" + std::to_string(i));
        keys.push_back("tenant:acme:user:" + std::to_string(i) + ":session");
    }

    for (int step = 0; step < 20000; ++step) {
        const std::string& k = keys[rng() % keys.size()];
        int op = rng() % 3;
        if (op == 0) {
            std::string v = "payload_" + std::to_string(step);
            db.set(k, v);
            ref[k] = v;
        } else if (op == 1) {
            auto res = db.get(k);
            auto it = ref.find(k);
            assert((res.has_value()) == (it != ref.end()));
            if (res) assert(*res == it->second);
        } else {
            assert(db.remove(k) == (ref.erase(k) > 0));
        }
        assert(db.size() == ref.size());
    }

    // Measure node compression efficiency on 1,000 structured keys
    StorageEngine comp_db;
    size_t raw_chars = 0;
    for (const auto& k : keys) {
        comp_db.set(k, "v");
        raw_chars += k.size();
    }
    std::cout << "[RADIX] 1,000 keys (" << raw_chars << " raw chars) stored in "
              << comp_db.nodeCount() << " compressed nodes!\n";
}

void run_tcp_benchmark(uint16_t port, int num_ops) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        std::perror("socket");
        return;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        std::cout << "[INFO] Server not running on port " << port
                  << " — skipping live TCP benchmark.\n";
        close(sock);
        return;
    }

    int flag = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));

    auto send_and_recv = [&](const std::string& cmd) -> double {
        auto t0 = std::chrono::steady_clock::now();
        send(sock, cmd.data(), cmd.size(), 0);

        char buf[256];
        ssize_t n = recv(sock, buf, sizeof(buf) - 1, 0);
        auto t1 = std::chrono::steady_clock::now();
        (void)n;
        return std::chrono::duration<double, std::micro>(t1 - t0).count();
    };

    std::vector<double> set_latencies;
    std::vector<double> get_latencies;
    set_latencies.reserve(num_ops);
    get_latencies.reserve(num_ops);

    auto bench_start = std::chrono::steady_clock::now();
    for (int i = 0; i < num_ops; ++i) {
        set_latencies.push_back(
            send_and_recv("SET bench:user:" + std::to_string(i) + " value_" + std::to_string(i) + "\r\n"));
    }
    for (int i = 0; i < num_ops; ++i) {
        get_latencies.push_back(
            send_and_recv("GET bench:user:" + std::to_string(i) + "\r\n"));
    }
    auto bench_end = std::chrono::steady_clock::now();

    close(sock);

    double total_sec = std::chrono::duration<double>(bench_end - bench_start).count();
    double rps = (num_ops * 2.0) / total_sec;

    auto print_stats = [](const std::string& label, std::vector<double>& v) {
        std::sort(v.begin(), v.end());
        double p50 = v[static_cast<size_t>(v.size() * 0.50)];
        double p95 = v[static_cast<size_t>(v.size() * 0.95)];
        double p99 = v[static_cast<size_t>(v.size() * 0.99)];
        std::cout << std::fixed << std::setprecision(2)
                  << "  " << label << " -> p50: " << p50 << " us | p95: " << p95
                  << " us | p99: " << p99 << " us\n";
    };

    std::cout << "\n=== DeltaKV TCP Benchmark (" << (num_ops * 2) << " round-trip requests) ===\n";
    std::cout << std::fixed << std::setprecision(0)
              << "  Throughput: " << rps << " req/sec\n";
    print_stats("SET Latency", set_latencies);
    print_stats("GET Latency", get_latencies);
}

void verify_features() {
    // 1. Prefix Search (DFS)
    StorageEngine db;
    db.set("user:101", "Alice");
    db.set("user:102", "Bob");
    db.set("order:55", "Laptop");
    auto matches = db.prefixSearch("user:10");
    assert(matches.size() == 2 && matches[0] == "user:101" && matches[1] == "user:102");

    // 2. Dual-Expiration (EXPIRE & TTL)
    assert(db.expire("user:101", 1) == true);
    assert(db.ttl("user:101") >= 0);
    assert(db.ttl("order:55") == -1);
    assert(db.ttl("missing") == -2);

    // 3. O(1) LRU Eviction (capacity = 2)
    StorageEngine lru_db(2);
    lru_db.set("k1", "1");
    lru_db.set("k2", "2");
    assert(lru_db.get("k1").value() == "1"); // promotes k1
    auto evicted = lru_db.set("k3", "3");    // should evict k2
    assert(evicted.has_value() && evicted.value() == "k2");
    assert(!lru_db.get("k2").has_value());
    assert(lru_db.get("k1").value() == "1");

    std::cout << "[TESTS] Prefix Search, TTL Expiration, and LRU Eviction passed!\n";
}

void run_pipelined_benchmark(uint16_t port, int total_ops, int batch_size = 100) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        std::perror("socket");
        return;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        close(sock);
        return;
    }

    int flag = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));

    int batches = total_ops / batch_size;
    char recv_buf[65536];

    auto run_pipeline = [&](bool is_set) -> double {
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < batches; ++b) {
            std::string payload;
            payload.reserve(batch_size * 32);
            for (int i = 0; i < batch_size; ++i) {
                int id = b * batch_size + i;
                if (is_set) {
                    payload += "SET pipe:user:" + std::to_string(id) + " value_" + std::to_string(id) + "\r\n";
                } else {
                    payload += "GET pipe:user:" + std::to_string(id) + "\r\n";
                }
            }

            // Send entire batch in one burst
            size_t sent_total = 0;
            while (sent_total < payload.size()) {
                ssize_t s = send(sock, payload.data() + sent_total, payload.size() - sent_total, 0);
                if (s <= 0) break;
                sent_total += static_cast<size_t>(s);
            }

            // Drain all batch_size newline-terminated replies
            int newlines = 0;
            while (newlines < batch_size) {
                ssize_t n = recv(sock, recv_buf, sizeof(recv_buf), 0);
                if (n <= 0) break;
                for (ssize_t k = 0; k < n; ++k) {
                    if (recv_buf[k] == '\n') ++newlines;
                }
            }
        }
        auto t1 = std::chrono::steady_clock::now();
        double sec = std::chrono::duration<double>(t1 - t0).count();
        return total_ops / sec;
    };

    double set_rps = run_pipeline(true);
    double get_rps = run_pipeline(false);
    close(sock);

    std::cout << "\n=== DeltaKV Pipelined Benchmark (batch=" << batch_size
              << ", " << (total_ops * 2) << " total requests) ===\n";
    std::cout << std::fixed << std::setprecision(0)
              << "  Pipelined SET Throughput: " << set_rps << " req/sec\n"
              << "  Pipelined GET Throughput: " << get_rps << " req/sec\n";
}

int main() {
    verify_radix_tree();
    verify_features();
    run_tcp_benchmark(8080, 25000); // 25k SET + 25k GET = 50k TCP round-trips
    run_pipelined_benchmark(8080, 50000, 100); // 100k pipelined requests (batch = 100)
    return 0;
}
