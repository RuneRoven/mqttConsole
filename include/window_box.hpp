#pragma once
#include <ncurses.h>
#undef timeout
#include "ui_types.hpp"
#include <algorithm>
#include <string_view>
#include <utility>

namespace ui {

struct WindowBox {
  WINDOW *win = nullptr;
  int height = 0;
  int width = 0;

  WindowBox() = default;
  ~WindowBox() { destroy(); }

  // Prevent accidental double-free on copy, allow move
  WindowBox(const WindowBox &) = delete;
  WindowBox &operator=(const WindowBox &) = delete;

  WindowBox(WindowBox &&other) noexcept
      : win(std::exchange(other.win, nullptr)),
        height(std::exchange(other.height, 0)),
        width(std::exchange(other.width, 0)) {}

  WindowBox &operator=(WindowBox &&other) noexcept {
    if (this != &other) {
      destroy();
      win = std::exchange(other.win, nullptr);
      height = std::exchange(other.height, 0);
      width = std::exchange(other.width, 0);
    }
    return *this;
  }

  // Factory: creates a standard window
  static WindowBox create(int height, int width, int startY, int startX) {
    WindowBox box;
    box.win = newwin(std::max(1, height), std::max(1, width), startY, startX);
    if (box.win != nullptr) {
      getmaxyx(box.win, box.height, box.width);
    }
    return box;
  }

  // Factory: creates a centered popup window with keypad enabled
  static WindowBox createCenteredPopup(int desiredHeight, int desiredWidth,
                                       int screenHeight, int screenWidth) {
    int h = std::clamp(desiredHeight, 3, std::max(3, screenHeight - 2));
    int w = std::clamp(desiredWidth, 6, std::max(6, screenWidth - 4));
    int y = std::max(1, (screenHeight - h) / 2);
    int x = std::max(1, (screenWidth - w) / 2);

    WindowBox popup = create(h, w, y, x);
    if (popup.win != nullptr) {
      keypad(popup.win, TRUE);
    }
    return popup;
  }

  // Creates an inset child window inside this parent box
  WindowBox createPaddedChild(int parentY, int parentX, int offset) const {
    int innerH = height - (offset * 2);
    int innerW = width - (offset * 2);
    return create(innerH, innerW, parentY + offset, parentX + offset);
  }

  void drawFrame(std::string_view title = {}) const {
    if (win == nullptr)
      return;
    werase(win);
    box(win, 0, 0);
    if (!title.empty()) {
      mvwprintw(win, 0, 2, " %.*s ", static_cast<int>(title.size()),
                title.data());
    }
  }

  void draw(const TextElement &el, int colorPair = 0) const {
    drawText(el, colorPair, 0);
  }

  void marked(const TextElement &el, int colorPair = 0) const {
    drawText(el, colorPair, A_REVERSE);
  }

  void blink(const TextElement &el, int colorPair = 0) const {
    drawText(el, colorPair, A_REVERSE | A_BLINK);
  }

  void drawText(const TextElement &el, int colorPair = 0,
                attr_t attrs = 0) const {
    if (win == nullptr)
      return;

    attr_t combined = attrs;
    if (colorPair > 0)
      combined |= COLOR_PAIR(colorPair);

    if (combined != 0)
      wattron(win, combined);

    mvwprintw(win, el.y, el.x, "%s", el.text);

    if (combined != 0)
      wattroff(win, combined);
  }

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

} // namespace ui
