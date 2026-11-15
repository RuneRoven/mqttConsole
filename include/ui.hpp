#pragma once
#include <cstdint>
#include <ncurses.h>
#undef timeout
#include "cmd.hpp"
#include "data.hpp"
#include "metrics.hpp"
#include "payload_ring.hpp"
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>
enum Keys : std::uint16_t {
  Enter = 10,
  Left = 260,
  Right = 261,
  Up = 259,
  Down = 258,
  Space = 32,
  Esc = 27,
  Backspace = 127,
  BackspaceNcurses = 263,
  CtrlQ = 17,
  Tab = 9,
  CtrlF = 6,
};
constexpr int MaxLogSize = 10;

class UI {
public:
  UI(cmd::CommandQueue &uiToMqttQueue, cmd::CommandQueue &mqttToUiQueue,
     SharedData &sharedData, const ThreadCpuMeter &mqttCpuMeter);
  ~UI();
  void run();

private:
  enum ColorPairs : std::uint8_t {
    Default = 1,
    Warning = 2,
    SelectedLeftRow = 4,
    Connected = 5,
    Disconnected = 6,
    SelectedTopControl = 7,
  };
  enum WinProps : std::uint8_t {
    WinTopHeightMin = 12,
    WinLeftWidthMin = 20,
    WinBottomHeightMin = 10,
    NTopControls = 15,
    DesiredTopHeight = 5,
  };
  enum StringPopupWin : std::uint8_t {
    Height = 3,
    MaxWidth = 40,
    Margin = 4,
  };
  const ThreadCpuMeter &m_mqttCpuMeter;
  struct TextElement {
    int y; // y is row, x is column
    int x;
    const char *text;
    void draw(WINDOW *win) const { mvwprintw(win, y, x, "%s", text); }
    void blink(WINDOW *win) const {
      wattron(win, A_REVERSE);
      wattron(win, A_BLINK);
      mvwprintw(win, y, x, "%s", text);
      wattroff(win, A_BLINK);
      wattroff(win, A_REVERSE);
    }
  };
  static constexpr TextElement PausedText{0, 18, "PAUSED"};
  static constexpr TextElement SearchText{0, 10, "Searching"};
  static constexpr TextElement ConnectedText{0, 2, "Connected"};
  static constexpr TextElement DisconnectedText{0, 2, "Disconnected"};
  static constexpr TextElement ErrorText{0, 2, "ERROR"};
  enum SelectedWindow : std::uint8_t { TOP, LEFT, RIGHT };
  enum TopControlKeys : std::uint8_t {
    Connect,
    Address,
    AddressStr,
    Port,
    PortStr,
    User,
    UserStr,
    Pass,
    PassStr,
    ClientID,
    ClientIDStr,
    LogLimit,
    LogLimitStr,
    Quit,
    Help,
    NControls, // Always last, for counting
  };
  typedef struct {
    std::string text;
    bool selectable;
    int y, x;
    TopControlKeys key;
  } TopControl;
  TopControl m_topControls[WinProps::NTopControls] = {
      {"Connect", true, 0, 0, TopControlKeys::Connect},
      {"Address:", true, 0, 0, TopControlKeys::Address},
      {"localhost", false, 0, 0, TopControlKeys::AddressStr},
      {"Port:", true, 0, 0, TopControlKeys::Port},
      {"1883", false, 0, 0, TopControlKeys::PortStr},
      {"User:", true, 0, 0, TopControlKeys::User},
      {"user", false, 0, 0, TopControlKeys::UserStr},
      {"Pass:", true, 0, 0, TopControlKeys::Pass},
      {"pass", false, 0, 0, TopControlKeys::PassStr},
      {"ClientID:", true, 0, 0, TopControlKeys::ClientID},
      {"mqtterm", false, 0, 0, TopControlKeys::ClientIDStr},
      {"LogLimit", true, 0, 0, TopControlKeys::LogLimit},
      {"10", false, 0, 0, TopControlKeys::LogLimitStr},
      {"Quit", true, 0, 0, TopControlKeys::Quit},
      {"Help", true, 0, 0, TopControlKeys::Help},
  };
  int m_currentTopControl =
      TopControlKeys::Connect; // Index of the currently selected control
  struct WindowBox {
    WINDOW *win = nullptr;
    int height = 0;
    int width = 0;

