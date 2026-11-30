#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <chrono>
#include <unordered_map>
#include <cstdint>
#include <utility>
#include <list>

namespace deltakv {

class StorageEngine {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    explicit StorageEngine(size_t max_keys = 100000);
    ~StorageEngine() = default;

    //void set(std::string_view key, std::string_view value);

    // insert or overwrite key-value pair
    // returns the evicted key name if max_keys capacity triggered on LRU eviction
    std::optional<std::string> set(std::string_view key, std::string_view value);

    // retrieve value if key exists otherwise nullopt
    std::optional<std::string> get(std::string_view key);

    // deletion of key 
    bool remove(std::string_view key);

    std::size_t size() const {return key_count_; }

    // total nodes allocated by radix tree
    size_t nodeCount() const { return CountNodes(root_.get()); }

    // returns all keys starting with given prefix
    std::vector<std::string> prefixSearch(std::string_view prefix);

    // sets a ttl (in secons) on an existion key
    bool expire(std::string_view key, uint64_t ttl_seconds);
    
    // returns remaining ttl in seconds
    int64_t ttl(std::string_view key);

    // active sweep called periodically from event loop
    // returns counts of removed expired keys
    size_t purgeExpired();

    // purges expired keys and returns all live <key, value> pairs
    std::vector<std::pair<std::string, std::string>> exportSnapshot(); 

private:
    struct Node {
        std::string edge_label;
        std::map<char, std::unique_ptr<Node>>children;
        std::optional<std::string> value;
    };

    std::unique_ptr<Node> root_;
    std::size_t key_count_ = 0;
    
    size_t max_keys_;
    std::list<std::string> lru_list_;
    std::unordered_map<std::string, std::list<std::string>::iterator> lru_map_;

    void touchLRU(std::string_view key);
    void eraseLRU(std::string_view key);

    static size_t commonPrefixLength(std::string_view a, std::string_view b);
    static size_t CountNodes(const Node* node);

    // recursive helper -> returns true if current node became empty (to remove) 
    bool remove_helper(Node* current, std::string_view remaining_key, bool& deleted);

    void collectKeys(const Node* node, std::string& current_key, std::vector<std::string>& results) const;

    std::unordered_map<std::string, TimePoint> expiry_index_;

    void collectSnapShot(const Node* node, std::string& current_key, 
                        std::vector<std::pair<std::string, std::string>>& out) const;
};
    
}