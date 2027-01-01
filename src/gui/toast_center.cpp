#include "gui/toast_center.h"

#include <QTimer>
#include <QVariantMap>

#include <algorithm>

namespace ft::gui {

ToastCenter::ToastCenter(QObject* parent, int warning_auto_hide_ms,
                         int error_auto_hide_ms, int info_auto_hide_ms,
                         int max_visible)
    : QObject(parent),
      warning_auto_hide_ms_(std::max(0, warning_auto_hide_ms)),
      error_auto_hide_ms_(std::max(0, error_auto_hide_ms)),
      info_auto_hide_ms_(std::max(0, info_auto_hide_ms)),
      max_visible_(std::max(1, max_visible)) {}

QVariantList ToastCenter::toasts() const {
  QVariantList list;
  list.reserve(entries_.size());
  for (const Entry& entry : entries_) {
    QVariantMap item;
    item.insert(QStringLiteral("id"), entry.id);
    item.insert(QStringLiteral("tone"), entry.tone);
    item.insert(QStringLiteral("title"), entry.title);
    item.insert(QStringLiteral("message"), entry.message);
    list.append(item);
  }
  return list;
}

void ToastCenter::warn(const QString& title, const QString& message) {
  add(QStringLiteral("warning"), title, message, warning_auto_hide_ms_);
}

void ToastCenter::error(const QString& title, const QString& message) {
  add(QStringLiteral("error"), title, message, error_auto_hide_ms_);
}

void ToastCenter::info(const QString& title, const QString& message) {
  add(QStringLiteral("info"), title, message, info_auto_hide_ms_);
}

void ToastCenter::add(const QString& tone, const QString& title, const QString& message,
                      int auto_hide_ms) {
  if (title.isEmpty() && message.isEmpty()) {
    return;
  }
  while (entries_.size() >= max_visible_) {
    entries_.removeFirst();
  }
  Entry entry;
  entry.id = next_id_++;
  entry.tone = tone;
  entry.title = title;
  entry.message = message;
  entries_.append(entry);
  const int id = entry.id;
  if (auto_hide_ms > 0) {
    // The callback is scoped to this object and removes by id, so a toast that
    // was dismissed or evicted earlier makes the timer a harmless no-op.
    QTimer::singleShot(auto_hide_ms, this, [this, id] { removeById(id); });
  }
  emit changed();
}

void ToastCenter::removeById(int id) {
  for (int i = 0; i < entries_.size(); ++i) {
    if (entries_.at(i).id != id) {
      continue;
    }
    entries_.removeAt(i);
    emit changed();
    return;
  }
}

void ToastCenter::dismiss(const QVariant& id) {
  bool converted = false;
  const int numeric = id.toInt(&converted);
  const QString text_id = id.toString();
  for (int i = 0; i < entries_.size(); ++i) {
    const Entry& entry = entries_.at(i);
    if ((converted && entry.id == numeric) ||
        (!text_id.isEmpty() && text_id == QString::number(entry.id))) {
      entries_.removeAt(i);
      emit changed();
      return;
    }
  }
}

void ToastCenter::dismissAll() {
  if (entries_.isEmpty()) {
    return;
  }
  entries_.clear();
  emit changed();
}

}  // namespace ft::gui
