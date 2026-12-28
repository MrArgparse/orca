/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "transferwindow.h"

#include "dolphin_generalsettings.h"
#include "transfermanager.h"

#include <KFormat>
#include <KIO/CopyJob>
#include <KLocalizedString>

#include <QApplication>
#include <QCheckBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace
{
enum Role {
    JobRole = Qt::UserRole, // none for the headings
    SubRole,
    FractionRole, // below zero for no bar
};

QString amountText(double bytes)
{
    return KFormat().formatByteSize(bytes);
}

QString speedText(double bytesPerSecond)
{
    return i18nc("@info a speed", "%1/s", amountText(bytesPerSecond));
}

QString timeText(qint64 seconds)
{
    const QString minutes =
        QStringLiteral("%1:%2").arg((seconds / 60) % 60, seconds >= 3600 ? 2 : 1, 10, QLatin1Char('0')).arg(seconds % 60, 2, 10, QLatin1Char('0'));
    return seconds >= 3600 ? QString::number(seconds / 3600) + QLatin1Char(':') + minutes : minutes;
}

/** A card per transfer: its name, what it is doing, and how far along it is. */
class TransferDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const int line = option.fontMetrics.height();
        return index.data(JobRole).isValid() ? QSize(100, 2 * line + 22) : QSize(100, line + 8);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QPalette &palette = option.palette;
        const QColor text = palette.color(QPalette::Text);
        QColor dim = text;
        dim.setAlphaF(0.65);
        const int line = option.fontMetrics.height();

        if (!index.data(JobRole).isValid()) {
            QFont font = option.font;
            font.setBold(true);
            painter->setFont(font);
            painter->setPen(dim);
            painter->drawText(option.rect.adjusted(4, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, index.data().toString());
            painter->restore();
            return;
        }

        const QRectF card = QRectF(option.rect).adjusted(1.5, 1.5, -1.5, -1.5);
        const QColor accent = palette.color(QPalette::Active, QPalette::Highlight);
        QColor fill = palette.color(QPalette::Base);
        QColor border = text;
        border.setAlphaF(0.2);
        if (option.state & QStyle::State_Selected) {
            fill = accent;
            fill.setAlpha(55);
            border = accent;
        }
        painter->setPen(border);
        painter->setBrush(fill);
        painter->drawRoundedRect(card, 4, 4);

        const QRect inner = option.rect.adjusted(10, 6, -10, -6);
        painter->setPen(text);
        painter->drawText(QRect(inner.left(), inner.top(), inner.width(), line),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          option.fontMetrics.elidedText(index.data().toString(), Qt::ElideMiddle, inner.width()));
        painter->setPen(dim);
        painter->drawText(QRect(inner.left(), inner.top() + line, inner.width(), line),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          option.fontMetrics.elidedText(index.data(SubRole).toString(), Qt::ElideRight, inner.width()));
        const double fraction = index.data(FractionRole).toDouble();
        if (fraction >= 0) {
            QColor track = text;
            track.setAlphaF(0.18);
            const QRectF bar(inner.left(), inner.bottom() - 3, inner.width(), 5);
            painter->setPen(Qt::NoPen);
            painter->setBrush(track);
            painter->drawRoundedRect(bar, 2.5, 2.5);
            painter->setBrush(accent);
            painter->drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * fraction, bar.height()), 2.5, 2.5);
        }
        painter->restore();
    }
};

KJob *jobOf(const QListWidgetItem *item)
{
    return item ? static_cast<KJob *>(item->data(JobRole).value<void *>()) : nullptr;
}
}

/** The speed over the whole transfer, in the accent color. */
class TransferGraph : public QWidget
{
public:
    using QWidget::QWidget;

