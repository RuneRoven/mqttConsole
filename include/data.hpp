#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>

struct PayloadEntry {
  std::chrono::system_clock::time_point timestamp;
  std::string payload;
};

class SharedData {
public:
  std::atomic<uint64_t> m_totalMessages{0};
  void update(std::string topic, std::string payload,
              std::chrono::system_clock::time_point timestamp) {
    // Prepare object before lock
    m_totalMessages.fetch_add(1, std::memory_order_relaxed);
    PayloadEntry entry{timestamp, std::move(payload)};

    std::lock_guard<std::mutex> lock(m_writeMtx);
    auto [it, inserted] =
        m_writeBuffer.try_emplace(std::move(topic), std::move(entry));
    if (!inserted) {
      // Reuse string capacity
      it->second.timestamp = entry.timestamp;
      it->second.payload.assign(entry.payload);
    }
    m_dirty.store(true, std::memory_order_release);
  }

  [[nodiscard]] uint64_t totalMessages() const noexcept {
    return m_totalMessages.load(std::memory_order_relaxed);
  }
  bool swapBuffers() {
    if (!m_dirty.load(std::memory_order_acquire))
      return false;

    m_readbuffer.clear();
    {
      std::lock_guard<std::mutex> lock(m_writeMtx);
      std::swap(m_readbuffer, m_writeBuffer);
      m_dirty.store(false, std::memory_order_release);
    }
    return !m_readbuffer.empty();
  }

  [[nodiscard]] const std::unordered_map<std::string, PayloadEntry> &
  read() const noexcept {
    return m_readbuffer;
  }

private:
  std::unordered_map<std::string, PayloadEntry> m_readbuffer;
  std::unordered_map<std::string, PayloadEntry> m_writeBuffer;
  std::mutex m_writeMtx;
  std::atomic<bool> m_dirty{false};
};
