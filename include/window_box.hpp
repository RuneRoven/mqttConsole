#include "ncurses.h"
#include "ui_types.hpp"
#include <utility>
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
