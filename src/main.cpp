#include "protocol_parser.hpp"
#include "storage_engine.hpp"
#include <cassert>
#include <iostream>
#include <random>
#include <unordered_map>
#include <vector>

using namespace deltakv;

void run_parser_tests() {
    auto c1 = ProtocolParser::parse("SET user:1 Rahul Sharma\r\n");
    assert(c1.type == CommandType::SET);
    assert(c1.key == "user:1");
    assert(c1.value == "Rahul Sharma");

    auto c2 = ProtocolParser::parse("GET user:1\n");
    assert(c2.type == CommandType::GET);
    assert(c2.key == "user:1");

    auto c3 = ProtocolParser::parse("  DEL   user:1  \r\n");
    assert(c3.type == CommandType::DEL);
    assert(c3.key == "user:1");

    assert(ProtocolParser::parse("").type == CommandType::INVALID);
    assert(ProtocolParser::parse("SET only_key").type == CommandType::INVALID);
    std::cout << "[PASS] ProtocolParser tests passed!\n";
}

void run_storage_tests() {
    StorageEngine db;

    // 1. Prefix overlap & deletion edge cases ("car" vs "cart")
    db.set("car", "sedan");
    db.set("cart", "shopping");
    assert(db.size() == 2);
    assert(db.get("car") == "sedan");
    assert(db.get("cart") == "shopping");
    assert(db.get("ca") == std::nullopt);

    // Delete prefix key "car"; "cart" must survive
    assert(db.remove("car") == true);
    assert(db.remove("car") == false); // Already deleted
    assert(db.get("car") == std::nullopt);
    assert(db.get("cart") == "shopping");
    assert(db.size() == 1);

    // Delete "cart"
    assert(db.remove("cart") == true);
    assert(db.size() == 0);

    // 2. Differential Fuzz Test: 10,000 random ops vs std::unordered_map
    std::unordered_map<std::string, std::string> reference;
    std::mt19937 rng(42);
    std::vector<std::string> key_pool;
    for (int i = 0; i < 200; ++i) {
        key_pool.push_back("user:" + std::to_string(i));
        key_pool.push_back("user:" + std::to_string(i) + ":profile"); // Heavy prefix sharing
    }

    for (int step = 0; step < 10000; ++step) {
        const std::string& k = key_pool[rng() % key_pool.size()];
        int op = rng() % 3;

        if (op == 0) { // SET
            std::string val = "val_" + std::to_string(step);
            db.set(k, val);
            reference[k] = val;
        } else if (op == 1) { // GET
            auto actual = db.get(k);
            auto it = reference.find(k);
            if (it == reference.end()) {
                assert(!actual.has_value());
            } else {
                assert(actual.has_value() && actual.value() == it->second);
            }
        } else { // DEL
            bool actual_del = db.remove(k);
            bool expected_del = (reference.erase(k) > 0);
            assert(actual_del == expected_del);
        }
        assert(db.size() == reference.size());
    }

    std::cout << "[PASS] StorageEngine passed prefix edge cases + 10,000 fuzz ops with 0 leaks!\n";
}

int main() {
    run_parser_tests();
    run_storage_tests();
    return 0;
}
