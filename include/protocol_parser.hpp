#pragma once

#include <string_view>

namespace deltakv {

enum class CommandType {
    SET, 
    GET, 
    DEL, 
    PREFIX,
    EXPIRE,
    TTL, 
    COMPACT,
    INVALID
};

struct ParserCommand {
    CommandType type = CommandType::INVALID;
    std::string_view key;
    std::string_view value;
};

class ProtocolParser {
public:
    static ParserCommand parse(std::string_view raw_line);
};

}