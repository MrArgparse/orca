/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "operationswindow.h"

#include "orcadate.h"

#include <KLocalizedString>
#include <KMessageBox>

#include <QApplication>
#include <QFileSystemWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTreeWidget>
#include <QVBoxLayout>

OperationsWindow::OperationsWindow(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(i18nc("@title:window", "File Operations"));
    auto layout = new QVBoxLayout(this);

    m_list = new QTreeWidget;
    m_list->setHeaderLabels({i18nc("@title:column", "Time"), i18nc("@title:column", "Operation"), i18nc("@title:column", "Where"), QString()});
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(2, QHeaderView::Interactive);
    m_list->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_list->setColumnWidth(2, 220);
    layout->addWidget(m_list);

    auto bottom = new QHBoxLayout;
    layout->addLayout(bottom);
    bottom->addWidget(new QLabel(i18nc("@label", "Keep the last")));
    m_keep = new QSpinBox;
    m_keep->setRange(1, OperationsLog::MaximumEntries);
    m_keep->setValue(OperationsLog::instance().limit());
    m_keep->setKeyboardTracking(false);
    bottom->addWidget(m_keep);
    bottom->addWidget(new QLabel(i18nc("@label", "entries (up to %1)", OperationsLog::MaximumEntries)));
    bottom->addStretch();
    auto clear = new QPushButton(i18nc("@action:button", "Clear Log"));
    clear->setAutoDefault(false);
    bottom->addWidget(clear);

    connect(m_keep, &QSpinBox::valueChanged, &OperationsLog::instance(), &OperationsLog::setLimit);
    connect(clear, &QPushButton::clicked, &OperationsLog::instance(), &OperationsLog::clear);
    connect(&OperationsLog::instance(), &OperationsLog::changed, this, &OperationsWindow::fill);
    // Another window of Orca writes to the same list
    auto watcher = new QFileSystemWatcher(this);
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/orca-files");
    watcher->addPath(folder);
    connect(watcher, &QFileSystemWatcher::directoryChanged, this, &OperationsWindow::fill);

    fill();
    resize(860, 440);
}

void OperationsWindow::fill()
{
    const int generation = ++m_generation;
    const QList<Operation> operations = OperationsLog::instance().entries();
    m_list->clear();
    const QDate today = QDate::currentDate();
    for (const Operation &operation : operations) {
        static const char *const icons[] = {"edit-copy", "go-next", "edit-rename", "user-trash", "insert-link", "folder-new", "document-new", "edit-delete"};
        auto row = new QTreeWidgetItem(m_list);
        const QLocale locale;
        row->setText(0,
                     OrcaDate::chosen()                   ? OrcaDate::iso(operation.time)
                         : operation.time.date() == today ? locale.toString(operation.time.time(), QLocale::ShortFormat)
                                                          : locale.toString(operation.time, QLocale::ShortFormat));
        row->setIcon(1, QIcon::fromTheme(QLatin1String(icons[operation.type])));
        row->setText(1, operation.title());
        row->setText(2, operation.where());
        QStringList full;
        for (const Operation::Item &item : operation.items.mid(0, 15)) {
            full.append(item.from.toDisplayString(QUrl::PreferLocalFile));
        }
        row->setToolTip(1, full.join(QLatin1Char('\n')));

        auto button = new QPushButton(operation.type == Operation::Trash ? i18nc("@action:button", "Restore") : i18nc("@action:button", "Undo"));
        button->setAutoDefault(false);
        button->setEnabled(false); // until it has been looked at
        m_list->setItemWidget(row, 3, button);
        connect(button, &QPushButton::clicked, this, [this, operation, button] {
            button->setEnabled(false);
            OperationsLog::instance().undo(operation, this, [self = QPointer<OperationsWindow>(this)](const QString &error) {
                if (!self) {
                    return;
                }
                if (!error.isEmpty()) {
                    KMessageBox::error(self, error);
                    self->fill();
                }
            });
        });

        // Looking at the files can take a while on a share
        QThreadPool::globalInstance()->start([self = QPointer<OperationsWindow>(this), operation, generation, at = m_list->indexOfTopLevelItem(row)] {
            const QString reason = OperationsLog::whyNot(operation);
            QMetaObject::invokeMethod(
                qApp,
                [self, reason, generation, at] {
                    if (!self || self->m_generation != generation || at >= self->m_list->topLevelItemCount()) {
                        return;
                    }
                    QTreeWidgetItem *row = self->m_list->topLevelItem(at);
                    auto button = qobject_cast<QPushButton *>(self->m_list->itemWidget(row, 3));
                    if (reason.isEmpty()) {
                        if (button) {
                            button->setEnabled(true);
                        }
                    } else {
                        self->m_list->removeItemWidget(row, 3);
                        row->setText(3, reason);
                        for (int column = 0; column < 4; ++column) {
                            row->setForeground(column, self->palette().brush(QPalette::Disabled, QPalette::Text));
                        }
                    }
                },
                Qt::QueuedConnection);
        });
    }
}

#include "moc_operationswindow.cpp"