    void set(const QList<double> &samples, double peak, double now)
    {
        m_samples = samples;
        m_peak = peak;
        m_now = now;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const QColor accent = palette().color(QPalette::Active, QPalette::Highlight);
        QColor grid = palette().color(QPalette::Text);
        grid.setAlphaF(0.1);
        const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        painter.fillRect(area, palette().color(QPalette::Base));
        painter.setPen(grid);
        for (int i = 1; i < 4; ++i) {
            const qreal y = area.top() + area.height() * i / 4;
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        }

        if (m_samples.size() > 1 && m_peak > 0) {
            QPainterPath line;
            for (int i = 0; i < m_samples.size(); ++i) {
                // The graph fills from the left, and then squeezes
                const qreal x = area.left() + area.width() * i / std::max<int>(m_samples.size() - 1, 60);
                const qreal y = area.bottom() - (area.height() - 18) * std::min(1.0, m_samples.at(i) / m_peak);
                i ? line.lineTo(x, y) : line.moveTo(x, y);
            }
            QPainterPath under = line;
            under.lineTo(line.currentPosition().x(), area.bottom());
            under.lineTo(area.left(), area.bottom());
            QColor fill = accent;
            fill.setAlpha(70);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.fillPath(under, fill);
            painter.setPen(QPen(accent, 1.6));
            painter.drawPath(line);
        }
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(area.adjusted(8, 4, -8, -4), Qt::AlignLeft | Qt::AlignTop, speedText(m_now));
        painter.setPen(grid);
        painter.drawRect(area);
    }

private:
    QList<double> m_samples;
    double m_peak = 0;
    double m_now = 0;
};

namespace {
/** What a queued transfer will do, and what it is waiting for. */
QString waitingText(int mode, const QString &volumes) {
  switch (mode) {
  case KIO::CopyJob::Move:
    return i18nc("@info %1 a server or drive", "Move, waiting for %1", volumes);
  case KIO::CopyJob::Link:
    return i18nc("@info %1 a server or drive", "Link, waiting for %1", volumes);
  default:
    return i18nc("@info %1 a server or drive", "Copy, waiting for %1", volumes);
  }
}
} // namespace

