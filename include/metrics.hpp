#pragma once

#include <atomic>
#include <chrono>
#include <fstream>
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
    double rssMB = 0.0;
    double cycleMs = 0.0;
    double msgPerSec = 0.0;
    uint64_t totalMessages = 0;
  };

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
    m_current.uiCpuPercent = m_uiMeter.cpuPercent();
    m_current.cycleMs = m_avgCycleMs;
  }

  [[nodiscard]] const Stats &stats() const noexcept { return m_current; }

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
