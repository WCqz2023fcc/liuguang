#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

namespace ft::gui {

// Single top-of-window notification slot shared by every feature. The state
// machine is intentionally small: one task capsule at a time, identified by a
// caller-supplied id so repeated progress/result events update the same
// capsule instead of stacking duplicates.
class NotificationCenter : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString id READ id NOTIFY changed)
  Q_PROPERTY(QString state READ state NOTIFY changed)
  Q_PROPERTY(QString title READ title NOTIFY changed)
  Q_PROPERTY(QString detail READ detail NOTIFY changed)
  Q_PROPERTY(double progress READ progress NOTIFY changed)
  Q_PROPERTY(bool expanded READ expanded NOTIFY changed)
  Q_PROPERTY(bool visible READ visible NOTIFY changed)
  Q_PROPERTY(bool cancellable READ cancellable NOTIFY changed)

 public:
  enum class State { Hidden, Running, Success, Error, Info };

  explicit NotificationCenter(QObject* parent = nullptr, int success_auto_hide_ms = 3000,
                              int info_auto_hide_ms = 5000);

  [[nodiscard]] QString id() const { return id_; }
  [[nodiscard]] QString state() const;
  [[nodiscard]] QString title() const { return title_; }
  [[nodiscard]] QString detail() const { return detail_; }
  [[nodiscard]] double progress() const { return progress_; }
  [[nodiscard]] bool expanded() const { return expanded_; }
  [[nodiscard]] bool visible() const { return state_ != State::Hidden; }
  [[nodiscard]] bool cancellable() const { return cancellable_; }

  // Starts or refreshes the running capsule. A new id replaces the current
  // capsule; the same id updates it in place.
  void start(const QString& id, const QString& title, const QString& detail = {},
             double progress = -1.0);
  // Progress updates never resurrect a dismissed capsule and ignore stale ids.
  void update(const QString& id, const QString& title, const QString& detail,
              double progress);
  // Result events. An empty id targets the current task; a non-empty id must
  // match the current task so a late result cannot overwrite a newer capsule.
  void succeed(const QString& id, const QString& title, const QString& detail = {});
  void fail(const QString& id, const QString& title, const QString& detail = {});
  void inform(const QString& id, const QString& title, const QString& detail = {});
  // Completes the current task or shows a standalone status when idle.
  void complete(const QString& title, const QString& detail, const QString& tone);
  // Hides a running task when its progress was only a preflight step.
  void hideIfRunning(const QString& id);
  // Marks the current running task as having a cancel action. The id must
  // match the current task; other ids are ignored.
  void setCancellable(const QString& id, bool cancellable);

  [[nodiscard]] bool isRunning(const QString& id) const;
  [[nodiscard]] bool hasRunning() const { return state_ == State::Running; }
  [[nodiscard]] bool hasActiveTask() const { return task_active_; }

  Q_INVOKABLE void dismiss();
  Q_INVOKABLE void toggleExpanded();
  Q_INVOKABLE void expand();
  Q_INVOKABLE void collapse();
  Q_INVOKABLE void requestCancel();

 signals:
  void changed();
  void stateChanged();
  void cancelRequested();

 private:
  void finish(const QString& id, State state, const QString& title, const QString& detail);
  void setExpanded(bool expanded);
  void scheduleAutoHide();
  void stopAutoHide();
  void applyState(State state);
  static QString stateName(State state);

  State state_ = State::Hidden;
  QString id_;
  QString title_;
  QString detail_;
  double progress_ = -1.0;
  bool expanded_ = false;
  bool cancellable_ = false;
  bool task_active_ = false;
  int success_auto_hide_ms_;
  int info_auto_hide_ms_;
  QTimer* auto_hide_timer_ = nullptr;
};

}  // namespace ft::gui
