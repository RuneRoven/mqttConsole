#pragma once
#include <mutex>
#include <string>
#include <unordered_map>

struct PayloadEntry {
  std::chrono::system_clock::time_point timestamp;
  std::string payload;
};

class SharedData {
public:
  void update(const std::string &topic, const std::string &payload,
              // const std::string &timestamp) {
              const std::chrono::system_clock::time_point &timestamp) {
    std::lock_guard<std::mutex> lock(m_writeMtx);
    m_writeBuffer[topic] = PayloadEntry{timestamp, payload};
    m_dirty = true;
  }

  void swapBuffers() {
    if (!m_dirty)
      return;
    std::lock_guard<std::mutex> lock(m_writeMtx);
    for (auto &[topic, entry] : m_writeBuffer) {
      m_readbuffer[topic] = entry; // merge or update existing topic
    }
    m_writeBuffer.clear();
    m_dirty = false;
  }

  const std::unordered_map<std::string, PayloadEntry> &read() const {
    return m_readbuffer;
  }

private:
  std::unordered_map<std::string, PayloadEntry> m_readbuffer;
  std::unordered_map<std::string, PayloadEntry> m_writeBuffer;
  std::mutex m_writeMtx;
  bool m_dirty = false;
};
