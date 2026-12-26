/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TRANSFERWINDOW_H
#define TRANSFERWINDOW_H

#include "dolphin_export.h"

#include <QWidget>

class QBoxLayout;
class QCheckBox;
class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class TransferGraph;
class TransferManager;
class QToolButton;
struct Transfer;

/** The running and waiting transfers on one side, the chosen one on the other. */
class DOLPHIN_EXPORT TransferWindow : public QWidget
{
    Q_OBJECT

public:
    explicit TransferWindow(TransferManager *manager);

    Transfer *selected() const;

    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void placeSwap();
    void refresh();
    void showSelected();
    void placeList();

    TransferManager *m_manager;
    QBoxLayout *m_layout;
    QWidget *m_listPanel;
    QWidget *m_details;
    QWidget *m_line;
    QListWidget *m_list;
    QToolButton *m_swap = nullptr;
    QPushButton *m_startNow, *m_up, *m_down, *m_pause, *m_cancel;
    QCheckBox *m_queue;
    QLabel *m_name, *m_route, *m_amount, *m_files, *m_speed, *m_time;
    QProgressBar *m_progress;
    TransferGraph *m_graph;
};

#endif
