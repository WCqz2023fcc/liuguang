#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QVector>

namespace ft::gui {

// Display record for one device group. Kept independent of ft_core types so
// the QML layer only ever sees presentation-safe strings and flags.
struct DeviceRecord {
  QString serial;
  QString model;
  QString codename;
  QString stateToken;
  QString stateLabel;
  QString tone;
  bool fastboot = false;
};

// Display value for the codename field. A fastboot device that did not expose
// a product/codename is shown as unknown instead of an empty placeholder.
[[nodiscard]] QString device_codename_display(const QString& codename, bool fastboot);

// Registered with qmlRegisterType so QML can use the same model class directly
// if needed; the main window currently binds to AppBackend::devices.
class DeviceListModel : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(int count READ count NOTIFY countChanged)

 public:
  enum Role {
    SerialRole = Qt::UserRole + 1,
    ModelRole,
    CodenameRole,
    StateTokenRole,
    StateLabelRole,
    ToneRole,
    FastbootRole,
    LabelRole,
  };
  Q_ENUM(Role)

  explicit DeviceListModel(QObject* parent = nullptr);

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] int count() const;

  void setRecords(QVector<DeviceRecord> records);
  [[nodiscard]] const QVector<DeviceRecord>& records() const { return records_; }

 signals:
  void countChanged();

 private:
  QVector<DeviceRecord> records_;
};

}  // namespace ft::gui
