#include "gui/window_chrome.h"

#include <Qt>

namespace ft::gui {

WindowChrome::WindowChrome(QObject* parent) : QObject(parent) {}

void WindowChrome::setWindow(QQuickWindow* window) {
  if (window_ == window) {
    return;
  }
  window_ = window;
  emit windowChanged();
}

bool WindowChrome::startSystemMove() const {
  return window_ != nullptr && window_->startSystemMove();
}

bool WindowChrome::startSystemResize(int edges) const {
  return window_ != nullptr &&
         window_->startSystemResize(static_cast<Qt::Edges>(edges));
}

}  // namespace ft::gui
