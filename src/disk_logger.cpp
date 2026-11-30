#include "disk_logger.hpp"
#include <vector>
#include <cstdio>

namespace deltakv {

DiskLogger::DiskLogger(std::string log_path): log_path_(std::move(log_path)) {
    openForAppend();
}
    
DiskLogger::~DiskLogger() {
    if (out_file_.is_open()) {
        out_file_.flush();
        out_file_.close();
    }
}

bool DiskLogger::openForAppend() {
    if (out_file_.is_open()) {
        out_file_.close();
    }
    out_file_.open(log_path_, std::ios::binary | std::ios::app);
    return out_file_.is_open();
}

bool DiskLogger::appendSet(std::string_view key, std::string_view value) {
    if(!out_file_.is_open() && !openForAppend()) {
        return false;
    }

    uint8_t op = static_cast<uint8_t>(OpCode::SET);
    uint32_t key_len = static_cast<uint32_t>(key.size());
    uint32_t val_len = static_cast<uint32_t>(value.size());

    out_file_.write(reinterpret_cast<const char*>(&op), sizeof(op));
    out_file_.write(reinterpret_cast<const char*>(&key_len), sizeof(key_len));
    out_file_.write(key.data(), static_cast<std::streamsize>(key_len));
    out_file_.write(reinterpret_cast<const char*>(&val_len), sizeof(val_len));
    out_file_.write(value.data(), static_cast<std::streamsize>(val_len));

    out_file_.flush(); // for durability - push to os kernal
    return out_file_.good();
}

bool DiskLogger::appendDelete(std::string_view key) {
    if (!out_file_.is_open() && !openForAppend()) {
        return false;
    }

    uint8_t op = static_cast<uint8_t>(OpCode::DEL);
    uint32_t key_len = static_cast<uint32_t>(key.size());

    out_file_.write(reinterpret_cast<const char*>(&op), sizeof(op));
    out_file_.write(reinterpret_cast<const char*>(&key_len), sizeof(key_len));
    out_file_.write(key.data(), static_cast<std::streamsize>(key_len));

    out_file_.flush();
    return out_file_.good();
}

size_t DiskLogger::recover(StorageEngine& engine) {
    // flush any pending writes before reading from the disk
    if(out_file_.is_open()) {
        out_file_.flush();
    }

    std::ifstream in_file(log_path_, std::ios::binary);
    if(!in_file.is_open()) {
        return 0;
    }

    size_t recovered_count = 0;

    while(true) {
        uint8_t op_raw = 0;
        
        if(!in_file.read(reinterpret_cast<char*>(&op_raw), sizeof(op_raw))) {
            break; // EOF (normal)
        }

        uint32_t key_len = 0;
        if (!in_file.read(reinterpret_cast<char*>(&key_len), sizeof(key_len))) {
            break;
        }

        std::string key(key_len, '\0');
        if(!in_file.read(key.data(), static_cast<std::streamsize>(key_len))) {
            break;
        }

        OpCode op = static_cast<OpCode>(op_raw);
        if(op == OpCode::SET) {
            uint32_t val_len = 0;
            if(!in_file.read(reinterpret_cast<char*>(&val_len), sizeof(val_len))) {
                break;
            }

            std::string value(val_len, '\0');
            if(!in_file.read(value.data(), static_cast<std::streamsize>(val_len))) {
                break;
            }

            engine.set(key, value);
            ++recovered_count;
        }else if(op == OpCode::DEL) {
            engine.remove(key);
            ++recovered_count;
        }else {
            break;
        }
    }

    return recovered_count;
}

bool DiskLogger::compact(StorageEngine& engine) {
    auto snapshot = engine.exportSnapshot();
    std::string tmp_path = log_path_ + ".tmp";

    // 1. write onlu live keys into temporary binary file
    {
        std::ofstream tmp_file(tmp_path, std::ios::binary | std::ios::trunc);
        if (!tmp_file.is_open()) {
            return false;
        }

        uint8_t op = static_cast<uint8_t>(OpCode::SET);
        for (const auto& [key, value] : snapshot) {
            uint32_t key_len = static_cast<uint32_t>(key.size());
            uint32_t val_len = static_cast<uint32_t>(value.size());

            tmp_file.write(reinterpret_cast<const char*>(&op), sizeof(op));
            tmp_file.write(reinterpret_cast<const char*>(&key_len), sizeof(key_len));
            tmp_file.write(key.data(), static_cast<std::streamsize>(key_len));
            tmp_file.write(reinterpret_cast<const char*>(&val_len), sizeof(val_len));
            tmp_file.write(value.data(), static_cast<std::streamsize>(val_len));
        }

        tmp_file.flush();
        if(!tmp_file.good()) {
            std::remove(tmp_path.c_str());
            return false;
        }
    } // temp file closed before rename

    // close active log handle
    if (out_file_.is_open()) {
        out_file_.close();
    }

    if (std::rename(tmp_path.c_str(), log_path_.c_str()) != 0) {
        std::remove(tmp_path.c_str());
        openForAppend();
        return false;
    }

    return openForAppend();
}

}