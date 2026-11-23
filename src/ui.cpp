#include "ui.hpp"
#include "json.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cmd.hpp>
#include <format>
#include <ncurses.h>
#include <ranges>
#include <sstream>
#include <string>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <vector>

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
  set_escdelay(25);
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
  // pair index, text color, background color
  init_pair(ColorPairs::WhiteAndMagenta, COLOR_WHITE, COLOR_MAGENTA);
  init_pair(ColorPairs::BlackAndGreen, COLOR_BLACK, COLOR_GREEN);
  init_pair(ColorPairs::GreenAndWhite, COLOR_GREEN, COLOR_WHITE);
  init_pair(ColorPairs::WhiteAndRed, COLOR_WHITE, COLOR_RED);
  init_pair(ColorPairs::BlackAndYellow, COLOR_BLACK, COLOR_YELLOW);
}
WindowBox UI::createWindow(int height, int width, int startY,
                           int startX) const {
  WindowBox box;
  // Ensure height and width are at least 1 so newwin never fails on tiny
  // terminals
  box.win = newwin(std::max(1, height), std::max(1, width), startY, startX);
  if (box.win != nullptr) {
    getmaxyx(box.win, box.height, box.width);
  }
  return box;
}
WindowBox UI::createPaddedChild(const WindowBox &parent, int parentY,
                                int parentX, int offset) const {
  int innerH = parent.height - (offset * 2);
  int innerW = parent.width - (offset * 2);
  return createWindow(innerH, innerW, parentY + offset, parentX + offset);
}
WindowBox UI::createCenteredPopup(int desiredHeight, int desiredWidth) const {
  int h = std::clamp(desiredHeight, 3, std::max(3, m_screenHeight - 2));
  int w = std::clamp(desiredWidth, 6, std::max(6, m_screenWidth - 4));
  int y = std::max(1, (m_screenHeight - h) / 2);
  int x = std::max(1, (m_screenWidth - w) / 2);

  WindowBox popup = createWindow(h, w, y, x);
  if (popup.win != nullptr) {
    keypad(popup.win, TRUE);
  }
  return popup;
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

  int topHeight = m_topCollapsed ? 2 : WinProps::DesiredTopHeight;
  int bottomHeight = WinProps::DesiredBottomHeight;
  int middleHeight = std::max(3, m_screenHeight - topHeight - bottomHeight);

  int leftWidth = std::max<int>(WinProps::WinLeftWidthMin,
                                (m_screenWidth * m_leftRightRatio) / 100);
  int rightWidth = std::max(3, m_screenWidth - leftWidth);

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
void UI::updateLayout() {
  getmaxyx(stdscr, m_screenHeight, m_screenWidth);

  int topHeight = m_topCollapsed ? 2 : WinProps::DesiredTopHeight;
  int bottomHeight = WinProps::DesiredBottomHeight;
  int middleHeight = std::max(3, m_screenHeight - topHeight - bottomHeight);
  int leftWidth =
      std::max<int>(WinProps::WinLeftWidthMin,
                    (m_screenWidth * m_leftRightRatio) / 100); // NOLINT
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
void UI::drawTitles() {
  if (m_connected)
    m_topWin.draw(TxtConnected, ColorPairs::GreenAndWhite);
  else
    m_topWin.draw(TxtDisconnected, ColorPairs::DefaultColor);
  m_leftWinParent.draw(TxtTopics);
  m_rightWinParent.draw(TxtMessages);
  if (m_pause) {
    m_rightWinParent.blink(TxtPaused);
  }
  if (m_searchActive) {
    m_leftWinParent.blink(TxtSearch);
  }
  switch (m_selectedWindow) {
  case SelectedWindow::TOP:
    if (m_connected)
      m_topWin.draw(TxtConnected, ColorPairs::BlackAndGreen);
    else
      m_topWin.marked(TxtDisconnected, ColorPairs::DefaultColor);
    break;
  case SelectedWindow::LEFT:
    m_leftWinParent.marked(TxtTopics);
    break;
  case SelectedWindow::RIGHT:
    m_rightWinParent.marked(TxtMessages);
    break;
  default:
    break;
  }
}
void UI::drawTopControls() {
  if (m_topCollapsed) {
    return;
  }

  int usedWidth = 2;
  int yPos = 1;
  int xPos = 2; // y is row, x is column
  TextElement menuItem{.y = yPos, .x = xPos, .text = ""};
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
      if (usedWidth + static_cast<int>(m_topControls[i].text.length()) + 1 >=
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
    menuItem = {
        .y = yPos,
        .x = xPos,
        .text = m_topControls[i].text.c_str(),
    }; // set the correct text to the element
    if (i == m_currentTopControl && m_selectedWindow == SelectedWindow::TOP) {
      m_topWin.marked(menuItem, ColorPairs::BlackAndYellow);
    } else {
      m_topWin.drawText(menuItem);
    }
  }
}
void UI::drawPayload() {
  const auto *selected = m_topics.selectedNode();
  if (selected == nullptr)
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

  if (m_topics.maxLogSize() > 1 && selected->log && selected->log->size() > 0) {
    drawLines(*selected->log, 0);
  } else if (!selected->payload.empty()) {
    int startRow = 0;
    if (selected->lastTimestamp != std::chrono::system_clock::time_point{} &&
        maxRows > 0) {
      std::string header =
          "Last update: " + TopicTree::formatTimestamp(selected->lastTimestamp);
      mvwaddnstr(m_rightWin.win, 0, col, header.c_str(), maxCols);
      startRow = 1;
    }
    std::vector<std::string> payloadLines = formatPayload(selected->payload);
    drawLines(payloadLines, startRow);
  }
}
void UI::drawMetrics() {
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
      s.totalCpuPercent, s.uiCpuPercent, mqttCpu, s.rssMB,
      m_topics.topicCount(), s.msgPerSec, s.totalMessages, s.cycleMs,
      refreshRate);
  mvwprintw(m_bottomWin.win, yPos, xPos, "%s", text.c_str());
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
    m_uiDirty = false;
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
    m_topics.draw(m_leftWin, m_searchActive);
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
void UI::displayError(const std::string &msg) const {
  WindowBox popup = createCenteredPopup(3, static_cast<int>(msg.length()) + 4);
  popup.drawFrame();
  popup.blink(TxtError, ColorPairs::WhiteAndRed);
  mvwprintw(popup.win, 1, 2, "%s", msg.c_str());
  wrefresh(popup.win);
  int inputKey;
  while ((inputKey = wgetch(popup.win)) != Keys::Enter &&
         inputKey != Keys::Esc) {
  }
} // popup.destroy() runs automatically here!
void UI::displayHelp() const {
  constexpr std::size_t maxLen =
      std::ranges::max(HelpLines, {}, &std::string_view::size).size();
  WindowBox popup = createCenteredPopup(static_cast<int>(HelpLines.size()) + 2,
                                        static_cast<int>(maxLen) + 4);
  popup.drawFrame("Help");
  for (std::size_t i = 0; i < HelpLines.size(); ++i) {
    mvwprintw(popup.win, static_cast<int>(i) + 1, 2, "%.*s",
              static_cast<int>(HelpLines[i].size()), HelpLines[i].data());
  }
  wrefresh(popup.win);
  int inputKey;
  while ((inputKey = wgetch(popup.win)) != Keys::Enter &&
         inputKey != Keys::Esc) {
  }
}
bool UI::stringInputPopup(std::string_view title, std::string &editStr,
                          bool numeric) {
  WindowBox popup =
      createCenteredPopup(StringPopupWin::Height, StringPopupWin::MaxWidth);
  std::string newString = editStr;
  auto drawPopup = [&]() {
    popup.drawFrame(title);
    curs_set(1); // Show the cursor
    mvwprintw(popup.win, 1, 2, "%s", newString.c_str());
    wnoutrefresh(popup.win);
  };
  drawPopup();
  doupdate();
  int inputKey;
  while ((inputKey = wgetch(popup.win)) != Keys::Enter &&
         inputKey !=
             Keys::Esc) { // Use wgetch(popup) to capture input in the popup
    if (inputKey == Keys::BackspaceNcurses ||
        inputKey == Keys::Backspace) { // Handle backspace
      if (!newString.empty()) {
        newString.pop_back();
      }
    } else if (isprint(inputKey) != 0) { // Only accept printable characters
      if (static_cast<int>(newString.length()) <
          popup.width - StringPopupWin::Margin) { // Limit input length to fit
        // inside the box
        if ((inputKey >= '0' && inputKey <= '9' && numeric) || !numeric) {
          newString += static_cast<char>(inputKey);
        }
      }
    }
    if (editStr.empty()) {
      m_topics.search(newString);
    }
    m_uiDirty = true;
    drawUI();
    drawPopup();
    doupdate();
  }
  curs_set(0); // Hide the cursor
  m_uiDirty = true;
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
  case TopControlKeys::Help:
    displayHelp();
    m_uiDirty = true;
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
  std::size_t limit{};
  auto result = std::from_chars(text.data(), text.data() + text.size(), limit);
  if (result.ec == std::errc{}) {
    m_topics.setMaxLogSize(limit);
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
    m_topCollapsed = true;
    m_needsLayout = true;
    m_uiDirty = true;
    break;
  case cmd::CmdType::StatusDisconnected:
    m_connected = false;
    m_topCollapsed = false;
    m_needsLayout = true;
    m_uiDirty = true;
    break;
  case cmd::CmdType::StatusFailed:
    if (const auto *err = std::get_if<std::string>(&cmd.payload)) {

      displayError(*err);
    } else {
      displayError("Connection failed");
    }
    m_uiDirty = true;
    break;
  case cmd::CmdType::CfgServer:
    m_topControls[TopControlKeys::AddressStr].text =
        std::get<std::string>(cmd.payload);

    m_uiDirty = true;
    break;
  case cmd::CmdType::CfgPort:
    m_topControls[TopControlKeys::PortStr].text =
        std::get<std::string>(cmd.payload);

    m_uiDirty = true;
    break;
  case cmd::CmdType::CfgClientId:
    m_topControls[TopControlKeys::ClientIDStr].text =
        std::get<std::string>(cmd.payload);
    m_uiDirty = true;
    break;
  case cmd::CmdType::CfgUser:
    m_topControls[TopControlKeys::UserStr].text =
        std::get<std::string>(cmd.payload);
    m_uiDirty = true;
    break;
  case cmd::CmdType::CfgPass:
    m_topControls[TopControlKeys::PassStr].text =
        std::get<std::string>(cmd.payload);
    m_uiDirty = true;
    break;
  case cmd::CmdType::CmdConnect:
  case cmd::CmdType::CmdDisconnect:
  case cmd::CmdType::CmdQuit:
    // UI -> MQTT only; the UI never receives these.
    break;
  }
}
void UI::run() {
  disableFlowControl();  // capture Ctrl-S and Ctrl-Q as input
  nodelay(stdscr, TRUE); // getch() returns ERR immediately instead of blocking
  while (m_running) {
    auto cycleStart = std::chrono::steady_clock::now();
    if (m_sharedData.swapBuffers()) {
      m_topics.mergeFromData(m_sharedData.read());
      m_uiDirty = true;
    }
    // Drain every key currently queued (handles terminal autorepeat bursts
    // from holding a key down) instead of processing just one per tick.
    int inputKey;
    while ((inputKey = getch()) != ERR) {
      m_uiDirty = true;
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
        std::string title = "Search";
        std::string emptyStr;
        if (!m_searchActive) {
          m_searchActive = true;
          stringInputPopup(title, emptyStr, false);
        } else {
          m_searchActive = false;
          m_topics.search("");
        }
        break;
      }
      case Keys::F1:
        displayHelp();
        break;
      case Keys::F2:
        m_topCollapsed = !m_topCollapsed;
        m_needsLayout = true;
        break;
      case Keys::F3:
        if (m_leftRightRatio > WinProps::WinLeftWidthMin) {
          m_leftRightRatio--;
          m_needsLayout = true;
        }
        break;
      case Keys::F4:
        if (m_leftRightRatio < WinProps::WinLeftWidthMax) {
          m_leftRightRatio++;
          m_needsLayout = true;
        }
        break;
      default:
        break;
      }
      if (!m_running)
        break; // Ctrl-Q fired; stop draining further queued keys
      switch (m_selectedWindow) {
      case SelectedWindow::TOP:
        topControlKeyHandler(inputKey);
        break;
      case SelectedWindow::LEFT:
        m_topics.handleKey(inputKey, m_leftWin.height);
        break;
      case SelectedWindow::RIGHT:
        rightControlKeyHandler(inputKey);
        break;
      }
    }
    drawUI(); // once per tick, not once per key — also now runs even with no
    // keypress
    cmd::Command cmd;
    while (m_mqttToUiQueue.tryPop(cmd)) {
      handleCmd(cmd);
    }
    auto cycleEnd = std::chrono::steady_clock::now();
    double workMs =
        std::chrono::duration<double, std::milli>(cycleEnd - cycleStart)
            .count();
    m_metrics.updateUiCycle(workMs, m_sharedData.totalMessages());
    std::this_thread::sleep_for(std::chrono::milliseconds(ThreadSleep));
  }
}
