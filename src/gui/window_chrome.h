#pragma once

#include <QObject>
#include <QQuickWindow>

namespace ft::gui {

// Small QML-facing wrapper for native window move/resize operations. Keeping
// these calls in C++ avoids depending on QML Window helper methods that only
// exist in newer Qt 6 releases.
class WindowChrome : public QObject {
  Q_OBJECT
  Q_PROPERTY(QQuickWindow* window READ window WRITE setWindow NOTIFY windowChanged)

 public:
  explicit WindowChrome(QObject* parent = nullptr);

  [[nodiscard]] QQuickWindow* window() const { return window_; }
  void setWindow(QQuickWindow* window);

  Q_INVOKABLE bool startSystemMove() const;
  Q_INVOKABLE bool startSystemResize(int edges) const;

 signals:
  void windowChanged();

 private:
  QQuickWindow* window_ = nullptr;
};

}  // namespace ft::gui
