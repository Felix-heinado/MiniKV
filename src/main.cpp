#include "minikv/kv_store.h"

#include <iostream>
#include <sstream>
#include <string>

int main(int argc, char** argv) {
    minikv::Options options;
    if (argc > 1) {
        options.directory = argv[1];
    }
    minikv::KVStore store(options);
    store.open();
    std::cout << "MiniKV CLI: PUT key value | GET key | DEL key | STATS | COMPACT | QUIT\n";

    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        std::string command;
        input >> command;
        if (command == "PUT") {
            std::string key;
            std::string value;
            input >> key;
            std::getline(input >> std::ws, value);
            store.put(key, value);
            std::cout << "OK\n";
        } else if (command == "GET") {
            std::string key;
            input >> key;
            const auto value = store.get(key);
            std::cout << (value ? *value : "NOT_FOUND") << '\n';
        } else if (command == "DEL") {
            std::string key;
            input >> key;
            std::cout << (store.erase(key) ? "OK" : "NOT_FOUND") << '\n';
        } else if (command == "COMPACT") {
            store.compact();
            std::cout << "OK\n";
        } else if (command == "STATS") {
            const auto stats = store.stats();
            std::cout << "live_keys=" << stats.live_keys << " puts=" << stats.puts
                      << " gets=" << stats.gets << " deletes=" << stats.deletes
                      << " recovered_records=" << stats.recovered_records
                      << " truncated_bytes=" << stats.truncated_bytes
                      << " log_bytes=" << stats.log_bytes
                      << " disk_reads=" << stats.disk_reads << '\n';
        } else if (command == "QUIT" || command == "EXIT") {
            break;
        } else if (!command.empty()) {
            std::cout << "ERROR unknown command\n";
        }
    }
}
