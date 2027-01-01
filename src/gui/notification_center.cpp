#include "gui/notification_center.h"

namespace ft::gui {

NotificationCenter::NotificationCenter(QObject* parent, int success_auto_hide_ms,
                                       int info_auto_hide_ms)
    : QObject(parent),
      success_auto_hide_ms_(success_auto_hide_ms),
      info_auto_hide_ms_(info_auto_hide_ms),
      auto_hide_timer_(new QTimer(this)) {
  auto_hide_timer_->setSingleShot(true);
  connect(auto_hide_timer_, &QTimer::timeout, this, [this] {
    if (state_ != State::Success && state_ != State::Info) {
      return;
    }
    task_active_ = false;
    expanded_ = false;
    applyState(State::Hidden);
    emit changed();
  });
}

QString NotificationCenter::stateName(State state) {
  switch (state) {
    case State::Hidden:
      return QStringLiteral("hidden");
    case State::Running:
      return QStringLiteral("running");
    case State::Success:
      return QStringLiteral("success");
    case State::Error:
      return QStringLiteral("error");
    case State::Info:
      return QStringLiteral("info");
  }
  return QStringLiteral("hidden");
}

QString NotificationCenter::state() const { return stateName(state_); }

void NotificationCenter::applyState(State state) {
  if (state_ == state) {
    return;
  }
  state_ = state;
  emit stateChanged();
}

void NotificationCenter::stopAutoHide() {
  if (auto_hide_timer_ != nullptr) {
    auto_hide_timer_->stop();
  }
}

void NotificationCenter::scheduleAutoHide() {
  if (auto_hide_timer_ == nullptr || expanded_) {
    return;
  }
  if (state_ == State::Success) {
    auto_hide_timer_->start(success_auto_hide_ms_);
  } else if (state_ == State::Info) {
    auto_hide_timer_->start(info_auto_hide_ms_);
  } else {
    stopAutoHide();
  }
}

void NotificationCenter::start(const QString& id, const QString& title,
                               const QString& detail, double progress) {
  const bool same_task = state_ == State::Running && id_ == id;
  if (!same_task) {
    expanded_ = false;
    if (id_ != id) {
      cancellable_ = false;
    }
  }
  if (state_ == State::Hidden && task_active_ && id_ == id) {
    title_ = title;
    detail_ = detail;
    progress_ = progress;
    stopAutoHide();
    emit changed();
    return;
  }
  id_ = id;
  title_ = title;
  detail_ = detail;
  progress_ = progress;
  task_active_ = true;
  stopAutoHide();
  applyState(State::Running);
  emit changed();
}

void NotificationCenter::update(const QString& id, const QString& title,
                                const QString& detail, double progress) {
  if (id_ != id || state_ != State::Running) {
    return;
  }
  title_ = title;
  detail_ = detail;
  progress_ = progress;
  emit changed();
}

void NotificationCenter::finish(const QString& id, State state, const QString& title,
                                const QString& detail) {
  if (!id.isEmpty() && id != id_) {
    return;
  }
  title_ = title;
  detail_ = detail;
  progress_ = -1.0;
  cancellable_ = false;
  task_active_ = false;
  applyState(state);
  if (state == State::Success || state == State::Info) {
    scheduleAutoHide();
  } else {
    stopAutoHide();
  }
  emit changed();
}

void NotificationCenter::succeed(const QString& id, const QString& title,
                                 const QString& detail) {
  finish(id, State::Success, title, detail);
}

void NotificationCenter::fail(const QString& id, const QString& title,
                              const QString& detail) {
  finish(id, State::Error, title, detail);
}

void NotificationCenter::inform(const QString& id, const QString& title,
                                const QString& detail) {
  finish(id, State::Info, title, detail);
}

void NotificationCenter::complete(const QString& title, const QString& detail,
                                  const QString& tone) {
  State state = State::Info;
  if (tone == QStringLiteral("success")) {
    state = State::Success;
  } else if (tone == QStringLiteral("error") || tone == QStringLiteral("warning")) {
    state = State::Error;
  }
  finish(QString(), state, title, detail);
}

void NotificationCenter::hideIfRunning(const QString& id) {
  if (id_ != id) {
    return;
  }
  if (state_ != State::Running && !(state_ == State::Hidden && task_active_)) {
    return;
  }
  stopAutoHide();
  task_active_ = false;
  expanded_ = false;
  cancellable_ = false;
  applyState(State::Hidden);
  emit changed();
}

void NotificationCenter::setCancellable(const QString& id, bool cancellable) {
  if (state_ != State::Running || id_ != id || cancellable_ == cancellable) {
    return;
  }
  cancellable_ = cancellable;
  emit changed();
}

bool NotificationCenter::isRunning(const QString& id) const {
  return state_ == State::Running && id_ == id;
}

void NotificationCenter::dismiss() {
  if (state_ == State::Hidden) {
    return;
  }
  const bool was_running = state_ == State::Running;
  stopAutoHide();
  if (!was_running) {
    task_active_ = false;
  }
  expanded_ = false;
  applyState(State::Hidden);
  emit changed();
}

void NotificationCenter::setExpanded(bool expanded) {
  if (expanded_ == expanded || state_ == State::Hidden) {
    return;
  }
  expanded_ = expanded;
  if (expanded_) {
    stopAutoHide();
  } else {
    scheduleAutoHide();
  }
  emit changed();
}

void NotificationCenter::toggleExpanded() { setExpanded(!expanded_); }

void NotificationCenter::expand() { setExpanded(true); }

void NotificationCenter::collapse() { setExpanded(false); }

void NotificationCenter::requestCancel() {
  if (state_ != State::Running || !cancellable_) {
    return;
  }
  cancellable_ = false;
  emit changed();
  emit cancelRequested();
}

}  // namespace ft::gui
