#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/resource.h>
#include <unistd.h>

class ThreadCpuMeter {
public:
  void tick() noexcept {
    const auto now = std::chrono::steady_clock::now();
    const double wallSec =
        std::chrono::duration<double>(now - m_lastWall).count();

    if (wallSec >= 1.0) {
      const double cpuSec = getThreadCpuSeconds();
      const double pct = ((cpuSec - m_lastCpuSec) / wallSec) * 100.0;
      m_cpuPercent.store(pct, std::memory_order_relaxed);
      m_lastCpuSec = cpuSec;
      m_lastWall = now;
    }
  }

  [[nodiscard]] double cpuPercent() const noexcept {
    return m_cpuPercent.load(std::memory_order_relaxed);
  }

private:
  static double getThreadCpuSeconds() noexcept {
    rusage usage{};
    getrusage(RUSAGE_THREAD, &usage);
    const double user = static_cast<double>(usage.ru_utime.tv_sec) +
                        static_cast<double>(usage.ru_utime.tv_usec) * 1e-6;
    const double sys = static_cast<double>(usage.ru_stime.tv_sec) +
                       static_cast<double>(usage.ru_stime.tv_usec) * 1e-6;
    return user + sys;
  }

  std::chrono::steady_clock::time_point m_lastWall =
      std::chrono::steady_clock::now();
  double m_lastCpuSec = getThreadCpuSeconds();
  std::atomic<double> m_cpuPercent{0.0};
};

class ProcessMetrics {
public:
  struct Stats {
    double totalCpuPercent = 0.0;
    double uiCpuPercent = 0.0;
    double mqttCpuPercent = 0.0; // Sum of MQTTAsync_rcv + MQTTAsync_send
    double rssMB = 0.0;
    double cycleMs = 0.0;
    double msgPerSec = 0.0;
    uint64_t totalMessages = 0;
  };
  double m_lastMqttCpuSec = getMqttThreadsCpuSeconds();
  // Call from mqtt for each message
  void recordMessage() noexcept {
    m_msgCount.fetch_add(1, std::memory_order_relaxed);
  }

  void updateUiCycle(double latestCycleMs, uint64_t currentTotalMessages) {
    m_uiMeter.tick();
    m_avgCycleMs = (m_avgCycleMs == 0.0)
                       ? latestCycleMs
                       : (m_avgCycleMs * 0.9 + latestCycleMs * 0.1);

    const auto now = std::chrono::steady_clock::now();
    const double wallSec =
        std::chrono::duration<double>(now - m_lastWall).count();

    if (wallSec >= 1.0) {
      const double cpuSec = getProcessCpuSeconds();
      m_current.totalCpuPercent = ((cpuSec - m_lastCpuSec) / wallSec) * 100.0;
      m_current.rssMB = getCurrentRssMB();
      m_current.msgPerSec =
          static_cast<double>(currentTotalMessages - m_lastMsgCount) / wallSec;
      m_current.totalMessages = currentTotalMessages;

      m_lastMsgCount = currentTotalMessages;
      m_lastCpuSec = cpuSec;
      m_lastWall = now;
    }
    const double mqttCpuSec = getMqttThreadsCpuSeconds();
    // Guard against negative delta if Paho restarts/recreates threads on
    // reconnect
    if (mqttCpuSec >= m_lastMqttCpuSec) {
      m_current.mqttCpuPercent =
          ((mqttCpuSec - m_lastMqttCpuSec) / wallSec) * 100.0;
    } else {
      m_current.mqttCpuPercent = 0.0;
    }
    m_lastMqttCpuSec = mqttCpuSec;

    m_current.uiCpuPercent = m_uiMeter.cpuPercent();
    m_current.cycleMs = m_avgCycleMs;
  }

  [[nodiscard]] const Stats &stats() const noexcept { return m_current; }
  static double getMqttThreadsCpuSeconds() {
    namespace fs = std::filesystem;
    const long clkTck = sysconf(_SC_CLK_TCK);
    if (clkTck <= 0)
      return 0.0;

    double totalSec = 0.0;
    std::error_code ec;

    for (const auto &entry : fs::directory_iterator("/proc/self/task", ec)) {
      // 1. Check thread name in /proc/self/task/<tid>/comm
      std::ifstream commFile(entry.path() / "comm");
      std::string name;
      if (!std::getline(commFile, name))
        continue;

      // Paho C/C++ names its background threads "MQTTAsync_rcv" and
      // "MQTTAsync_send"
      if (name.rfind("MQTTAsync", 0) != 0)
        continue;

      // 2. Parse utime (14th field) and stime (15th field) from
      // /proc/self/task/<tid>/stat
      std::ifstream statFile(entry.path() / "stat");
      std::string line;
      if (!std::getline(statFile, line))
        continue;

      // Skip past the "(comm)" field safely in case thread name contains
      // spaces/parens
      const auto closeParen = line.rfind(')');
      if (closeParen == std::string::npos || closeParen + 2 >= line.size())
        continue;

      std::istringstream iss(line.substr(closeParen + 2));
      std::string state;
      long long ppid = 0, pgrp = 0, session = 0, tty = 0, tpgid = 0;
      unsigned long flags = 0, minflt = 0, cminflt = 0, majflt = 0, cmajflt = 0;
      unsigned long long utime = 0, stime = 0;

      // Field 3 is state, fields 4..13 are 10 integers, fields 14 & 15 are
      // utime & stime
      if (iss >> state >> ppid >> pgrp >> session >> tty >> tpgid >> flags >>
          minflt >> cminflt >> majflt >> cmajflt >> utime >> stime) {
        totalSec +=
            static_cast<double>(utime + stime) / static_cast<double>(clkTck);
      }
    }

    return totalSec;
  }

private:
  static double getProcessCpuSeconds() noexcept {
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    const double user = static_cast<double>(usage.ru_utime.tv_sec) +
                        static_cast<double>(usage.ru_utime.tv_usec) * 1e-6;
    const double sys = static_cast<double>(usage.ru_stime.tv_sec) +
                       static_cast<double>(usage.ru_stime.tv_usec) * 1e-6;
    return user + sys;
  }

  static double getCurrentRssMB() {
    std::ifstream statm("/proc/self/statm");
    long totalPages = 0;
    long rssPages = 0;
    if (statm >> totalPages >> rssPages) {
      const long pageSize = sysconf(_SC_PAGESIZE);
      return static_cast<double>(rssPages * pageSize) / (1024.0 * 1024.0);
    }
    return 0.0;
  }
  std::atomic<uint64_t> m_msgCount{0};
  uint64_t m_lastMsgCount = 0;
  ThreadCpuMeter m_uiMeter{};
  std::chrono::steady_clock::time_point m_lastWall =
      std::chrono::steady_clock::now();
  double m_lastCpuSec = getProcessCpuSeconds();
  double m_avgCycleMs = 0.0;
  Stats m_current{.rssMB = getCurrentRssMB()};
};
