#include "protocol_parser.hpp"

namespace deltakv {

namespace {

std::string_view trim(std::string_view sv){
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
        sv.remove_prefix(1);
    }

    while(!sv.empty() && (sv.back() == '\n' || sv.back() == '\r' || sv.back() == ' ' || sv.back() == '\t')) {
        sv.remove_suffix(1);
    }

    return sv;
}

}

ParserCommand ProtocolParser::parse(std::string_view raw_line) {
    std::string_view line = trim(raw_line);
    if(line.empty()) {
        return {CommandType::INVALID, {}, {}};
    }

    if (line == "COMPACT") {
        return {CommandType::COMPACT, {}, {}};
    }

    // Extract the commands (SET, GET, DEL)
    size_t first_space = line.find(' ');
    if(first_space == std::string_view::npos) {
        return {CommandType::INVALID, {}, {}};
    }

    std::string_view cmd_str = line.substr(0, first_space);
    std::string_view rest = trim(line.substr(first_space + 1));

    if (rest.empty()){
        return {CommandType::INVALID, {}, {}};
    }

    // Handle GET, DEL, PREFIX and TTL (expects only one argument with key) 
    if(cmd_str == "GET" || cmd_str == "DEL" || cmd_str == "PREFIX" || cmd_str == "TTL") {
        if(rest.find(' ') != std::string_view::npos) { 
            return {CommandType::INVALID, {}, {}};
        }

        CommandType type = CommandType::GET;
        if (cmd_str == "DEL") type = CommandType::DEL;
        else if (cmd_str == "PREFIX") type = CommandType::PREFIX;
        else if (cmd_str == "TTL") type = CommandType::TTL;
        return {type, rest, {}};
    } 

    // handle SET and Expires (expects 2 args: <key, value/sec>)
    if(cmd_str == "SET" || cmd_str == "EXPIRE") {
        size_t second_space = rest.find(' ');
        if(second_space == std::string_view::npos) {
            return {CommandType::INVALID, {}, {}};
        }

        std::string_view key = rest.substr(0, second_space);
        std::string_view value = trim(rest.substr(second_space + 1));

        if(key.empty() || value.empty()) {
            return {CommandType::INVALID, {}, {}};
        }

        CommandType type = (cmd_str == "SET") ? CommandType::SET : CommandType::EXPIRE;
        return {type, key, value};
    }

    return {CommandType::INVALID, {}, {}};
}

}