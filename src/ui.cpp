#include "ui.hpp"
#include <chrono>
#include <cmd.hpp>
#include <json.hpp>
#include <ncurses.h>
#include <sstream>
#include <string>
#include <termios.h>
#include <thread>
#include <unistd.h>
inline size_t g_maxLogSize = MaxLogSize;
void disableFlowControl() {
  termios tio{};
  if (tcgetattr(STDIN_FILENO, &tio) != 0) {
    return; // stdin isn't a terminal, nothing to configure
  }
  tio.c_iflag &= ~static_cast<tcflag_t>(IXON);
  tcsetattr(STDIN_FILENO, TCSANOW, &tio);
}
PayloadRing::PayloadRing(size_t cap)
    : m_capacity(cap), m_buffer(cap), m_head(0), m_size(0) {}
void PayloadRing::push(const std::string &value) {
  if (m_capacity == 0)
    return;

  // compute index of previous stored item
  size_t prev = (m_head + m_capacity - 1) % m_capacity;

  // suppress duplicates
  if (m_size > 0 && m_buffer[prev] == value)
    return;

  // write new value
  m_buffer[m_head] = value;

  // advance head
  m_head = (m_head + 1) % m_capacity;

  // increase size up to capacity
  if (m_size < m_capacity)
    m_size++;
}

const std::string &PayloadRing::operator[](size_t index) const {
  size_t physicalIndex = (m_head + m_capacity - 1 - index) % m_capacity;
  return m_buffer[physicalIndex];
}

