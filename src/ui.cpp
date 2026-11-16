#include "ui.hpp"
#include "metrics.hpp"
#include "mqtt.hpp"
#include <chrono>
#include <cmath>
#include <cmd.hpp>
#include <cstdint>
#include <format>
#include <json.hpp>
#include <ncurses.h>
#include <sstream>
#include <string>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <vector>
inline size_t g_maxLogSize = MaxLogSize;
constexpr int ThreadSleep = 50;
void disableFlowControl() {
  termios tio{};
  if (tcgetattr(STDIN_FILENO, &tio) != 0) {
    return; // stdin isn't a terminal, nothing to configure
  }
  tio.c_iflag &= ~static_cast<tcflag_t>(IXON);
  tcsetattr(STDIN_FILENO, TCSANOW, &tio);
}
std::vector<std::string> UI::formatPayload(const std::string &raw) {
  std::string text;
  if (auto pretty = json::tryPrettyPrintJson(raw)) {
    text = std::move(*pretty);
  } else {
    text = raw;
  }

  std::vector<std::string> lines;
  std::istringstream sStream(text);
  std::string line;
  while (std::getline(sStream, line)) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    lines.push_back(std::move(line));
  }
  return lines;
}
UI::UI(cmd::CommandQueue &uiToMqttQueue, cmd::CommandQueue &mqttToUiQueue,
       SharedData &sharedData, const ThreadCpuMeter &mqttCpuMeter)
    : m_uiToMqttQueue(uiToMqttQueue), m_mqttToUiQueue(mqttToUiQueue),
      m_sharedData(sharedData), m_mqttCpuMeter(mqttCpuMeter) {
  // 1. Initialize ncurses
  initscr();
  cbreak();
  noecho();
  keypad(stdscr, TRUE);
  nodelay(stdscr, TRUE);
  curs_set(0);
  refresh(); // Ensures stdscr is initialized in the virtual buffer

  // 2. Setup colors and create layout
  initColors();
  initWindows();
}
UI::~UI() {
  destroyWindows();
  endwin();
}
void UI::initColors() {
  if (!has_colors()) {
    return;
  }

  start_color();
  use_default_colors();
  init_pair(ColorPairs::SelectedLeftRow, COLOR_WHITE, COLOR_MAGENTA);
  init_pair(ColorPairs::Connected, COLOR_BLACK, COLOR_GREEN);
  init_pair(ColorPairs::Disconnected, COLOR_WHITE, COLOR_RED);
  init_pair(ColorPairs::SelectedTopControl, COLOR_BLACK, COLOR_YELLOW);
}
UI::WindowBox UI::createWindow(int height, int width, int startY, int startX) {
  WindowBox box;
  // Ensure height and width are at least 1 so newwin never fails on tiny
  // terminals
  box.win = newwin(std::max(1, height), std::max(1, width), startY, startX);
  if (box.win) {
    getmaxyx(box.win, box.height, box.width);
  }
  return box;
}
UI::WindowBox UI::createPaddedChild(const WindowBox &parent, int parentY,
                                    int parentX, int offset) {
  int innerH = parent.height - (offset * 2);
  int innerW = parent.width - (offset * 2);
  return createWindow(innerH, innerW, parentY + offset, parentX + offset);
}
void UI::destroyWindows() {
  // Always destroy inner child windows before their parent border windows
  m_leftWin.destroy();
  m_rightWin.destroy();
  m_leftWinParent.destroy();
  m_rightWinParent.destroy();
  m_topWin.destroy();
  m_bottomWin.destroy();
}
void UI::initWindows() {
  destroyWindows(); // Guarantees a clean slate

  // Remember: ncurses always uses (y, x) -> (height, width)
  getmaxyx(stdscr, m_screenHeight, m_screenWidth);

  int topHeight = std::max<int>(3, m_screenHeight / WinProps::WinTopHeightMin);
  int bottomHeight =
      3; // You can swap this for a WinProps constant later if you'd like
  int middleHeight = std::max(1, m_screenHeight - topHeight - bottomHeight);

  int leftWidth = std::max<int>(WinProps::WinLeftWidthMin, m_screenWidth / 4);
  int rightWidth = std::max(1, m_screenWidth - leftWidth);

  // 1. Top and Bottom bars
  m_topWin = createWindow(topHeight, m_screenWidth, 0, 0);
  m_bottomWin =
      createWindow(bottomHeight, m_screenWidth, topHeight + middleHeight, 0);

  // 2. Left pane (parent border + padded child)
  m_leftWinParent = createWindow(middleHeight, leftWidth, topHeight, 0);
  m_leftWin =
      createPaddedChild(m_leftWinParent, topHeight, 0, m_childScreenOffset);

  // 3. Right pane (parent border + padded child)
  m_rightWinParent =
      createWindow(middleHeight, rightWidth, topHeight, leftWidth);
  m_rightWin = createPaddedChild(m_rightWinParent, topHeight, leftWidth,
                                 m_childScreenOffset);
}
void UI::drawTitles() {
  if (m_connected)
    mvwprintw(m_topWin.win, 0, 2, " Connected");
  else
    mvwprintw(m_topWin.win, 0, 2, " Disconnected");

  mvwprintw(m_leftWinParent.win, 0, 2, " Topics ");
  mvwprintw(m_rightWinParent.win, 0, 2, " Messages ");
  if (m_pause) {
    PausedText.blink(m_rightWinParent.win);
  }
  if (m_searchActive) {
    PausedText.blink(m_leftWinParent.win);
  }
  switch (m_selectedWindow) {
  case SelectedWindow::TOP:
    wattron(m_topWin.win, A_REVERSE);
    if (m_connected)
      ConnectedText.draw(m_topWin.win);
    else
      DisconnectedText.draw(m_topWin.win);
    wattroff(m_topWin.win, A_REVERSE);
    break;
  case SelectedWindow::LEFT:
    wattron(m_leftWinParent.win, A_REVERSE);
    mvwprintw(m_leftWinParent.win, 0, 2, " Topics ");
    wattroff(m_leftWinParent.win, A_REVERSE);
    break;
  case SelectedWindow::RIGHT:
    wattron(m_rightWinParent.win, A_REVERSE);
    mvwprintw(m_rightWinParent.win, 0, 2, " Messages ");
    wattroff(m_rightWinParent.win, A_REVERSE);
    break;
  default:
    break;
  }
}
void UI::drawTopControls() {
  int usedWidth = 2;
  int yPos = 1;
  int xPos = 2; // y is row, x is column
  if (m_connected) {
    m_topControls[TopControlKeys::Connect].text = "Disconnect";
  } else {
    m_topControls[TopControlKeys::Connect].text = "Connect";
  }
  for (int i = 0; i < NControls; i++) {
    if (i == 0) { // if first item, start at beginning.
      yPos = 1;
      xPos = 2;
    } else {
      if (usedWidth + m_topControls[i].text.length() + 1 >=
          m_screenWidth) { // does not fit on current line, start new line
        yPos++;
        xPos = 2;
        usedWidth = 2;
      } else {
        xPos = usedWidth + 1;
      }
    }
    m_topControls[i].y = yPos;
    m_topControls[i].x = xPos;
    usedWidth = int(m_topControls[i].text.length() + xPos);
    if (i == m_currentTopControl && m_selectedWindow == SelectedWindow::TOP) {
      wattron(m_topWin.win, A_REVERSE);
      mvwprintw(m_topWin.win, yPos, xPos, "%s", m_topControls[i].text.c_str());
      wattroff(m_topWin.win, A_REVERSE);
    } else {
      mvwprintw(m_topWin.win, yPos, xPos, "%s", m_topControls[i].text.c_str());
    }
  }
}
void UI::drawMetrics() {
  int usedWidth = 2;
  int yPos = 1;
  int xPos = 2; // y is row, x is column
  const auto &s = m_metrics.stats();
  double mqttCpu = std::max(0.0, s.totalCpuPercent - s.uiCpuPercent);
  double refreshRate =
      std::round(1000.0 / (double{ThreadSleep} + s.cycleMs)); // NOLINT
  std::string text = std::format(
      "CPU Tot: {:.1f}% | CPU UI: {:.1f}% | CPU Mqtt: {:.1f}% | MEM: "
      "{:.1f} MB | Topics: {} | Rate: {:.0f} msg/s ({} total) | Cycle: {:.2f} "
      "ms | Fps: {:.2f}",
      s.totalCpuPercent, s.uiCpuPercent, mqttCpu, s.rssMB, m_topicIndex.size(),
      s.msgPerSec, s.totalMessages, s.cycleMs, refreshRate);

  mvwprintw(m_bottomWin.win, yPos, xPos, "%s", text.c_str());
}
void UI::updateTreeLayout(TopicNode *node, int &row) {
  if (node == nullptr)
    return;

  node->rowNr = row;

  if (m_selectedNode != nullptr) {
    node->selected = (node == m_selectedNode);
    if (node->selected) {
      int delta = row - m_selectedRow;
      if (delta != 0) {
        m_selectedRow = row;
        m_scrollOffset = std::max(0, m_scrollOffset + delta);
      }
      // Prevent node to be off screen
      if (m_selectedRow >= m_scrollOffset + m_leftWin.height) {
        m_scrollOffset = m_selectedRow - m_leftWin.height + 1;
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
      updateTreeLayout(child.get(), row);
    }
  }
}
void UI::drawTopicNode(TopicNode *node, int &row, int depth) {
  if (node == nullptr)
    return;

  // Stop recursion once we pass the bottom edge of the visible window
  if (row >= m_scrollOffset + m_leftWin.height)
    return;

  if (row >= m_scrollOffset) {
    int displayRow = row - m_scrollOffset;
    std::string indent(depth * 2LU, ' '); // 2 spaces per depth
    std::string symbol = " ";
    if (!node->children.empty()) {
      symbol = node->expanded ? "-" : "+";
    }

    if (node->selected)
      wattron(m_leftWin.win, A_REVERSE);
    mvwprintw(m_leftWin.win, displayRow, 2, "%s%s %s", indent.c_str(),
              symbol.c_str(), node->name.c_str());
    if (node->selected)
      wattroff(m_leftWin.win, A_REVERSE);

    if (m_searchActive && node->searchStart != -1) {
      wattron(m_leftWin.win, A_REVERSE);
      mvwprintw(m_leftWin.win, displayRow,
                4 + node->searchStart + static_cast<int>(indent.length()), "%s",
                node->name.substr(node->searchStart, node->searchEnd).c_str());
      wattroff(m_leftWin.win, A_REVERSE);
    }
  }

  row++;
  if (node->expanded) {
    for (const auto &[_, child] : node->children) {
      if (row >= m_scrollOffset + m_leftWin.height)
        break;
      drawTopicNode(child.get(), row, depth + 1);
    }
  }
}
void UI::collapseAllChildren(TopicNode *node) {
  if (node == nullptr)
    return;
  for (auto &[_, child] : node->children) {
    child->expanded = false;
    collapseAllChildren(child.get()); // recursively collapse deeper levels
  }
}
void UI::drawPayload() {
  if (m_selectedNode == nullptr)
    return;

  const int col = 1;
  const int maxRows = m_rightWin.height - 1;
  const int maxCols = m_rightWin.width - col - 1;
  if (maxRows <= 0 || maxCols <= 0)
    return;

  auto drawLines = [&](const auto &lines, int startRow) {
    int displayRow = startRow;
    for (size_t i = 0; i < lines.size() && displayRow < maxRows; i++) {
      const std::string &line = lines[i];
      if (line.empty()) {
        displayRow++;
        continue;
      }
      size_t pos = 0;
      while (pos < line.size() && displayRow < maxRows) {
        size_t chunkLen =
            std::min(static_cast<size_t>(maxCols), line.size() - pos);
        mvwaddnstr(m_rightWin.win, displayRow, col, line.c_str() + pos,
                   static_cast<int>(chunkLen));
        displayRow++;
        pos += chunkLen;
      }
    }
  };

  if (g_maxLogSize > 1 && m_selectedNode->log &&
      m_selectedNode->log->size() > 0) {
    drawLines(*m_selectedNode->log, 0);
  } else if (!m_selectedNode->payload.empty()) {
    int startRow = 0;
    if (m_selectedNode->lastTimestamp !=
            std::chrono::system_clock::time_point{} &&
        maxRows > 0) {
      std::string header =
          "Last update: " + timestamp(m_selectedNode->lastTimestamp);
      mvwaddnstr(m_rightWin.win, 0, col, header.c_str(), maxCols);
      startRow = 1;
    }
    std::vector<std::string> payloadLines =
        formatPayload(m_selectedNode->payload);
    drawLines(payloadLines, startRow);
  }
}

void UI::drawTopics() {
  if (!m_topicTree)
    return;
  int layoutRow = 0;
  m_numberOfVisibleRows = 0;
  updateTreeLayout(m_topicTree.get(), layoutRow);
  int row = 0;
  drawTopicNode(m_topicTree.get(), row, 0);
}
void UI::drawMetricsOnly() {
  if (m_bottomWin.win == nullptr)
    return;

  werase(m_bottomWin.win);
  box(m_bottomWin.win, 0, 0);
  drawMetrics();
  wnoutrefresh(m_bottomWin.win);
  doupdate();
}
void UI::drawUI() {
  int newH = 0;
  int newW = 0;
  getmaxyx(stdscr, newH, newW);

  if (m_needsLayout || newH != m_screenHeight || newW != m_screenWidth) {
    m_uiDirty = true;
    m_needsLayout = false;
    clear(); // Clears artifacts left behind on stdscr after shrinking
    wnoutrefresh(stdscr);
    updateLayout();
  }

  if (m_uiDirty) {

    // Group windows for batch operations (order matters: parents before
    // children!)
    std::array<WINDOW *, 6> allWindows = {m_topWin.win,         m_bottomWin.win,
                                          m_leftWinParent.win,  m_leftWin.win,
                                          m_rightWinParent.win, m_rightWin.win};

    std::array<WINDOW *, 4> borderedWindows = {m_topWin.win, m_bottomWin.win,
                                               m_leftWinParent.win,
                                               m_rightWinParent.win};

    // 1. Erase all virtual buffers
    for (WINDOW *win : allWindows) {
      if (win != nullptr)
        werase(win);
    }

    // 2. Draw borders on outer/parent windows
    for (WINDOW *win : borderedWindows) {
      if (win != nullptr)
        box(win, 0, 0);
    }

    // 3. Draw content
    drawTitles();
    drawTopControls();
    drawTopics();
    if (!m_pause) {
      drawPayload();
    }
    drawMetrics(); // Ready whenever you want to draw into m_bottomWin.win

    // 4. Stage all layers and flush once to terminal
    for (WINDOW *win : allWindows) {
      if (win != nullptr)
        wnoutrefresh(win);
    }
    doupdate();
  } else {
    drawMetricsOnly();
  }
}
void UI::updateLayout() {
  getmaxyx(stdscr, m_screenHeight, m_screenWidth);

  int topHeight = WinProps::DesiredTopHeight; // Consistent across init & resize
  int bottomHeight = 3; // Or WinProps::DesiredBottomHeight
  int middleHeight = std::max(3, m_screenHeight - topHeight - bottomHeight);

  int leftWidth = std::max<int>(WinProps::WinLeftWidthMin, m_screenWidth / 4);
  int rightWidth = std::max(3, m_screenWidth - leftWidth);

  // 1. Top & Bottom bars
  m_topWin.resizeAndMove(topHeight, m_screenWidth, 0, 0);
  m_bottomWin.resizeAndMove(bottomHeight, m_screenWidth,
                            topHeight + middleHeight, 0);

  // 2. Left pane (parent + padded child)
  m_leftWinParent.resizeAndMove(middleHeight, leftWidth, topHeight, 0);
  m_leftWin.resizeAndMove(middleHeight - (m_childScreenOffset * 2),
                          leftWidth - (m_childScreenOffset * 2),
                          topHeight + m_childScreenOffset, m_childScreenOffset);

  // 3. Right pane (parent + padded child)
  m_rightWinParent.resizeAndMove(middleHeight, rightWidth, topHeight,
                                 leftWidth);
  m_rightWin.resizeAndMove(middleHeight - (m_childScreenOffset * 2),
                           rightWidth - (m_childScreenOffset * 2),
                           topHeight + m_childScreenOffset,
                           leftWidth + m_childScreenOffset);
}
void UI::displayError(const std::string &msg) const {
  // Create a 2-row popup window
  int popupHeight = 3; // Fixed height
  int popupWidth =
      std::min((m_screenWidth - 4), static_cast<int>(msg.length() + 4));
  int popupX =
      std::max(1, (m_screenWidth - popupWidth) / 2); // Center horizontally
  int popupY =
      std::max(1, (m_screenHeight - popupHeight) / 2); // Center vertically

  WINDOW *popup = newwin(popupHeight, popupWidth, popupY, popupX);
  box(popup, 0, 0);
  ErrorText.blink(popup);
  wmove(popup, 1, 0);
  mvwprintw(popup, 1, 2, "%s", msg.c_str());
  wrefresh(popup);
  int inputKey;

  while ((inputKey = wgetch(popup)) != Keys::Enter &&
         inputKey != Keys::Esc) { // Use wgetch(popup) to capture input in the
                                  // popup wait
  }
}
bool UI::stringInputPopup(std::string &title, std::string &editStr,
                          bool numeric) {
  int popupWidth = std::min<int>(m_screenWidth - StringPopupWin::Margin,
                                 StringPopupWin::MaxWidth);
  int popupX =
      std::max(1, (m_screenWidth - popupWidth) / 2); // Center horizontally
  int popupY = std::max(1, (m_screenHeight - StringPopupWin::Height) /
                               2); // Center vertically

  std::string newString = editStr;
  WINDOW *popup = newwin(StringPopupWin::Height, popupWidth, popupY, popupX);
  keypad(popup, TRUE);
  echo(); // Enable echoing of typed characters
  auto drawPopup = [&]() {
    werase(popup);
    box(popup, 0, 0);
    // wattron(popup, A_REVERSE);
    mvwprintw(popup, 0, 2, " %s ", title.c_str());
    // wattroff(popup, A_REVERSE);

    curs_set(1); // Show the cursor
    // Clear the line inside the popup and reprint the text
    wmove(popup, 1, 2);
    wclrtoeol(popup); // Clear to end of line
    mvwprintw(popup, 1, 2, "%s", newString.c_str());
    // wrefresh(popup);
    wnoutrefresh(popup);
  };
  int inputKey;
  drawPopup();
  doupdate();

  while ((inputKey = wgetch(popup)) != Keys::Enter &&
         inputKey !=
             Keys::Esc) { // Use wgetch(popup) to capture input in the popup
    if (inputKey == Keys::BackspaceNcurses ||
        inputKey == Keys::Backspace) { // Handle backspace
      if (!newString.empty()) {
        newString.pop_back();
      }
    } else if (isprint(inputKey) != 0) { // Only accept printable characters
      if (newString.length() <
          popupWidth - StringPopupWin::Margin) { // Limit input length to fit
                                                 // inside the box
        if ((inputKey >= '0' && inputKey <= '9' && numeric) || !numeric) {
          newString += static_cast<char>(inputKey);
        }
      }
    }

    // Clear the line inside the popup and reprint the text
    // wmove(popup, 1, 2);
    // wclrtoeol(popup); // Clear to end of line
    // mvwprintw(popup, 1, 2, "%s", newString.c_str());
    // wrefresh(popup);
    if (editStr.empty()) {
      search(newString);
    }
    drawUI();
    drawPopup();
    doupdate();
  }
  noecho();    // Disable echoing
  curs_set(0); // Hide the cursor
  delwin(popup);
  if (inputKey == Keys::Enter) {
    if (editStr != newString) {
      editStr = newString;
      return true;
    }
  }
  return false;
}
void UI::topControlKeyHandler(int inputKey) {
  switch (inputKey) {
  case Keys::Left:
  case Keys::Up:
    moveTopControlSelection(-1);
    break;
  case Keys::Right:
  case Keys::Down:
    moveTopControlSelection(1);
    break;
  case Keys::Enter:
    activateTopControl();
    break;
  default:
    break;
  }
}
void UI::moveTopControlSelection(int direction) {
  constexpr int MaxSkip = 2;
  for (int step = 1; step <= MaxSkip; step++) {
    int target = m_currentTopControl + (direction * step);
    bool inRange = target >= 0 && target < NControls;
    if (inRange && m_topControls[static_cast<std::size_t>(target)].selectable) {
      m_currentTopControl = target;
      return;
    }
  }
}
void UI::activateTopControl() {
  switch (m_currentTopControl) {
  case TopControlKeys::Connect:
    m_uiToMqttQueue.send(m_connected ? cmd::CmdType::CmdDisconnect
                                     : cmd::CmdType::CmdConnect);
    break;
  case TopControlKeys::LogLimit:
    editLogLimit();
    break;
  case TopControlKeys::Quit:
    m_running = false;
    m_uiToMqttQueue.send(cmd::CmdType::CmdQuit);
    break;
  default:
    if (!m_connected) {
      editSelectedField(); // address, port, user, password, client id
    }
    break;
  }
}
// Edits whichever text field is selected and, if the edit was accepted,
// tells the MQTT thread about it. Does nothing for non-editable controls.
void UI::editSelectedField() {
  struct Field {
    int label;            // control whose text is shown as the popup title
    int value;            // control holding the string being edited
    cmd::CmdType command; // sent to the MQTT thread when the edit is accepted
    bool numeric;
  };
  static constexpr std::array EditableFields{
      Field{
          .label = TopControlKeys::Address,
          .value = TopControlKeys::AddressStr,
          .command = cmd::CmdType::CfgServer,
          .numeric = false,
      },
      Field{
          .label = TopControlKeys::Port,
          .value = TopControlKeys::PortStr,
          .command = cmd::CmdType::CfgPort,
          .numeric = true,
      },
      Field{
          .label = TopControlKeys::User,
          .value = TopControlKeys::UserStr,
          .command = cmd::CmdType::CfgUser,
          .numeric = false,
      },
      Field{
          .label = TopControlKeys::Pass,
          .value = TopControlKeys::PassStr,
          .command = cmd::CmdType::CfgPass,
          .numeric = false,
      },
      Field{
          .label = TopControlKeys::ClientID,
          .value = TopControlKeys::ClientIDStr,
          .command = cmd::CmdType::CfgClientId,
          .numeric = false,
      },
  };

  for (const Field &field : EditableFields) {
    if (field.label != m_currentTopControl) {
      continue;
    }
    std::string &value = m_topControls[field.value].text;
    if (stringInputPopup(m_topControls[field.label].text, value,
                         field.numeric)) {
      m_uiToMqttQueue.send(field.command, value);
    }
    return;
  }
}
void UI::editLogLimit() {
  stringInputPopup(m_topControls[TopControlKeys::LogLimit].text,
                   m_topControls[TopControlKeys::LogLimitStr].text, true);

  const std::string &text = m_topControls[TopControlKeys::LogLimitStr].text;
  auto limit = decltype(g_maxLogSize){}; // same type as g_maxLogSize
  auto result = std::from_chars(text.data(), text.data() + text.size(), limit);
  if (result.ec == std::errc{}) {
    g_maxLogSize = limit;
  }
}
void UI::leftControlKeyHandler(int inputKey) {
  if (!m_topicTree)
    return;

  switch (inputKey) {
  case Keys::Down:
    if (m_selectedRow + 1 >= m_numberOfVisibleRows)
      break;
    m_selectedNode = nullptr; // Release lock
    m_selectedRow++;
    if (m_selectedRow >= m_scrollOffset + m_leftWin.height)
      m_scrollOffset = m_selectedRow - m_leftWin.height + 1;
    break;

  case Keys::Up:
    if (m_selectedRow > 0) {
      m_selectedNode = nullptr; // Release lock
      m_selectedRow--;
    }
    m_scrollOffset = std::min(m_scrollOffset, m_selectedRow);
    break;

  case Keys::Left:
    if (m_selectedNode == nullptr || m_selectedNode->name == "#")
      break;
    if (m_selectedNode->expanded) {
      m_selectedNode->expanded = false;
      collapseAllChildren(m_selectedNode);
    } else if (m_selectedNode->parent != nullptr) {
      TopicNode *parent = m_selectedNode->parent;
      parent->expanded = false;
      collapseAllChildren(parent);
      m_selectedNode = parent; // Move selection to parent
      m_selectedRow = parent->rowNr;
      m_scrollOffset = std::min(m_scrollOffset, m_selectedRow);
    }
    break;

  case Keys::Right:
  case Keys::Enter:
    if (m_selectedNode != nullptr && !m_selectedNode->children.empty())
      m_selectedNode->expanded = true;
    break;

  default:
    break;
  }
}

void UI::rightControlKeyHandler(int inputKey) {
  if (inputKey == Keys::Space)
    m_pause = !m_pause;
}
void UI::handleCmd(const cmd::Command &cmd) {
  switch (cmd.type) {
  case cmd::CmdType::StatusConnected:
    m_connected = true;
    break;
  case cmd::CmdType::StatusDisconnected:
    m_connected = false;
    break;
  case cmd::CmdType::StatusFailed:
    displayError(std::get<std::string>(cmd.payload));
    break;
  case cmd::CmdType::CfgServer:
    m_topControls[TopControlKeys::AddressStr].text =
        std::get<std::string>(cmd.payload);
    break;
  case cmd::CmdType::CfgPort:
    m_topControls[TopControlKeys::PortStr].text =
        std::get<std::string>(cmd.payload);
    break;
  case cmd::CmdType::CfgClientId:
    m_topControls[TopControlKeys::ClientIDStr].text =
        std::get<std::string>(cmd.payload);
    break;
  case cmd::CmdType::CfgUser:
    m_topControls[TopControlKeys::UserStr].text =
        std::get<std::string>(cmd.payload);
    break;
  case cmd::CmdType::CfgPass:
    m_topControls[TopControlKeys::PassStr].text =
        std::get<std::string>(cmd.payload);
    break;
  case cmd::CmdType::CmdConnect:
  case cmd::CmdType::CmdDisconnect:
  case cmd::CmdType::CmdQuit:
    // UI -> MQTT only; the UI never receives these.
    break;
  }
}
std::string UI::timestamp(std::chrono::system_clock::time_point timestamp) {
  auto timeMs =
      std::chrono::floor<std::chrono::milliseconds>(timestamp); // floor to ms
  return std::format("{:%Y-%m-%dT%H:%M:%S}", timeMs);
}
std::vector<std::string> UI::splitTopic(const std::string &topic) {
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
  if (!part.empty())
    parts.push_back(part);
  return parts;
}
void UI::search(const std::string &searchStr) {
  std::vector<const TopicNode *> results;
  searchTree(m_topicTree.get(), searchStr, results);
}
bool UI::searchTree(TopicNode *node, const std::string &term,
                    std::vector<const TopicNode *> &results) {
  if (node == nullptr)
    return false;

  // match only this node's own name, not the full path
  size_t pos = term.empty() ? std::string::npos : node->name.find(term);
  bool selfMatch = pos != std::string::npos;

  node->searchStart = selfMatch ? (int)pos : -1;
  node->searchEnd = selfMatch ? int(term.length()) : -1;
  if (selfMatch)
    results.push_back(node);

  bool childMatch = false;
  for (const auto &[_, child] : node->children) {
    if (searchTree(child.get(), term, results))
      childMatch = true;
  }

  node->expanded = childMatch; // open only if something below me matched
  return selfMatch || childMatch;
}
void UI::addPayload(TopicNode *node, const std::string &value,
                    const std::chrono::system_clock::time_point &timestamp) {
  node->payload = value;
  node->lastTimestamp = timestamp;

  if (!node->log)
    node->log = std::make_unique<PayloadRing>(g_maxLogSize);
  if (node->log->capacity() != g_maxLogSize)
    node->log->resize(g_maxLogSize);

  std::string logLine = UI::timestamp(timestamp) + " :  " + value;
  node->log->push(logLine);
}
void UI::collapseTopics() {
  if (!m_topicTree)
    return;
  for (const auto &[_, child] : m_topicTree->children) {
    child->expanded = false;
  }
}
void UI::mergeTreeFromData(
    const std::unordered_map<std::string, PayloadEntry> &data) {
  if (data.empty())
    return;

  if (!m_topicTree) {
    m_topicTree = std::make_unique<TopicNode>();
    m_topicTree->name = "#";
    m_topicTree->fullPath = "/";
    m_topicTree->expanded = true;
    m_topicIndex.clear();
  }

  for (const auto &[topic, entry] : data) {
    // Check if topic exists in tree
    if (auto it = m_topicIndex.find(topic); it != m_topicIndex.end()) {
      TopicNode *node = it->second;
      if (node->lastTimestamp != entry.timestamp) {
        UI::addPayload(node, entry.payload, entry.timestamp);
      }
      continue;
    }

    // Create new branch
    auto parts = splitTopic(topic);
    TopicNode *current = m_topicTree.get();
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
    UI::addPayload(current, entry.payload, entry.timestamp);
  }
}
void UI::run() {
  disableFlowControl();  // capture Ctrl-S and Ctrl-Q as input
  nodelay(stdscr, TRUE); // getch() returns ERR immediately instead of blocking

  while (m_running) {
    auto cycleStart = std::chrono::steady_clock::now();

    if (m_sharedData.swapBuffers()) {
      mergeTreeFromData(m_sharedData.read());
      m_uiDirty = true;
    }

    // Drain every key currently queued (handles terminal autorepeat bursts
    // from holding a key down) instead of processing just one per tick.
    int inputKey;
    while ((inputKey = getch()) != ERR) {
      switch (inputKey) {
      case Keys::CtrlQ: {
        m_running = false;
        m_uiToMqttQueue.send(cmd::CmdType::CmdQuit);
        break;
      }
      case Keys::Tab:
        switch (m_selectedWindow) {
        case SelectedWindow::LEFT:
          m_selectedWindow = SelectedWindow::RIGHT;
          break;
        case SelectedWindow::RIGHT:
          m_selectedWindow = SelectedWindow::TOP;
          break;
        case SelectedWindow::TOP:
          m_selectedWindow = SelectedWindow::LEFT;
          break;
        }
        break;
      case Keys::CtrlF: {
        bool res = false;
        std::string title = "Search";
        std::string emptyStr;
        if (!m_searchActive) {
          m_searchActive = true;
          res = stringInputPopup(title, emptyStr, false);
        } else {
          m_searchActive = false;
        }
        break;
      }
      default:
        break;
      }

      switch (m_selectedWindow) {
      case SelectedWindow::TOP:
        topControlKeyHandler(inputKey);
        break;
      case SelectedWindow::LEFT:
        leftControlKeyHandler(inputKey);
        break;
      case SelectedWindow::RIGHT:
        rightControlKeyHandler(inputKey);
        break;
      }

      if (!m_running)
        break; // Ctrl-Q fired; stop draining further queued keys
    }

    drawUI(); // once per tick, not once per key — also now runs even with no
              // keypress

    cmd::Command cmd;
    if (m_mqttToUiQueue.tryPop(cmd)) {
      UI::handleCmd(cmd);
    }
    auto cycleEnd = std::chrono::steady_clock::now();
    double workMs =
        std::chrono::duration<double, std::milli>(cycleEnd - cycleStart)
            .count();

    m_metrics.updateUiCycle(workMs, m_sharedData.totalMessages());
    std::this_thread::sleep_for(std::chrono::milliseconds(ThreadSleep));
  }
}