TransferWindow::TransferWindow(TransferManager *manager)
    : QWidget(nullptr, Qt::Window)
    , m_manager(manager)
{
    setAttribute(Qt::WA_QuitOnClose, false);
    resize(780, 420);

    m_listPanel = new QWidget(this);
    m_listPanel->setFixedWidth(270);
    auto listLayout = new QVBoxLayout(m_listPanel);
    listLayout->setContentsMargins(8, 8, 8, 8);

    m_list = new QListWidget(m_listPanel);
    m_list->setItemDelegate(new TransferDelegate(m_list));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->viewport()->setAutoFillBackground(false);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    listLayout->addWidget(m_list);

    // On the line of the first heading, at its right end. A child of the viewport, so it scrolls with it.
    auto swap = new QToolButton(m_list->viewport());
    swap->setObjectName(QStringLiteral("swap"));
    swap->setIcon(QIcon::fromTheme(QStringLiteral("document-swap"), QIcon::fromTheme(QStringLiteral("view-refresh"))));
    swap->setAutoRaise(true);
    swap->setIconSize(QSize(16, 16));
    swap->setFocusPolicy(Qt::TabFocus);
    swap->setToolTip(i18nc("@info:tooltip", "Move the list to the other side"));
    swap->setAccessibleName(swap->toolTip());
    m_swap = swap;
    m_list->viewport()->installEventFilter(this);
    connect(m_list->verticalScrollBar(), &QScrollBar::valueChanged, this, &TransferWindow::placeSwap);

    auto queueRow = new QHBoxLayout;
    listLayout->addLayout(queueRow);
    m_startNow = new QPushButton(i18nc("@action:button", "Start now"), m_listPanel);
    m_up = new QPushButton(QIcon::fromTheme(QStringLiteral("arrow-up")), QString(), m_listPanel);
    m_down = new QPushButton(QIcon::fromTheme(QStringLiteral("arrow-down")), QString(), m_listPanel);
    m_up->setToolTip(i18nc("@info:tooltip", "Move earlier in the queue"));
    m_down->setToolTip(i18nc("@info:tooltip", "Move later in the queue"));
    m_up->setAccessibleName(m_up->toolTip());
    m_down->setAccessibleName(m_down->toolTip());
    m_queue = new QCheckBox(i18nc("@option:check", "Queue"), m_listPanel);
    m_queue->setToolTip(i18nc("@info:tooltip", "Transfers that share a drive or a server take turns"));
    queueRow->addWidget(m_startNow);
    queueRow->addWidget(m_up);
    queueRow->addWidget(m_down);
    queueRow->addStretch();
    queueRow->addWidget(m_queue);

    m_line = new QFrame(this);
    static_cast<QFrame *>(m_line)->setFrameShape(QFrame::VLine);
    static_cast<QFrame *>(m_line)->setFrameShadow(QFrame::Sunken);

    m_details = new QWidget(this);
    auto details = new QVBoxLayout(m_details);
    details->setContentsMargins(14, 12, 14, 12);
    const auto label = [this](QLabel *&target) {
        target = new QLabel(m_details);
        target->setTextFormat(Qt::PlainText);
        target->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // long names must not widen the window
        return target;
    };
    details->addWidget(label(m_name));
    QFont bold = m_name->font();
    bold.setBold(true);
    m_name->setFont(bold);
    details->addWidget(label(m_route));
    m_graph = new TransferGraph(m_details);
    m_graph->setMinimumHeight(110);
    details->addWidget(m_graph, 1);
    m_progress = new QProgressBar(m_details);
    m_progress->setRange(0, 1000);
    details->addWidget(m_progress);
    auto amounts = new QHBoxLayout;
    details->addLayout(amounts);
    amounts->addWidget(label(m_amount), 1);
    amounts->addWidget(label(m_files), 1);
    m_files->setAlignment(Qt::AlignRight);
    details->addWidget(label(m_speed));
    details->addWidget(label(m_time));
    auto buttons = new QHBoxLayout;
    details->addLayout(buttons);
    m_pause = new QPushButton(m_details);
    m_cancel = new QPushButton(QIcon::fromTheme(QStringLiteral("dialog-cancel")), i18nc("@action:button", "Cancel"), m_details);
    buttons->addStretch();
    buttons->addWidget(m_pause);
    buttons->addWidget(m_cancel);

    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);
    placeList();

    connect(swap, &QToolButton::clicked, this, [this] {
        GeneralSettings::setTransferListOnRight(!GeneralSettings::transferListOnRight());
        GeneralSettings::self()->save();
        placeList();
    });
    connect(m_queue, &QCheckBox::clicked, this, [this](bool on) {
        GeneralSettings::setQueueTransfers(on);
        GeneralSettings::self()->save();
        m_manager->schedule();
        refresh();
    });
    connect(m_list, &QListWidget::currentItemChanged, this, &TransferWindow::showSelected);
    connect(m_startNow, &QPushButton::clicked, this, [this] {
        if (Transfer *transfer = selected()) {
            m_manager->startNow(transfer);
        }
    });
    connect(m_up, &QPushButton::clicked, this, [this] {
        if (Transfer *transfer = selected()) {
            m_manager->move(transfer, -1);
        }
    });
    connect(m_down, &QPushButton::clicked, this, [this] {
        if (Transfer *transfer = selected()) {
            m_manager->move(transfer, 1);
        }
    });
    connect(m_pause, &QPushButton::clicked, this, [this] {
        if (Transfer *transfer = selected()) {
            m_manager->setPaused(transfer, !transfer->paused);
        }
    });
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        if (Transfer *transfer = selected()) {
            m_manager->cancel(transfer);
        }
    });
    connect(manager, &TransferManager::changed, this, &TransferWindow::refresh);
    refresh();
}