size_t PayloadRing::size() const { return m_size; }
size_t PayloadRing::capacity() const { return m_capacity; }
void PayloadRing::resize(size_t newCap) {
  if (newCap == m_capacity)
    return;

  std::vector<std::string> newBuf(newCap);

  size_t copyCount = std::min(m_size, newCap);
  for (size_t i = 0; i < copyCount; i++)
    newBuf[i] = (*this)[m_size - copyCount + i];

  m_buffer = std::move(newBuf);
  m_capacity = newCap;
  m_size = copyCount;
  m_head = copyCount % newCap;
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
       SharedData &sharedData)
    : m_uiToMqttQueue(uiToMqttQueue), m_mqttToUiQueue(mqttToUiQueue),
      m_sharedData(sharedData) {
  // initialize ncurses
  initscr();
  cbreak();
  noecho();
  keypad(stdscr, TRUE);
  nodelay(stdscr, TRUE);
  curs_set(0);
  // create windows

  // int maxy = m_screenWidth, maxx = m_screenHeight;
  getmaxyx(stdscr, m_screenHeight, m_screenWidth);
  int topHeight = std::max<int>(3, m_screenWidth / WinProps::WinTopHeightMin);
  int leftw = std::max<int>(WinProps::WinLeftWidthMin, m_screenHeight / 4);
  if (has_colors()) {
    start_color();
    use_default_colors();
    init_pair(ColorPairs::SelectedLeftRow, COLOR_WHITE,
              COLOR_MAGENTA); // selected left row
    init_pair(ColorPairs::Connected, COLOR_BLACK, COLOR_GREEN); // connected
    init_pair(ColorPairs::Disconnected, COLOR_WHITE,
              COLOR_RED); // disconnected/error
    init_pair(ColorPairs::SelectedTopControl, COLOR_BLACK,
              COLOR_YELLOW); // selected top control
  }
  m_topWin = newwin(topHeight, m_screenHeight, 0, 0);
  m_leftWinParent = newwin(m_screenWidth - topHeight, leftw, topHeight, 0);
  m_rightWinParent = newwin(m_screenWidth - topHeight, m_screenHeight - leftw,
                            topHeight, leftw);
  getmaxyx(m_rightWinParent, m_rightWindowParentHeight,
           m_rightWindowParentWidth);
  m_rightWin =
      newwin(m_rightWindowParentHeight - (m_childScreenOffset * 2),
             m_rightWindowParentWidth - (m_childScreenOffset * 2),
             topHeight + m_childScreenOffset, leftw + m_childScreenOffset);
  getmaxyx(m_rightWin, m_rightWindowHeight, m_rightWindowWidth);
  getmaxyx(m_leftWinParent, m_leftWindowParentHeight, m_leftWindowParentWidth);
  m_leftWin = newwin(m_leftWindowParentHeight - (m_childScreenOffset * 2),
                     m_leftWindowParentWidth - (m_childScreenOffset * 2),
                     topHeight + m_childScreenOffset, m_childScreenOffset);
  getmaxyx(m_topWin, m_topWindowHeight, m_topWindowWidth);
  getmaxyx(m_leftWin, m_leftWindowHeight, m_leftWindowWidth);
}
UI::~UI() {
  if (m_topWin != nullptr) {
    delwin(m_topWin);
    m_topWin = nullptr;
  }
  if (m_leftWin != nullptr) {
    delwin(m_leftWin);
    m_leftWin = nullptr;
  }
  if (m_rightWin != nullptr) {
    delwin(m_rightWin);
    m_rightWin = nullptr;
  }
  endwin();
}
void UI::drawTitles() {
  if (m_connected)
    mvwprintw(m_topWin, 0, 2, " Connected");
  else
    mvwprintw(m_topWin, 0, 2, " Disconnected");

  mvwprintw(m_leftWinParent, 0, 2, " Topics ");
  mvwprintw(m_rightWinParent, 0, 2, " Messages ");
  if (m_pause) {
    PausedText.blink(m_rightWinParent);
  }
  if (m_searchActive) {
    PausedText.blink(m_leftWinParent);
  }
  switch (m_selectedWindow) {
  case SelectedWindow::TOP:
    wattron(m_topWin, A_REVERSE);
    if (m_connected)
      ConnectedText.draw(m_topWin);
    else
      DisconnectedText.draw(m_topWin);
    wattroff(m_topWin, A_REVERSE);
    break;
  case SelectedWindow::LEFT:
    wattron(m_leftWinParent, A_REVERSE);
    mvwprintw(m_leftWinParent, 0, 2, " Topics ");
    wattroff(m_leftWinParent, A_REVERSE);
    break;
  case SelectedWindow::RIGHT:
    wattron(m_rightWinParent, A_REVERSE);
    mvwprintw(m_rightWinParent, 0, 2, " Messages ");
    wattroff(m_rightWinParent, A_REVERSE);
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
      wattron(m_topWin, A_REVERSE);
      mvwprintw(m_topWin, yPos, xPos, "%s", m_topControls[i].text.c_str());
      wattroff(m_topWin, A_REVERSE);
    } else {
      mvwprintw(m_topWin, yPos, xPos, "%s", m_topControls[i].text.c_str());
    }
  }
}
void UI::drawTopicNode(TopicNode *node, int &row, int depth = 0) {
  if (node == nullptr)
    return;
  // if (row >= maxRows) return; // avoid drawing off-screen
  if (row >= m_scrollOffset && row < m_scrollOffset + m_leftWindowHeight) {
    // Calculate where to actually draw it on screen
    int displayRow = row - m_scrollOffset;

    std::string indent(depth * 2LU, ' '); // 2 spaces per depth
    std::string symbol = " ";
    if (!node->children.empty()) {
      symbol = node->expanded ? "-" : "+";
    }
    node->rowNr = row;

    if (row == m_selectedRow) {
      node->selected = true;
      m_selectedNode = node;
    } else {
      node->selected = false;
    }

    if (node->selected)
      wattron(m_leftWin, A_REVERSE);
    mvwprintw(m_leftWin, displayRow, 2, "%s%s %s", indent.c_str(),
              symbol.c_str(), node->name.c_str());
    if (node->selected)
      wattroff(m_leftWin, A_REVERSE);
    if (m_searchActive) {
      if (node->searchStart != -1) {
        wattron(m_leftWin, A_REVERSE);
        mvwprintw(
            m_leftWin, displayRow, 4 + node->searchStart + int(indent.length()),
            "%s",
            node->name.substr(node->searchStart, node->searchEnd).c_str());
        wattroff(m_leftWin, A_REVERSE);
      }
    }
  }
  row++;
  m_numberOfVisibleRows = row;
  if (node->expanded) {
    for (const auto &[_, child] : node->children) {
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
  const int maxRows = m_rightWindowHeight - 1;
  const int maxCols = m_rightWindowWidth - col - 1;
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
        size_t chunkLen = std::min((size_t)maxCols, line.size() - pos);
        mvwaddnstr(m_rightWin, displayRow, col, line.c_str() + pos,
                   (int)chunkLen);
        displayRow++;
        pos += chunkLen;
      }
    }
  };

  if (!m_selectedNode->payload.empty()) {
    int startRow = 0;
    if (m_selectedNode->lastTimestamp !=
            std::chrono::system_clock::time_point{} &&
        maxRows > 0) {
      std::string header =
          "Last update: " + timestamp(m_selectedNode->lastTimestamp);
      mvwaddnstr(m_rightWin, 0, col, header.c_str(), maxCols);
      startRow = 1;
    }
    drawLines(m_selectedNode->payloadLines, startRow);
  } else if (m_selectedNode->log) {
    drawLines(*m_selectedNode->log, 0);
  }
}
void UI::drawTopics() {
  int row = 0;
  drawTopicNode(m_topicTree.get(), row, 0);
}
void UI::drawUI() {
  getmaxyx(stdscr, m_screenHeight, m_screenWidth);
  int leftw = std::max<int>(WinProps::WinLeftWidthMin, m_screenWidth / 4);

  // resize top/left/right windows to match current terminal size
  if (m_topWin != nullptr) {
    wresize(m_topWin, WinProps::DesiredTopHeight, m_screenWidth);
    mvwin(m_topWin, 0, 0);
  }
  int leftHeight = std::max(3, m_screenHeight - WinProps::DesiredTopHeight);
  if (m_leftWinParent != nullptr) {
    wresize(m_leftWinParent, leftHeight, leftw);
    mvwin(m_leftWinParent, WinProps::DesiredTopHeight, 0);
  }
  if (m_leftWin != nullptr) {
    wresize(m_leftWin, leftHeight - (m_childScreenOffset * 2),
            leftw - (m_childScreenOffset * 2));
    mvwin(m_leftWin, WinProps::DesiredTopHeight + m_childScreenOffset,
          m_childScreenOffset);
  }
  if (m_rightWinParent != nullptr) {
    wresize(m_rightWinParent, leftHeight, m_screenWidth - leftw);
    mvwin(m_rightWinParent, WinProps::DesiredTopHeight, leftw);
  }
  if (m_rightWin != nullptr) {
    wresize(m_rightWin, m_rightWindowParentHeight - (m_childScreenOffset * 2),
            m_rightWindowParentWidth - (m_childScreenOffset * 2));
    mvwin(m_rightWin, WinProps::DesiredTopHeight + m_childScreenOffset,
          leftw + m_childScreenOffset);
  }

  // windows
  werase(m_topWin);
  werase(m_leftWinParent);
  werase(m_leftWin);
  werase(m_rightWinParent);
  werase(m_rightWin);
  box(m_topWin, 0, 0);
  box(m_leftWinParent, 0, 0);
  box(m_rightWinParent, 0, 0);

  // title
  drawTitles();
  drawTopControls();
  drawTopics();
  if (!m_pause) {
    drawPayload();
  }
  wrefresh(m_topWin);
  wrefresh(m_leftWinParent);
  wrefresh(m_leftWin);
  wrefresh(m_rightWinParent);
  wrefresh(m_rightWin);

  getmaxyx(m_leftWinParent, m_leftWindowParentHeight, m_leftWindowParentWidth);
  getmaxyx(m_leftWin, m_leftWindowHeight, m_leftWindowWidth);
  getmaxyx(m_topWin, m_topWindowHeight, m_topWindowWidth);
  getmaxyx(m_rightWinParent, m_rightWindowParentHeight,
           m_rightWindowParentWidth);
  getmaxyx(m_rightWin, m_rightWindowHeight, m_rightWindowWidth);
}
void UI::displayError(const std::string &msg) const {
  // Create a 2-row popup window
  int popupHeight = 3; // Fixed height
  int popupWidth = std::min(static_cast<int>(m_screenWidth - 4),
                            static_cast<int>(msg.length() + 4));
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
  // Create a 2-row popup window
  int pH = 3;                                      // Fixed height
  int pW = std::min(m_screenWidth - 4, 40);        // Adjust width as needed
  int pX = std::max(1, (m_screenWidth - pW) / 2);  // Center horizontally
  int pY = std::max(1, (m_screenHeight - pH) / 2); // Center vertically

  std::string newString = editStr;
  WINDOW *popup = newwin(pH, pW, pY, pX);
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
  int ch;
  drawPopup();
  doupdate();

  while ((ch = wgetch(popup)) != 10 &&
         ch != 27) { // Use wgetch(popup) to capture input in the popup
    if (ch == KEY_BACKSPACE || ch == 127) { // Handle backspace
      if (!newString.empty()) {
        newString.pop_back();
      }
    } else if (isprint(ch)) { // Only accept printable characters
      if (newString.length() <
          pW - 4) { // Limit input length to fit inside the box
        if ((ch >= '0' && ch <= '9' && numeric) || !numeric) {
          newString += static_cast<char>(ch);
        }
      }
    }

    // Clear the line inside the popup and reprint the text
    // wmove(popup, 1, 2);
    // wclrtoeol(popup); // Clear to end of line
    // mvwprintw(popup, 1, 2, "%s", newString.c_str());
    // wrefresh(popup);
    if (editStr == "") {
      search(newString);
    }
    drawUI();
    drawPopup();
    doupdate();
  }
  noecho();    // Disable echoing
  curs_set(0); // Hide the cursor
  delwin(popup);
  if (ch == 10) {
    if (editStr != newString) {
      editStr = newString;
      return true;
    } else {
      return false;
    }
  } else {
    return false;
  }
}
void UI::topControlKeyHandler(int ch) {
  cmd::Command cmd;
  switch (ch) {
  case KEY_LEFT:
  case KEY_UP:
    if (m_currentTopControl > 0 &&
        m_topControls[m_currentTopControl - 1].selectable) {
      m_currentTopControl--;
    } else if (m_currentTopControl > 0 &&
               m_topControls[m_currentTopControl - 2].selectable) {
      m_currentTopControl -= 2;
    }
    break;
  case KEY_RIGHT:
  case KEY_DOWN:
    if (m_currentTopControl + 1 < NControls &&
        m_topControls[m_currentTopControl + 1].selectable) {
      m_currentTopControl++;
    } else if (m_currentTopControl + 2 < NControls &&
               m_topControls[m_currentTopControl + 2].selectable) {
      m_currentTopControl += 2;
    }
    break;
  case 10: // Enter key
    switch (m_currentTopControl) {
    case TopControlKeys::Connect:
      if (m_connected) {
        m_uiToMqttQueue.send(cmd::CmdType::CmdDisconnect);
      } else {
        m_uiToMqttQueue.send(cmd::CmdType::CmdConnect);
      }
      break;
    case TopControlKeys::Address:
      if (!m_connected) {
        if (stringInputPopup(m_topControls[TopControlKeys::Address].text,
                             m_topControls[TopControlKeys::AddressStr].text,
                             false)) {
          m_uiToMqttQueue.send(cmd::CmdType::CfgServer,
                               m_topControls[TopControlKeys::AddressStr].text);
        }
      }
      break;
    case TopControlKeys::Port:
      if (!m_connected) {
        if (stringInputPopup(m_topControls[TopControlKeys::Port].text,
                             m_topControls[TopControlKeys::PortStr].text,
                             true)) {
          m_uiToMqttQueue.send(cmd::CmdType::CfgPort,
                               m_topControls[TopControlKeys::PortStr].text);
        }
      }
      break;
    case TopControlKeys::User:
      if (!m_connected) {
        if (stringInputPopup(m_topControls[TopControlKeys::User].text,
                             m_topControls[TopControlKeys::UserStr].text,
                             false)) {
          m_uiToMqttQueue.send(cmd::CmdType::CfgUser,
                               m_topControls[TopControlKeys::UserStr].text);
        }
      }
      break;
    case TopControlKeys::Pass:
      if (!m_connected) {
        if (stringInputPopup(m_topControls[TopControlKeys::Pass].text,
                             m_topControls[TopControlKeys::PassStr].text,
                             false)) {
          m_uiToMqttQueue.send(cmd::CmdType::CfgPass,
                               m_topControls[TopControlKeys::PassStr].text);
        }
      }
      break;
    case TopControlKeys::ClientID:
      if (!m_connected) {
        if (stringInputPopup(m_topControls[TopControlKeys::ClientID].text,
                             m_topControls[TopControlKeys::ClientIDStr].text,
                             false)) {
          m_uiToMqttQueue.send(cmd::CmdType::CfgClientId,
                               m_topControls[TopControlKeys::ClientIDStr].text);
        }
      }
      break;
    case TopControlKeys::LogLimit:
      stringInputPopup(m_topControls[TopControlKeys::LogLimit].text,
                       m_topControls[TopControlKeys::LogLimitStr].text, true);
      g_maxLogSize = std::stoi(m_topControls[TopControlKeys::LogLimitStr].text);
      break;
    case TopControlKeys::Quit:
      m_running = false;
      m_uiToMqttQueue.send(cmd::CmdType::CmdQuit);
      break;
      //    case TopControlKeys::HELP:
      // break;
    default:
      break;
    }
    break;
  default:
    break;
  }
}
void UI::leftControlKeyHandler(int ch) {
  if (!m_topicTree)
    return;
  switch (ch) {
  case Keys::Down:
    if (m_selectedRow + 1 >= m_numberOfVisibleRows)
      break;
    m_selectedRow++;
    if (m_selectedRow >= m_scrollOffset + m_leftWindowHeight)
      m_scrollOffset = m_selectedRow - m_leftWindowHeight + 1;
    break;

  case Keys::Up:
    if (m_selectedRow > 0)
      m_selectedRow--;
    if (m_selectedRow < m_scrollOffset)
      m_scrollOffset = m_selectedRow;
    break;

  case Keys::Left:
    if (m_selectedNode->name == "#")
      break;
    if (m_selectedNode->expanded) {
      m_selectedNode->expanded = false;
    } else {
      m_selectedNode->parent->expanded = false;
      m_selectedRow = m_selectedNode->parent->rowNr;
    }
    collapseAllChildren(m_selectedNode);
    break;

  case Keys::Right:
  case Keys::Enter: // Enter
    if (!m_selectedNode->children.empty())
      m_selectedNode->expanded = true;
    break;
  default:
    break;
  }
}
void UI::rightControlKeyHandler(int ch) {
  if (ch == Keys::Space)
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
  for (char c : topic) {
    if (c == '/') {
      if (!part.empty()) {
        parts.push_back(part);
        part.clear();
      }
    } else {
      part += c;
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
  if (!node)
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

  node->payloadLines = formatPayload(value);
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
  if (!m_topicTree) {
    m_topicTree = std::make_unique<TopicNode>();
    m_topicTree->name = "#";
    m_topicTree->fullPath = "/";
    m_topicTree->expanded = true;
  }

  for (const auto &[topic, entry] : data) {
    auto parts = splitTopic(topic);
    TopicNode *current = m_topicTree.get();
    std::string path;

    for (const auto &part : parts) {
      path += "/" + part;
      auto it = current->children.find(part);
      if (it == current->children.end()) {
        auto node = std::make_unique<TopicNode>();
        node->name = part;
        node->fullPath = path;
        node->expanded = false;
        node->parent = current;
        current->children.emplace(part, std::move(node));
      }
      current = current->children[part].get();
    }
    UI::addPayload(current, entry.payload, entry.timestamp);
  }
}

void UI::run() {
  // system("stty -ixon");  // Disable software flow control to capture Ctrl-S
  // and
  //  Ctrl-Q
  disableFlowControl();  // capture Ctrl-S and Ctrl-Q as input
  nodelay(stdscr, TRUE); // getch() returns ERR immediately instead of blocking

  while (m_running) {
    m_sharedData.swapBuffers();
    mergeTreeFromData(m_sharedData.read());

    // Drain every key currently queued (handles terminal autorepeat bursts
    // from holding a key down) instead of processing just one per tick.
    int ch;
    while ((ch = getch()) != ERR) {
      switch (ch) {
      case 17: // Ctrl-Q
      {
        m_running = false;
        m_uiToMqttQueue.send(cmd::CmdType::CmdQuit);
        break;
      }
      case 9: // TAB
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
      case 6: // Ctrl-F
      {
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
        topControlKeyHandler(ch);
        break;
      case SelectedWindow::LEFT:
        leftControlKeyHandler(ch);
        break;
      case SelectedWindow::RIGHT:
        rightControlKeyHandler(ch);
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

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
}
