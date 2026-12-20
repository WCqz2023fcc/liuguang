#pragma once

#include <QDialog>

#include <QString>

// Safety confirmation used by flash/erase/restore. The operation button stays
// disabled until the user explicitly acknowledges the risk note.
class ConfirmDialog : public QDialog {
  Q_OBJECT

 public:
  ConfirmDialog(const QString& title, const QString& summary, const QString& risk,
                const QString& confirm_label, QWidget* parent = nullptr);
};
