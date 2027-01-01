#include "gui/device_list_model.h"

#include <utility>

namespace ft::gui {

QString device_codename_display(const QString& codename, bool fastboot) {
  if (!codename.isEmpty()) {
    return codename;
  }
  return fastboot ? QStringLiteral("未知（fastboot）") : QStringLiteral("—");
}

DeviceListModel::DeviceListModel(QObject* parent) : QAbstractListModel(parent) {}

int DeviceListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(records_.size());
}

QVariant DeviceListModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= records_.size()) {
    return {};
  }
  const DeviceRecord& record = records_.at(index.row());
  switch (role) {
    case SerialRole:
      return record.serial;
    case ModelRole:
      return record.model;
    case CodenameRole:
      return record.codename;
    case StateTokenRole:
      return record.stateToken;
    case StateLabelRole:
      return record.stateLabel;
    case ToneRole:
      return record.tone;
    case FastbootRole:
      return record.fastboot;
    case LabelRole:
      return QStringLiteral("%1 · %2 · %3")
          .arg(record.serial,
               record.model.isEmpty() ? QStringLiteral("未知设备") : record.model,
               record.stateLabel);
    default:
      return {};
  }
}

QHash<int, QByteArray> DeviceListModel::roleNames() const {
  return {
      {SerialRole, "serial"},       {ModelRole, "model"},
      {CodenameRole, "codename"},   {StateTokenRole, "stateToken"},
      {StateLabelRole, "stateLabel"}, {ToneRole, "tone"},
      {FastbootRole, "fastboot"},   {LabelRole, "label"},
  };
}

int DeviceListModel::count() const { return static_cast<int>(records_.size()); }

void DeviceListModel::setRecords(QVector<DeviceRecord> records) {
  const int previous_count = count();
  beginResetModel();
  records_ = std::move(records);
  endResetModel();
  if (previous_count != count()) {
    emit countChanged();
  }
}

}  // namespace ft::gui
