#pragma once
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <queue>
#include <string>
#include <variant>
namespace cmd {

enum class CmdType : std::uint8_t {
  CfgServer,
  CfgPort,
  CfgClientId,
  CfgUser,
  CfgPass,
  StatusConnected,
  StatusDisconnected,
  StatusFailed,
  CmdConnect,
  CmdDisconnect,
  CmdQuit,
  CmdSave,
};

using CommandPayload = std::variant<std::monostate, std::string, int, bool>;

struct Command {
  CmdType type;
  CommandPayload payload;
};

class CommandQueue {
private:
  std::queue<Command> m_queue;
  std::mutex m_mtx;
  std::condition_variable m_cv;

public:
  template <typename T> void send(CmdType type, T &&value) {
    std::lock_guard<std::mutex> lock(m_mtx);
    m_queue.emplace(Command{type, std::forward<T>(value)});
    m_cv.notify_one(); // Notify the MQTT thread
  }
  void send(CmdType type) {
    std::lock_guard<std::mutex> lock(m_mtx);
    m_queue.emplace(Command{type, std::monostate{}});
    m_cv.notify_one();
  }
  void send(CmdType type, const char *value) { send(type, std::string(value)); }
  Command pop() {
    std::unique_lock<std::mutex> lock(m_mtx);
    m_cv.wait(lock, [this] { return !m_queue.empty(); }); // Wait for a command
    Command cmd = std::move(m_queue.front());
    m_queue.pop();
    return cmd;
  }
  bool tryPop(Command &cmd) {
    std::lock_guard<std::mutex> lock(m_mtx);
    if (m_queue.empty())
      return false;
    cmd = std::move(m_queue.front());
    m_queue.pop();
    return true;
  }
};
} // namespace cmd
