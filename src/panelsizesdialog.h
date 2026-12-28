/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef PANELSIZESDIALOG_H
#define PANELSIZESDIALOG_H

#include "panelsizing.h"

#include <QDialog>

class QSpinBox;

/** The sizes which "Reset" goes back to. */
class PanelSizesDialog : public QDialog {
  Q_OBJECT

public:
  PanelSizesDialog(PanelSizing *sizing, QWidget *parent);

  void accept() override;

private:
  PanelSizing::Sizes values() const;
  void show(const PanelSizing::Sizes &sizes);

  PanelSizing *m_sizing;
  QSpinBox *m_places;
  QSpinBox *m_folders;
  QSpinBox *m_information;
  QSpinBox *m_terminal = nullptr; // only with Konsole, which the terminal needs
  QSpinBox *m_tabs;
  QSpinBox *m_leftShare;
  QSpinBox *m_topShare;
};

#endif
