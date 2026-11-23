#pragma once
#include "cmd.hpp"
#include "data.hpp"
#include "metrics.hpp"
#include "topic_tree.hpp"
#include <array>
#include <cstdint>
#include <ncurses.h>
#include <string>
#include <string_view>
#include <vector>

class UI {
public:
  UI(cmd::CommandQueue &uiToMqttQueue, cmd::CommandQueue &mqttToUiQueue,
     SharedData &sharedData, const ThreadCpuMeter &mqttCpuMeter);
  ~UI();
  void run();

private:
  enum ColorPairs : std::uint8_t {
    DefaultColor = 1,
    WarningColor = 2,
    WhiteAndMagenta = 4,
    BlackAndGreen = 5,
    WhiteAndRed = 6,
    BlackAndYellow = 7,
    GreenAndWhite = 8,
  };

  enum WinProps : std::uint8_t {
    WinTopHeightMin = 12,
    WinLeftWidthMin = 20,
    WinLeftWidthMax = 80,
    WinBottomHeightMin = 10,
    NTopControls = 15,
    DesiredTopHeight = 5,
    DesiredBottomHeight = 3,
    InitRatio = 30,
  };

  enum StringPopupWin : std::uint8_t {
    Height = 3,
    MaxWidth = 40,
    Margin = 4,
  };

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

  struct TopControl {
    std::string text;
    bool selectable;
    int y, x;
    TopControlKeys key;
  };

  std::array<TopControl, WinProps::NTopControls> m_topControls = {
      {
          {
              .text = "Connect",
              .selectable = true,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::Connect,
          },
          {
              .text = "Address:",
              .selectable = true,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::Address,
          },
          {
              .text = "localhost",
              .selectable = false,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::AddressStr,
          },
          {
              .text = "Port:",
              .selectable = true,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::Port,
          },
          {
              .text = "1883",
              .selectable = false,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::PortStr,
          },
          {
              .text = "User:",
              .selectable = true,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::User,
          },
          {
              .text = "user",
              .selectable = false,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::UserStr,
          },
          {
              .text = "Pass:",
              .selectable = true,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::Pass,
          },
          {
              .text = "pass",
              .selectable = false,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::PassStr,
          },
          {
              .text = "ClientID:",
              .selectable = true,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::ClientID,
          },
          {
              .text = "mqtterm",
              .selectable = false,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::ClientIDStr,
          },
          {
              .text = "LogLimit",
              .selectable = true,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::LogLimit,
          },
          {
              .text = "10",
              .selectable = false,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::LogLimitStr,
          },
          {
              .text = "Quit",
              .selectable = true,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::Quit,
          },
          {
              .text = "Help",
              .selectable = true,
              .y = 0,
              .x = 0,
              .key = TopControlKeys::Help,
          },
      },
  };

  int m_currentTopControl = TopControlKeys::Connect;

  // Dependencies
  cmd::CommandQueue &m_uiToMqttQueue;
  cmd::CommandQueue &m_mqttToUiQueue;
  SharedData &m_sharedData;
  const ThreadCpuMeter &m_mqttCpuMeter;

  // State
  TopicTree m_topics;
  ProcessMetrics m_metrics;
  SelectedWindow m_selectedWindow{TOP};
  bool m_running{true};
  bool m_connected{false};
  bool m_pause{false};
  bool m_searchActive{false};
  bool m_needsLayout{true};
  bool m_uiDirty{false};
  bool m_topCollapsed{false};
  int m_screenHeight{0};
  int m_screenWidth{0};
  int m_leftRightRatio{WinProps::InitRatio};
  int m_childScreenOffset{1};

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
  WindowBox createWindow(int height, int width, int startY, int startX) const;
  WindowBox createPaddedChild(const WindowBox &parent, int parentY, int parentX,
                              int offset) const;
  WindowBox createCenteredPopup(int desiredHeight, int desiredWidth) const;

  // Popups
  void displayHelp() const;
  void displayError(const std::string &msg) const;
  bool stringInputPopup(std::string_view title, std::string &editStr,
                        bool numeric);

  // Rendering
  void drawUI();
  void drawTitles();
  void drawTopControls();
  void drawPayload();
  void drawMetrics();
  void drawMetricsOnly();

  // Input & command handlers
  void topControlKeyHandler(int inputKey);
  void moveTopControlSelection(int direction);
  void activateTopControl();
  void editSelectedField();
  void editLogLimit();
  void rightControlKeyHandler(int inputKey);
  void handleCmd(const cmd::Command &cmd);

  static std::vector<std::string> formatPayload(const std::string &raw);
};
