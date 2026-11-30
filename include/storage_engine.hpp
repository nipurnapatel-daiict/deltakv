#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

    // total nodes allocated by radix tree
    size_t nodeCount() const { return CountNodes(root_.get()); }

    // returns all keys starting with given prefix
    std::vector<std::string> prefixSearch(std::string_view prefix) const;

private:
    struct Node {
        std::string edge_label;
        std::map<char, std::unique_ptr<Node>>children;
        std::optional<std::string> value;
    };

    std::unique_ptr<Node> root_;
    std::size_t key_count_ = 0;

    static size_t commonPrefixLength(std::string_view a, std::string_view b);
    static size_t CountNodes(const Node* node);

    // recursive helper -> returns true if current node became empty (to remove) 
    bool remove_helper(Node* current, std::string_view remaining_key, bool& deleted);

    void collectKeys(const Node* node, std::string& current_key, std::vector<std::string>& results) const;
};
    
}