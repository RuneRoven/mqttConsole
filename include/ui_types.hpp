#pragma once
#include <array>
#include <cstdint>
#include <string_view>

namespace ui {
enum Keys : std::uint16_t {
  CtrlF = 6,
  Tab = 9,
  Enter = 10,
  CtrlQ = 17,
  Esc = 27,
  Space = 32,
  Backspace = 127,
  Down = 258,
  Up = 259,
  Left = 260,
  Right = 261,
  BackspaceNcurses = 263,
  F1 = 265,
  F2 = 266,
  F3 = 267,
  F4 = 268,
};
enum ColorPairs : std::uint8_t {
  DefaultColor = 1,
  WarningColor = 2,
  WhiteAndMagenta = 4,
  BlackAndGreen = 5,
  WhiteAndRed = 6,
  BlackAndYellow = 7,
  GreenAndWhite = 8,
};
inline constexpr int MaxLogSize = 10;
inline constexpr std::array HelpLines{
    std::string_view{"F1 - Open help"},
    std::string_view{"F2 - Toggle top bar"},
    std::string_view{"F3 - Move window divider left"},
    std::string_view{"F4 - Move window divider right"},
    std::string_view{"Enter / Esc - Close popups"},
    std::string_view{"Ctrl+F - Open search"},
    std::string_view{"Ctrl+Q - Quit"},
};

struct TextElement {
  int y;
  int x;
  const char *text;
};
inline constexpr TextElement
    // Top window
    TxtConnected{0, 2, "Connected"},
    TxtDisconnected{0, 2, "Disconnected"},

    // Left window
    TxtTopics{0, 2, " Topics "}, TxtSearch{0, 10, "Searching"},

    // Right window
    TxtMessages{0, 2, " Messages "}, TxtPaused{0, 18, "PAUSED"},

    // Popup window
    TxtError{0, 2, "ERROR"};
} // namespace ui
