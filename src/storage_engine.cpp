#include "storage_engine.hpp"

namespace deltakv {

StorageEngine::StorageEngine() : root_(std::make_unique<Node>()) {} 

void StorageEngine::set(std::string_view key, std::string_view value) {
    Node* current = root_.get();
    
    for(char ch: key) {
        auto& next = current->children[ch];
        if(!next) {
            next = std::make_unique<Node>();
        }
        current = next.get();
    }

    if(!current->value.has_value()) {
        ++key_count_;
    }

    current->value = std::string(value);
}


std::optional<std::string>StorageEngine::get(std::string_view key) const {
    const Node* current = root_.get();
    
    for(char ch: key) {
        auto it = current->children.find(ch);
        if(it == current->children.end()) { 
            return std::nullopt;
        }
        current = it->second.get();
    }
    return current->value;
}

bool StorageEngine::remove(std::string_view key) {
    bool deleted = false;
    remove_helper(root_.get(), key, 0, deleted);
    if(deleted) {
        --key_count_;
    }
    return deleted;
}

bool StorageEngine::remove_helper(Node* current, std::string_view key, size_t depth, bool& deleted) {
    if(!current) {
        return false;
    }

    //case 1 : reached end of the key
    if(depth == key.size()) {
        if(!current->value.has_value()) {
            return false;
        }
        current->value.reset();
        deleted = true;

        return current->children.empty();
    }

    char ch = key[depth];
    auto it = current->children.find(ch);
    if(it == current->children.end()) {
        return false;
    }

    bool should_prune_child = remove_helper(it->second.get(), key, depth + 1, deleted);
    if (should_prune_child) {
        current->children.erase(it);
    }

    return !current->value.has_value() && current->children.empty();
}

}