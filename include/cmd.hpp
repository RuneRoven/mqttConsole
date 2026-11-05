#pragma once
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <queue>
#include <string>
#include <variant>
namespace cmd {
/*struct Command {
  std::string topic;
  std::string subtopic;
  std::string message;
  // Add other fields as needed
  };*/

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
  /*void push(const Command &cmd) {
    std::lock_guard<std::mutex> lock(m_mtx);
    m_queue.push(cmd);
    m_cv.notify_one(); // Notify the MQTT thread
  }*/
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
  Command pop() {
    std::unique_lock<std::mutex> lock(m_mtx);
    m_cv.wait(lock, [this] { return !m_queue.empty(); }); // Wait for a command
    Command cmd = std::move(m_queue.front());
    m_queue.pop();
    return cmd;
  }
  bool try_pop(Command &cmd) {
    std::lock_guard<std::mutex> lock(m_mtx);
    if (m_queue.empty())
      return false;
    cmd = std::move(m_queue.front());
    m_queue.pop();
    return true;
  }
};
} // namespace cmd
