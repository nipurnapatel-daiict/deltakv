#include "protocol_parser.hpp"
#include <cassert>
#include <iostream>

using namespace deltakv;

const char* to_string(CommandType type) {
    switch (type) {
        case CommandType::SET:     return "SET";
        case CommandType::GET:     return "GET";
        case CommandType::DEL:     return "DEL";
        case CommandType::INVALID: return "INVALID";
    }
    return "UNKNOWN";
}

void test_and_print(std::string_view raw, CommandType expected_type,
                    std::string_view expected_key = "", std::string_view expected_val = "") {
    auto cmd = ProtocolParser::parse(raw);
    assert(cmd.type == expected_type);
    assert(cmd.key == expected_key);
    assert(cmd.value == expected_val);

    std::cout << "[OK] Type: " << to_string(cmd.type)
              << " | Key: '" << cmd.key << "'"
              << " | Val: '" << cmd.value << "'\n";
}

void run_parser_tests() {
    test_and_print("SET user:1 Rahul Sharma\r\n", CommandType::SET, "user:1", "Rahul Sharma");
    test_and_print("GET user:1\n", CommandType::GET, "user:1");
    test_and_print("  DEL   user:1  \r\n", CommandType::DEL, "user:1");
    test_and_print("", CommandType::INVALID);
    test_and_print("SET only_key", CommandType::INVALID);
    test_and_print("GET key1 extra_arg", CommandType::INVALID);
    test_and_print("UNKNOWN key val", CommandType::INVALID);

    std::cout << "\n[PASS] All 7 ProtocolParser zero-copy tests passed!\n";
}

int main() {
    run_parser_tests();
    return 0;
}
