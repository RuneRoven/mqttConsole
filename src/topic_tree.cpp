#include "topic_tree.hpp"
#include <algorithm>
#include <format>

namespace ui {
std::string
TopicTree::formatTimestamp(std::chrono::system_clock::time_point timestamp) {
  auto timeMs = std::chrono::floor<std::chrono::milliseconds>(timestamp);
  return std::format("{:%Y-%m-%dT%H:%M:%S}", timeMs);
}

std::vector<std::string> TopicTree::splitTopic(const std::string &topic) {
  std::vector<std::string> parts;
  std::string part;
  for (char topicChar : topic) {
    if (topicChar == '/') {
      if (!part.empty()) {
        parts.push_back(part);
        part.clear();
      }
    } else {
      part += topicChar;
    }
  }
  if (!part.empty()) {
    parts.push_back(part);
  }
  return parts;
}

void TopicTree::addPayload(
    TopicNode *node, const std::string &value,
    const std::chrono::system_clock::time_point &timestamp) {
  node->payload = value;
  node->lastTimestamp = timestamp;

  if (!node->log) {
    node->log = std::make_unique<PayloadRing>(m_maxLogSize);
  }
  if (node->log->capacity() != m_maxLogSize) {
    node->log->resize(m_maxLogSize);
  }

  std::string logLine = formatTimestamp(timestamp) + " :  " + value;
  node->log->push(logLine);
}

void TopicTree::mergeFromData(
    const std::unordered_map<std::string, PayloadEntry> &data) {
  if (data.empty()) {
    return;
  }

  if (!m_root) {
    m_root = std::make_unique<TopicNode>();
    m_root->name = "#";
    m_root->fullPath = "/";
    m_root->expanded = true;
    m_topicIndex.clear();
  }

  for (const auto &[topic, entry] : data) {
    if (auto it = m_topicIndex.find(topic); it != m_topicIndex.end()) {
      TopicNode *node = it->second;
      if (node->lastTimestamp != entry.timestamp) {
        addPayload(node, entry.payload, entry.timestamp);
      }
      continue;
    }

    auto parts = splitTopic(topic);
    TopicNode *current = m_root.get();
    std::string path;

    for (const auto &part : parts) {
      path += "/" + part;
      auto leaf = current->children.find(part);
      if (leaf == current->children.end()) {
        auto node = std::make_unique<TopicNode>();
        node->name = part;
        node->fullPath = path;
        node->expanded = false;
        node->parent = current;
        leaf = current->children.emplace(part, std::move(node)).first;
      }
      current = leaf->second.get();
    }

    m_topicIndex.emplace(topic, current);
    addPayload(current, entry.payload, entry.timestamp);
  }
}

void TopicTree::handleKey(int inputKey, int visibleHeight) {
  if (!m_root) {
    return;
  }

  switch (inputKey) {
  case Keys::Down:
    if (m_selectedRow + 1 >= m_numberOfVisibleRows) {
      break;
    }
    m_selectedNode = nullptr;
    m_selectedRow++;
    if (m_selectedRow >= m_scrollOffset + visibleHeight) {
      m_scrollOffset = m_selectedRow - visibleHeight + 1;
    }
    break;

  case Keys::Up:
    if (m_selectedRow > 0) {
      m_selectedNode = nullptr;
      m_selectedRow--;
    }
    m_scrollOffset = std::min(m_scrollOffset, m_selectedRow);
    break;

  case Keys::Left:
    if (m_selectedNode == nullptr || m_selectedNode->name == "#") {
      break;
    }
    if (m_selectedNode->expanded) {
      m_selectedNode->expanded = false;
      collapseAllChildren(m_selectedNode);
    } else if (m_selectedNode->parent != nullptr) {
      TopicNode *parent = m_selectedNode->parent;
      parent->expanded = false;
      collapseAllChildren(parent);
      m_selectedNode = parent;
      m_selectedRow = parent->rowNr;
      m_scrollOffset = std::min(m_scrollOffset, m_selectedRow);
    }
    break;

  case Keys::Right:
  case Keys::Enter:
    if (m_selectedNode != nullptr && !m_selectedNode->children.empty()) {
      m_selectedNode->expanded = true;
    }
    break;

  default:
    break;
  }
}

void TopicTree::search(const std::string &searchStr) {
  std::vector<const TopicNode *> results;
  searchTree(m_root.get(), searchStr, results);
}

bool TopicTree::searchTree(TopicNode *node, const std::string &term,
                           std::vector<const TopicNode *> &results) {
  if (node == nullptr) {
    return false;
  }

  std::size_t pos = term.empty() ? std::string::npos : node->name.find(term);
  bool selfMatch = pos != std::string::npos;

  node->searchStart = selfMatch ? static_cast<int>(pos) : -1;
  node->searchEnd = selfMatch ? static_cast<int>(term.length()) : -1;
  if (selfMatch) {
    results.push_back(node);
  }

  bool childMatch = false;
  for (const auto &[_, child] : node->children) {
    if (searchTree(child.get(), term, results)) {
      childMatch = true;
    }
  }

  node->expanded = childMatch;
  return selfMatch || childMatch;
}

void TopicTree::collapseTopics() {
  if (!m_root) {
    return;
  }
  for (const auto &[_, child] : m_root->children) {
    child->expanded = false;
  }
}

void TopicTree::collapseAllChildren(TopicNode *node) {
  if (node == nullptr) {
    return;
  }
  for (auto &[_, child] : node->children) {
    child->expanded = false;
    collapseAllChildren(child.get());
  }
}

void TopicTree::updateLayout(TopicNode *node, int &row, int visibleHeight) {
  if (node == nullptr) {
    return;
  }

  node->rowNr = row;

  if (m_selectedNode != nullptr) {
    node->selected = (node == m_selectedNode);
    if (node->selected) {
      int delta = row - m_selectedRow;
      if (delta != 0) {
        m_selectedRow = row;
        m_scrollOffset = std::max(0, m_scrollOffset + delta);
      }
      if (m_selectedRow >= m_scrollOffset + visibleHeight) {
        m_scrollOffset = m_selectedRow - visibleHeight + 1;
      } else if (m_selectedRow < m_scrollOffset) {
        m_scrollOffset = m_selectedRow;
      }
    }
  } else if (row == m_selectedRow) {
    node->selected = true;
    m_selectedNode = node;
  } else {
    node->selected = false;
  }

  row++;
  m_numberOfVisibleRows = row;

  if (node->expanded) {
    for (const auto &[_, child] : node->children) {
      updateLayout(child.get(), row, visibleHeight);
    }
  }
}

void TopicTree::draw(const WindowBox &win, bool searchActive) {
  if (!m_root || win.win == nullptr) {
    return;
  }

  int layoutRow = 0;
  m_numberOfVisibleRows = 0;
  updateLayout(m_root.get(), layoutRow, win.height);

  int row = 0;
  drawNode(win, m_root.get(), row, 0, searchActive);
}

void TopicTree::drawNode(const WindowBox &win, TopicNode *node, int &row,
                         int depth, bool searchActive) {
  if (node == nullptr || row >= m_scrollOffset + win.height) {
    return;
  }

  if (row >= m_scrollOffset) {
    int displayRow = row - m_scrollOffset;
    std::string indent(static_cast<std::size_t>(depth) * 2U, ' ');
    const char *symbol = " ";
    if (!node->children.empty()) {
      symbol = node->expanded ? "-" : "+";
    }

    if (node->selected) {
      wattron(win.win, A_REVERSE);
    }
    mvwprintw(win.win, displayRow, 2, "%s%s %s", indent.c_str(), symbol,
              node->name.c_str());
    if (node->selected) {
      wattroff(win.win, A_REVERSE);
    }

    if (searchActive && node->searchStart != -1) {
      wattron(win.win, A_REVERSE);
      mvwprintw(win.win, displayRow,
                4 + node->searchStart + static_cast<int>(indent.length()), "%s",
                node->name.substr(node->searchStart, node->searchEnd).c_str());
      wattroff(win.win, A_REVERSE);
    }
  }

  row++;
  if (node->expanded) {
    for (const auto &[_, child] : node->children) {
      if (row >= m_scrollOffset + win.height) {
        break;
      }
      drawNode(win, child.get(), row, depth + 1, searchActive);
    }
  }
}
} // namespace ui
