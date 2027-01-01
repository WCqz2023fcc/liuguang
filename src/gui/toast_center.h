#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVector>

namespace ft::gui {

// Non-modal transient notifications stacked at the bottom-right of the window.
// ToastCenter is deliberately independent from NotificationCenter (the top task
// capsule) and from blocking error dialogs: raising a Toast never interrupts
// the current page, task capsule or operation state. Warnings (for example a
// recipe-file SHA-256 mismatch or a flash-image SHA drift) are shown as orange
// toasts; errors are red and stay until dismissed or evicted by the display cap.
class ToastCenter : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantList toasts READ toasts NOTIFY changed)
  Q_PROPERTY(int count READ count NOTIFY changed)
  Q_PROPERTY(bool visible READ visible NOTIFY changed)

 public:
  // Auto-hide values are milliseconds; 0 keeps a toast until it is dismissed
  // or pushed out by max_visible. The parameters exist so tests can use short
  // timers without waiting for the production delays.
  explicit ToastCenter(QObject* parent = nullptr, int warning_auto_hide_ms = 6000,
                       int error_auto_hide_ms = 0, int info_auto_hide_ms = 5000,
                       int max_visible = 4);

  // Oldest first, newest last. Each map has {id, tone, title, message}.
  [[nodiscard]] QVariantList toasts() const;
  [[nodiscard]] int count() const { return static_cast<int>(entries_.size()); }
  [[nodiscard]] bool visible() const { return !entries_.isEmpty(); }

  // Orange warning with a short auto-hide.
  void warn(const QString& title, const QString& message = {});
  // Red error that stays until manually dismissed (or evicted by the cap).
  void error(const QString& title, const QString& message = {});
  // Blue informational toast with a medium auto-hide.
  void info(const QString& title, const QString& message = {});

  Q_INVOKABLE void dismiss(const QVariant& id);
  Q_INVOKABLE void dismissAll();

 signals:
  void changed();

 private:
  struct Entry {
    int id = 0;
    QString tone;
    QString title;
    QString message;
  };

  void add(const QString& tone, const QString& title, const QString& message,
           int auto_hide_ms);
  void removeById(int id);

  QVector<Entry> entries_;
  int next_id_ = 1;
  int warning_auto_hide_ms_;
  int error_auto_hide_ms_;
  int info_auto_hide_ms_;
  int max_visible_;
};

}  // namespace ft::gui