void TransferWindow::placeList()
{
    for (QWidget *widget : {m_listPanel, m_line, m_details}) {
        m_layout->removeWidget(widget);
    }
    const bool right = GeneralSettings::transferListOnRight();
    m_layout->addWidget(right ? m_details : m_listPanel);
    m_layout->addWidget(m_line);
    m_layout->addWidget(right ? m_listPanel : m_details);
    m_layout->setStretchFactor(m_details, 1);
}

void TransferWindow::placeSwap()
{
    const int row = m_list->fontMetrics().height() + 8; // the height of a heading
    const int side = std::min(row, m_swap->sizeHint().height());
    m_swap->setGeometry(m_list->viewport()->width() - side - 2, (row - side) / 2 - m_list->verticalScrollBar()->value(), side, side);
    m_swap->raise();
}

bool TransferWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_list->viewport() && event->type() == QEvent::Resize) {
        placeSwap();
    }
    return QWidget::eventFilter(watched, event);
}

Transfer *TransferWindow::selected() const
{
    return m_manager->transferFor(jobOf(m_list->currentItem()));
}

void TransferWindow::refresh()
{
    if (!isVisible() && m_list->count() > 0) {
        // Brought up to date when shown again
        if (!m_manager->transfers().isEmpty()) {
            return;
        }
    }
    const KJob *chosen = jobOf(m_list->currentItem());
    const int scroll = m_list->verticalScrollBar()->value();
    QSignalBlocker blocker(m_list);
    m_list->clear();

    double total = 0, done = 0;
    // What runs is listed under what it does, then what waits for its turn
    const std::pair<int, QString> groups[] = {{KIO::CopyJob::Copy, i18nc("@title:group transfers", "Copying")},
                                              {KIO::CopyJob::Move, i18nc("@title:group transfers", "Moving")},
                                              {KIO::CopyJob::Link, i18nc("@title:group transfers", "Linking")},
                                              {-1, i18nc("@title:group transfers", "Waiting")}};
    for (const auto &[mode, title] : groups) {
        const bool waiting = mode < 0;
        bool headed = false;
        for (Transfer *transfer : m_manager->transfers()) {
            if (transfer->waiting != waiting || !transfer->job || (!waiting && transfer->mode != mode)) {
                continue;
            }
            if (!headed) {
                auto heading = new QListWidgetItem(title, m_list);
                heading->setFlags(Qt::NoItemFlags);
                headed = true;
            }
            auto item = new QListWidgetItem(transfer->name, m_list);
            item->setData(JobRole, QVariant::fromValue(static_cast<void *>(transfer->job.data())));
            const double fraction = transfer->totalBytes ? double(transfer->doneBytes) / transfer->totalBytes : 0;
            QString sub;
            if (waiting) {
              sub = waitingText(transfer->mode, transfer->volumeNames.value(0));
            } else if (transfer->paused) {
                sub = i18nc("@info", "Paused");
            } else {
                sub = i18nc("@info %1 a server or drive, %2 a speed", "%1 · %2", transfer->volumeNames.value(0), speedText(transfer->speed));
            }
            item->setData(SubRole, sub);
            item->setData(FractionRole, waiting ? -1.0 : fraction);
            item->setToolTip(transfer->from + QStringLiteral(" → ") + transfer->to);
            if (transfer->job == chosen) {
                m_list->setCurrentItem(item);
            }
            if (!waiting) {
                total += transfer->totalBytes;
                done += transfer->doneBytes;
            }
        }
    }
    if (!m_list->currentItem()) {
        for (int i = 0; i < m_list->count(); ++i) {
            if (jobOf(m_list->item(i))) {
                m_list->setCurrentRow(i);
                break;
            }
        }
    }
    m_list->verticalScrollBar()->setValue(scroll);
    placeSwap();
    m_queue->setChecked(GeneralSettings::queueTransfers());
    setWindowTitle(total > 0 ? i18nc("@title:window", "Transfers (%1%)", int(done * 100 / total)) : i18nc("@title:window", "Transfers"));
    showSelected();
}

