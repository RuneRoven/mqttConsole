#pragma once
#include <unordered_map>
#include <string>
#include <mutex>

struct PayloadEntry {
    std::string timestamp;
    std::string payload;
};

class SharedData {
public:
    void update(const std::string& topic, const std::string& payload, const std::string& timestamp) {
        std::lock_guard<std::mutex> lock(write_mtx_);
        write_buf_[topic] = PayloadEntry{timestamp, payload};
        dirty_ = true;
    }

    void swap_buffers() {
        if (!dirty_) return;
        std::lock_guard<std::mutex> lock(write_mtx_);
        for (auto& [topic, entry] : write_buf_) {
            read_buf_[topic] = entry; // merge or update existing topic
        }
        write_buf_.clear();
        dirty_ = false;
    }

    const std::unordered_map<std::string, PayloadEntry>& read() const {
        return read_buf_;
    }

private:
    std::unordered_map<std::string, PayloadEntry> read_buf_;
    std::unordered_map<std::string, PayloadEntry> write_buf_;
    std::mutex write_mtx_;
    bool dirty_ = false;
};
