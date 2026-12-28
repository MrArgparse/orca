/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "panelsizesdialog.h"

#include <KLocalizedString>
#include <KPluginMetaData>

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

PanelSizesDialog::PanelSizesDialog(PanelSizing *sizing, QWidget *parent)
    : QDialog(parent), m_sizing(sizing) {
  setWindowTitle(i18nc("@title:window", "Configure Panel Sizes"));
  auto layout = new QVBoxLayout(this);
  auto form = new QFormLayout;
  layout->addLayout(form);

  auto heading = [this, form](const QString &text) {
    auto label = new QLabel(text, this);
    QFont font = label->font();
    font.setBold(true);
    label->setFont(font);
    form->addRow(label);
  };
  auto box = [this, form](const QString &text, int lowest, int highest,
                          const QString &suffix) {
    auto spin = new QSpinBox(this);
    spin->setRange(lowest, highest);
    spin->setSuffix(suffix);
    form->addRow(text, spin);
    return spin;
  };
  const QString pixels = i18nc("@item:valuesuffix pixels", " px");
  const QString percent = i18nc("@item:valuesuffix percent", " %");

  heading(i18nc("@title:group", "Side panels (width)"));
  m_places = box(i18nc("@label:spinbox", "Places:"), 0, 2000, pixels);
  m_folders = box(i18nc("@label:spinbox", "Folders:"), 0, 2000, pixels);
  m_information = box(i18nc("@label:spinbox", "Information:"), 0, 2000, pixels);
  auto note = new QLabel(
      i18nc("@info", "Panels stacked in one column share the larger width."),
      this);
  note->setWordWrap(true);
  note->setEnabled(false);
  form->addRow(note);
  heading(i18nc("@title:group", "Bottom panel (height)"));
  m_terminal = box(i18nc("@label:spinbox", "Terminal:"), 0, 2000, pixels);
  if (!KPluginMetaData(QStringLiteral("kf6/parts/konsolepart")).isValid()) {
    // What the terminal panel says too
    auto missing = new QLabel(
        i18n("Terminal cannot be shown because Konsole is not installed. "
             "Please install it and then reopen the panel."),
        this);
    missing->setWordWrap(true);
    form->addRow(missing);
  }
  heading(i18nc("@title:group", "Tab columns (width)"));
  m_tabs = box(i18nc("@label:spinbox", "All tab columns:"), 100, 1000, pixels);
  heading(i18nc("@title:group", "Panes"));
  m_leftShare =
      box(i18nc("@label:spinbox", "Left pane share:"), 10, 90, percent);
  m_topShare = box(i18nc("@label:spinbox", "Top pane share:"), 10, 90, percent);

  auto row = new QHBoxLayout;
  auto current =
      new QPushButton(i18nc("@action:button", "Use Current Sizes"), this);
  connect(current, &QPushButton::clicked, this,
          [this] { show(m_sizing->currentSizes()); });
  auto builtIn =
      new QPushButton(i18nc("@action:button", "Restore Built-in Sizes"), this);
  connect(builtIn, &QPushButton::clicked, this,
          [this] { show(m_sizing->builtInSizes()); });
  row->addWidget(current);
  row->addWidget(builtIn);
  row->addStretch();
  layout->addLayout(row);

  auto now = new QPushButton(i18nc("@action:button", "Reset Sizes Now"), this);
  now->setToolTip(
      i18nc("@info:tooltip", "Applies the values above to this window"));
  connect(now, &QPushButton::clicked, this,
          [this] { m_sizing->apply(values()); });
  layout->addWidget(now, 0, Qt::AlignLeft);

  auto buttons = new QDialogButtonBox(
      QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this,
          &PanelSizesDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  layout->addWidget(buttons);

  show(m_sizing->savedSizes());
}

void PanelSizesDialog::accept() {
  m_sizing->saveSizes(values());
  QDialog::accept();
}

PanelSizing::Sizes PanelSizesDialog::values() const {
  PanelSizing::Sizes sizes = m_sizing->savedSizes();
  sizes.places = m_places->value();
  sizes.folders = m_folders->value();
  sizes.information = m_information->value();
  sizes.terminal = m_terminal->value();
  sizes.tabs = m_tabs->value();
  sizes.leftShare = m_leftShare->value();
  sizes.topShare = m_topShare->value();
  return sizes;
}

void PanelSizesDialog::show(const PanelSizing::Sizes &sizes) {
  m_places->setValue(sizes.places);
  m_folders->setValue(sizes.folders);
  m_information->setValue(sizes.information);
  m_terminal->setValue(sizes.terminal);
  m_tabs->setValue(sizes.tabs);
  m_leftShare->setValue(sizes.leftShare);
  m_topShare->setValue(sizes.topShare);
}

#include "moc_panelsizesdialog.cpp"
