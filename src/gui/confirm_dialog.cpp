#include "gui/confirm_dialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QTextEdit>
#include <QVBoxLayout>

ConfirmDialog::ConfirmDialog(const QString& title, const QString& summary, const QString& risk,
                             const QString& confirm_label, QWidget* parent)
    : QDialog(parent) {
  setWindowTitle(title);
  setModal(true);
  resize(680, 460);

  auto* layout = new QVBoxLayout(this);

  auto* summary_label = new QLabel(summary, this);
  summary_label->setTextFormat(Qt::PlainText);
  summary_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
  summary_label->setWordWrap(true);
  layout->addWidget(summary_label);

  auto* risk_label = new QLabel("Risk:", this);
  layout->addWidget(risk_label);

  auto* risk_view = new QTextEdit(this);
  risk_view->setReadOnly(true);
  risk_view->setPlainText(risk);
  layout->addWidget(risk_view, 1);

  auto* checkbox = new QCheckBox("I understand the risk and want to continue", this);
  layout->addWidget(checkbox);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
  QPushButton* confirm = buttons->addButton(confirm_label, QDialogButtonBox::AcceptRole);
  confirm->setEnabled(false);
  confirm->setAutoDefault(false);
  if (QPushButton* cancel = buttons->button(QDialogButtonBox::Cancel)) {
    cancel->setDefault(true);
  }

  connect(checkbox, &QCheckBox::toggled, confirm, &QPushButton::setEnabled);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

  layout->addWidget(buttons);
}
