#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace deltakv {

class StorageEngine {
public:
    StorageEngine();
    ~StorageEngine() = default;

    // insert or overwrite key-value pair
    void set(std::string_view key, std::string_view value);

    // retrieve value if key exists otherwise nullopt
    std::optional<std::string> get(std::string_view key) const;

    // deletion of key 
    bool remove(std::string_view key);

    std::size_t size() const {return key_count_; }

private:
    struct Node {
        std::map<char, std::unique_ptr<Node>>children;
        std::optional<std::string> value;
    };

    std::unique_ptr<Node> root_;
    std::size_t key_count_ = 0;

    // recursive helper -> returns true if current node became empty (to remove) 
    bool remove_helper(Node* current, std::string_view key, std::size_t depth, bool& deleted);
};
    
}