    void resizeAndMove(int newH, int newW, int startY, int startX) {
      if (win == nullptr)
        return;
      wresize(win, std::max(1, newH), std::max(1, newW));
      mvwin(win, startY, startX);
      getmaxyx(win, height, width);
    }

    void destroy() {
      if (win != nullptr) {
        delwin(win);
        win = nullptr;
      }
      height = 0;
      width = 0;
    }
  };
  bool m_connected{false};
  bool m_pause{false};
  ProcessMetrics m_metrics;
  bool m_needsLayout{true};
  int m_selectedRow{0};
  int m_numberOfVisibleRows{0};
  int m_scrollOffset{0};
  int m_screenHeight{0};
  int m_screenWidth{0};

  // Managed windows (each holds .win, .height, and .width)
  WindowBox m_topWin;
  WindowBox m_bottomWin;
  WindowBox m_leftWinParent;
  WindowBox m_leftWin;
  WindowBox m_rightWinParent;
  WindowBox m_rightWin;
  // Window lifecycle helpers
  void initColors();
  void initWindows();
  void destroyWindows();
  void updateLayout();
  WindowBox createWindow(int height, int width, int startY, int startX);
  WindowBox createPaddedChild(const WindowBox &parent, int parentY, int parentX,
                              int offset);
  int m_childScreenOffset{1};
  cmd::CommandQueue &m_uiToMqttQueue;
  cmd::CommandQueue &m_mqttToUiQueue;
  SharedData &m_sharedData;
  struct TopicNode {
    std::string name;
    std::string fullPath;
    std::string payload;
    std::chrono::system_clock::time_point lastTimestamp;
    int searchStart{-1};
    int searchEnd{-1};
    bool expanded = false;
    bool selected = false;
    std::vector<std::string> payloadLines;
    bool payloadParsed = false;
    int rowNr = 0;
    std::map<std::string, std::unique_ptr<TopicNode>> children;
    TopicNode *parent = nullptr;
    std::unique_ptr<PayloadRing> log;
  };
  std::unordered_map<std::string, TopicNode *> m_topicIndex;
  TopicNode *m_selectedNode = nullptr;
  bool m_running{true};
  bool m_searchActive{false};
  bool m_uiDirty{false};
  void drawMetricsOnly();
  void drawUI();
  void drawTitles();
  void drawTopics();
  void drawPayload();
  void drawTopControls();
  void drawMetrics();
  void updateTreeLayout(TopicNode *node, int &row);
  void collapseTopics();
  void topControlKeyHandler(int inputKey);
  void moveTopControlSelection(int direction);
  void activateTopControl();
  void editSelectedField();
  void editLogLimit();
  void leftControlKeyHandler(int inputKey);
  void rightControlKeyHandler(int inputKey);
  void displayError(const std::string &msg) const;
  bool stringInputPopup(std::string &title, std::string &editStr, bool numeric);
  void handleCmd(const cmd::Command &cmd);
  static std::string timestamp(std::chrono::system_clock::time_point timestamp);
  static std::vector<std::string> formatPayload(const std::string &raw);

  SelectedWindow m_selectedWindow{TOP};
  void collapseAllChildren(TopicNode *node);
  void drawTopicNode(TopicNode *node, int &row, int depth);
  static std::vector<std::string> splitTopic(const std::string &topic);
  bool searchTree(TopicNode *node, const std::string &term,
                  std::vector<const TopicNode *> &results);
  void search(const std::string &searchStr);
  static void
  addPayload(TopicNode *node, const std::string &value,
             const std::chrono::system_clock::time_point &timestamp);
  void
  mergeTreeFromData(const std::unordered_map<std::string, PayloadEntry> &data);
  std::unique_ptr<TopicNode> m_topicTree;
};
