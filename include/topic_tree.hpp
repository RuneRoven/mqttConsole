#pragma once
#include "data.hpp"
#include "payload_ring.hpp"
#include "ui_types.hpp"
#include "window_box.hpp"
#include <chrono>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ui {
class TopicTree {
public:
  struct TopicNode {
    std::string name;
    std::string fullPath;
    std::string payload;
    std::chrono::system_clock::time_point lastTimestamp;
    int searchStart{-1};
    int searchEnd{-1};
    bool expanded = false;
    bool selected = false;
    int rowNr = 0;
    std::map<std::string, std::unique_ptr<TopicNode>> children;
    TopicNode *parent = nullptr;
    std::unique_ptr<PayloadRing> log;
  };

  // Core operations called by UI
  void mergeFromData(const std::unordered_map<std::string, PayloadEntry> &data);
  void handleKey(int inputKey, int visibleHeight);
  void search(const std::string &searchStr);
  void collapseTopics();
  void draw(const WindowBox &win, bool searchActive);

  // Configuration & read-only accessors
  void setMaxLogSize(std::size_t maxLogSize) { m_maxLogSize = maxLogSize; }
  std::size_t maxLogSize() const { return m_maxLogSize; }
  std::size_t topicCount() const { return m_topicIndex.size(); }
  const TopicNode *selectedNode() const { return m_selectedNode; }

  // Shared timestamp formatter (also usable by UI::drawPayload)
  static std::string
  formatTimestamp(std::chrono::system_clock::time_point timestamp);

private:
  static std::vector<std::string> splitTopic(const std::string &topic);
  void addPayload(TopicNode *node, const std::string &value,
                  const std::chrono::system_clock::time_point &timestamp);
  bool searchTree(TopicNode *node, const std::string &term,
                  std::vector<const TopicNode *> &results);
  void collapseAllChildren(TopicNode *node);
  void updateLayout(TopicNode *node, int &row, int visibleHeight);
  void drawNode(const WindowBox &win, TopicNode *node, int &row, int depth,
                bool searchActive);

  std::unique_ptr<TopicNode> m_root;
  std::unordered_map<std::string, TopicNode *> m_topicIndex;
  TopicNode *m_selectedNode = nullptr;

  std::size_t m_maxLogSize{MaxLogSize};
  int m_selectedRow{0};
  int m_numberOfVisibleRows{0};
  int m_scrollOffset{0};
};
} // namespace ui
