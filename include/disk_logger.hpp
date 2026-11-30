#pragma once

#include "storage_engine.hpp"
#include <cstdint>
#include <fstream>
#include <string>
#include <string_view>

namespace deltakv {

class DiskLogger {
public:
    explicit DiskLogger(std::string log_path);
    ~DiskLogger();

    // replays existing log entries into the storage engine
    // and returns number of valid recoreds recover
    size_t recover(StorageEngine& engine);

    bool appendSet(std::string_view key, std::string_view value);

    bool appendDelete(std::string_view key);

    bool compact(StorageEngine& engine);

private:
    enum class OpCode : uint8_t {
        SET = 1,
        DEL = 2
    };

    std::string log_path_;
    std::ofstream out_file_;

    bool openForAppend();
};
    
}