void TransferWindow::showSelected()
{
    const Transfer *transfer = selected();
    m_details->setEnabled(transfer);
    m_startNow->setEnabled(transfer && transfer->waiting);
    bool earlier = false, later = false, seen = false;
    for (const Transfer *other : m_manager->transfers()) {
        if (other == transfer) {
            seen = true;
        } else if (other->waiting) {
            (seen ? later : earlier) = true;
        }
    }
    m_up->setEnabled(transfer && transfer->waiting && earlier);
    m_down->setEnabled(transfer && transfer->waiting && later);
    if (!transfer) {
        return;
    }

    const auto elide = [](QLabel *label, const QString &text) {
        label->setText(label->fontMetrics().elidedText(text, Qt::ElideMiddle, std::max(100, label->width())));
        label->setToolTip(text);
    };
    elide(m_name, transfer->sources == 1 || transfer->current.isEmpty() ? transfer->name : transfer->current.section(QLatin1Char('/'), -1));
    elide(m_route, transfer->from + QStringLiteral("  →  ") + transfer->to);
    m_graph->set(transfer->samples, transfer->peak, transfer->speed);
    m_progress->setValue(transfer->totalBytes ? int(1000 * double(transfer->doneBytes) / transfer->totalBytes) : 0);
    m_amount->setText(transfer->totalBytes ? i18nc("@info bytes done of all", "%1 of %2", amountText(transfer->doneBytes), amountText(transfer->totalBytes))
                                           : QString());
    m_files->setText(transfer->totalFiles ? i18nc("@info",
                                                  "File %1 of %2",
                                                  std::clamp<qulonglong>(transfer->doneFiles, 1, transfer->totalFiles) /* the one in progress is counted */,
                                                  transfer->totalFiles)
                                          : QString());

    const double average = transfer->activeMs ? transfer->doneBytes * 1000.0 / transfer->activeMs : 0;
    const bool quiet = !transfer->waiting && !transfer->paused && transfer->quietTicks * TransferManager::TickMs >= 4000 && transfer->doneBytes > 0;
    if (transfer->waiting) {
      m_speed->setText(waitingText(
          transfer->mode, transfer->volumeNames.join(QLatin1String(", "))));
    } else if (transfer->paused) {
        m_speed->setText(i18nc("@info", "Paused"));
    } else if (quiet) {
        m_speed->setText(i18nc("@info no bytes are arriving", "Stalled"));
    } else {
        m_speed->setText(i18nc("@info", "Speed %1 · average %2 · peak %3", speedText(transfer->speed), speedText(average), speedText(transfer->peak)));
    }
    QString time = transfer->waiting ? QString() : i18nc("@info", "Elapsed %1", timeText(transfer->activeMs / 1000));
    if (!transfer->waiting && !transfer->paused && !quiet && average > 0 && transfer->totalBytes > transfer->doneBytes) {
        // From the speed of late, which follows changes better than the average
        double recent = 0;
        const int count = std::min<int>(20, transfer->samples.size());
        for (int i = transfer->samples.size() - count; i < transfer->samples.size(); ++i) {
            recent += transfer->samples.at(i) / count;
        }
        if (recent > 0) {
            time += QStringLiteral(" · ") + i18nc("@info", "about %1 left", timeText((transfer->totalBytes - transfer->doneBytes) / recent));
        }
    }
    m_time->setText(time);
    m_pause->setEnabled(!transfer->waiting);
    m_pause->setText(transfer->paused ? i18nc("@action:button", "Resume") : i18nc("@action:button", "Pause"));
    m_pause->setIcon(QIcon::fromTheme(transfer->paused ? QStringLiteral("media-playback-start") : QStringLiteral("media-playback-pause")));
}

#include "moc_transferwindow.cpp"
