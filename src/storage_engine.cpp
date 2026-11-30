#include "storage_engine.hpp"
#include <algorithm>

namespace deltakv {

StorageEngine::StorageEngine(size_t max_keys) 
    : root_(std::make_unique<Node>()), max_keys_(max_keys) {} 

size_t StorageEngine::commonPrefixLength(std::string_view a, std::string_view b) {
    size_t limit = std::min(a.size(), b.size());
    size_t i = 0;
    while (i < limit && a[i] == b[i]) {
        ++i;
    }
    return i;
}

size_t StorageEngine::CountNodes(const Node* node) {
    if (!node) return 0;
    size_t total = 1;
    for (const auto& [ch, child] : node->children) {
        total += CountNodes(child.get());
    }

    return total;
}

std::optional<std::string> StorageEngine::set(std::string_view key, std::string_view value) {
    Node* current = root_.get();
    std::string_view rem = key;
    bool inserted = false;

    //expiry_index_.erase(std::string(rem));

    while (!rem.empty()) {
        auto it = current->children.find(rem[0]);
        
        if (it == current->children.end()) {
            // case 1: no edge starts with rem[0] (creates a new leaf) 
            auto leaf = std::make_unique<Node>();
            leaf->edge_label = std::string(rem);
            leaf->value = std::string(value);
            current->children[rem[0]] = std::move(leaf);
            ++key_count_;
            inserted = true;
            break;
        }

        Node* child = it->second.get();
        size_t common = commonPrefixLength(rem, child->edge_label);

        if (common == child->edge_label.size()) {
            //case 2: entire edge_labeled matched 
            rem.remove_prefix(common);
            current = child;
        }else {
            // case 3: diverge mid-edge
            auto split_node = std::make_unique<Node>();
            split_node->edge_label = child->edge_label.substr(0, common);

            child->edge_label.erase(0, common);
            char old_first = child->edge_label[0];
            split_node->children[old_first] = std::move(it->second);

            it->second = std::move(split_node);
            current = it->second.get();
            rem.remove_prefix(common);

            if (rem.empty()) {
                // new key ends right at the split point
                current->value = std::string(value);
                ++key_count_;
                inserted = true;
                break;
            }

            auto new_leaf = std::make_unique<Node>();
            new_leaf->edge_label = std::string(rem);
            new_leaf->value = std::string(value);
            current->children[rem[0]] = std::move(new_leaf);
            ++key_count_;
            inserted = true;
            break;
        }
    }

    if (!inserted) {
        if (!current->value.has_value()) {
            ++key_count_;
        }
        current->value = std::string(value);
    }

    expiry_index_.erase(std::string(key));
    touchLRU(key);


    // enforce max_keys memory via LRU eviction
    std::optional<std::string> evicted_key;
    if (max_keys_ > 0 && key_count_ > max_keys_) {
        purgeExpired();
        while (key_count_ > max_keys_ && !lru_list_.empty()) {
            std::string victim = lru_list_.back();
            remove(victim);
            evicted_key = std::move(victim);
        }
    }

    return evicted_key;
}

std::optional<std::string>StorageEngine::get(std::string_view key) {
    const Node* current = root_.get();
    std::string_view rem = key;

    if (!expiry_index_.empty()) {
        auto exp_it = expiry_index_.find(std::string(rem));
        if (exp_it != expiry_index_.end() && Clock::now() >= exp_it->second) {
            remove(key); // lazy deletion
            return std::nullopt;
        }
    }

    while (!rem.empty()) {
        auto it = current->children.find(rem[0]);
        if (it == current->children.end()) {
            return std::nullopt;
        }

        const Node* child = it->second.get();
        if (rem.size() < child->edge_label.size() || 
            rem.substr(0, child->edge_label.size()) != child->edge_label) {
                return std::nullopt;
        }

        rem.remove_prefix(child->edge_label.size());
        current = child;
    }

    if (current->value.has_value()) {
        touchLRU(key);
    }

    return current->value;
}

bool StorageEngine::remove(std::string_view key) {
    bool deleted = false;
    remove_helper(root_.get(), key, deleted);
    if(deleted) {
        --key_count_;
        expiry_index_.erase(std::string(key));
        eraseLRU(key);
    }
    return deleted;
}

bool StorageEngine::remove_helper(Node* current, std::string_view rem, bool& deleted) {
    if (rem.empty()) {
        if (!current->value.has_value()) {
            return false;
        }
        current->value.reset();
        deleted  = true;

        // current non-root node has no value and exactly 1 child
        // merge with that child
        if(current != root_.get() && current->children.size() == 1) {
            auto only_it = current->children.begin();
            std::unique_ptr<Node> only_child = std::move(only_it->second);
            current->edge_label += only_child->edge_label;
            current->value = std::move(only_child->value);
            current->children = std::move(only_child->children);
        }

        return current != root_.get() && !current->value.has_value() && current->children.empty();
    }

    auto it = current->children.find(rem[0]);
    if (it == current->children.end()) {
        return false;
    }

    Node* child = it->second.get();
    if (rem.size() < child->edge_label.size() || 
        rem.substr(0, child->edge_label.size()) != child->edge_label) {
            return false;
    }

    rem.remove_prefix(child->edge_label.size());
    bool should_prune_child = remove_helper(child, rem, deleted);

    if (should_prune_child) {
        current->children.erase(it);
    }

    //recompress (non root, holds no valye and only 1 child)
    if (current != root_.get() && !current->value.has_value() && current->children.size() == 1) {
        auto only_it = current->children.begin();
        std::unique_ptr<Node> only_child = std::move(only_it->second);
        current->edge_label += only_child->edge_label;
        current->value = std::move(only_child->value);
        current->children = std::move(only_child->children);
    }

    return current != root_.get() && !current->value.has_value() && current->children.empty();
}

void StorageEngine::collectKeys(const Node* node, std::string& current_key, std::vector<std::string>& results) const {
    if (!node) return;
    if (node->value.has_value()) {
        results.push_back(current_key);
    }

    for (const auto& [ch, child] : node->children) {
        current_key.append(child->edge_label);
        collectKeys(child.get(), current_key, results);
        current_key.resize(current_key.size()-child->edge_label.size());
    }
}

std::vector<std::string> StorageEngine::prefixSearch(std::string_view prefix) {
    purgeExpired();
    std::vector<std::string> results;
    const Node* current = root_.get();
    std::string_view rem = prefix;
    std::string matched_path;

    while (!rem.empty()) {
        auto it = current->children.find(rem[0]);
        if (it == current->children.end()) {
            return results;
        }

        const Node* child = it->second.get();
        size_t common = commonPrefixLength(rem, child->edge_label);

        if(common < rem.size() && common < child->edge_label.size()) {
            return results; //diverged mid-edge
        }

        matched_path.append(child->edge_label);
        current = child;

        if (common == rem.size()) {
            break;
        }
        rem.remove_prefix(common);
    }

    collectKeys(current, matched_path, results);
    return results;
}

bool StorageEngine::expire(std::string_view key, uint64_t ttl_seconds) {
    if (!get(key).has_value()) {
        return false;
    } 
    expiry_index_[std::string(key)] = Clock::now() + std::chrono::seconds(ttl_seconds);
    return true;
}

int64_t StorageEngine::ttl(std::string_view key) {
    if (!get(key).has_value()) {
        return -2; // key does not exist or already expired
    }

    auto it = expiry_index_.find(std::string(key));
    if (it == expiry_index_.end()) {
        return -1; // key exists with no expiration
    }

    auto remaining = std::chrono::duration_cast<std::chrono::seconds>(it->second - Clock::now()).count();
    return remaining > 0 ? remaining : 0;
}

size_t StorageEngine::purgeExpired() {
    auto now = Clock::now();
    std::vector<std::string>expired_keys;
    for (const auto& [key, exp_time] : expiry_index_) {
        if (now >= exp_time) {
            expired_keys.push_back(key);
        }
    }
    for (const auto& k: expired_keys) {
        remove(k);
    }
    return expired_keys.size();
}

void StorageEngine::collectSnapShot(const Node* node, std::string& current_key,
                                    std::vector<std::pair<std::string, std::string>>& out) const {
    if (!node) return;
    if (node->value.has_value()) {
        out.emplace_back(current_key, node->value.value());
    }

    for (const auto& [ch, child] : node->children) {
        current_key.append(child->edge_label);
        collectSnapShot(child.get(), current_key, out);
        current_key.resize(current_key.size() - child->edge_label.size());
    }
}

std::vector<std::pair<std::string, std::string>> StorageEngine::exportSnapshot() {
    purgeExpired(); // never write already expired keys
    std::vector<std::pair<std::string, std::string>>snapShot;
    snapShot.reserve(key_count_);
    std::string path;
    collectSnapShot(root_.get(), path, snapShot);
    return snapShot;
}

void StorageEngine::touchLRU(std::string_view key) {
    std::string k(key);
    auto it = lru_map_.find(k);
    if (it != lru_map_.end()) {
        // move existing node to front
        lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
    } else {
        lru_list_.emplace_front(std::move(k));
        lru_map_[lru_list_.front()] = lru_list_.begin();
    }
}

void StorageEngine::eraseLRU(std::string_view key) {
    auto it = lru_map_.find(std::string(key));
    if (it != lru_map_.end()) {
        lru_list_.erase(it->second);
        lru_map_.erase(it);
    }
}


}