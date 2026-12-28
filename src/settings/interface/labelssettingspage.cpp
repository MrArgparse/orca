/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "labelssettingspage.h"

#include <KColorButton>
#include <KIconButton>
#include <KLocalizedString>
#include <KMessageBox>

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>

namespace
{
/** Asks for the height of its content, but scrolls instead of making the dialog too tall for the screen. */
class FittingScrollArea : public QScrollArea
{
public:
    using QScrollArea::QScrollArea;

    QSize sizeHint() const override
    {
        const QSize content = widget()->sizeHint();
        return QSize(content.width(), qMin(content.height(), screen()->availableGeometry().height() * 3 / 5));
    }
    QSize minimumSizeHint() const override
    {
        return QSize(widget()->minimumSizeHint().width() + verticalScrollBar()->sizeHint().width(), 200);
    }
};
}

LabelsSettingsPage::LabelsSettingsPage(QWidget *parent)
    : SettingsPageBase(parent)
{
    FolderLabels *labels = FolderLabels::instance();
    m_colors.isColor = true;
    m_colors.styles = labels->colorStyles();
    m_statuses.styles = labels->statusStyles();
    m_tabColors.isColor = true;
    m_tabColors.forTabs = true;
    m_tabColors.styles = labels->tabColorStyles();

    auto outer = new QVBoxLayout(this);
    outer->setContentsMargins({});
    auto scroll = new FittingScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    outer->addWidget(scroll);
    auto content = new QWidget(scroll);
    auto layout = new QVBoxLayout(content);
    layout->addWidget(new QLabel(i18nc("@label", "Folder colors:"), this));
    layout->addWidget(createList(m_colors), 2);
    layout->addWidget(new QLabel(i18nc("@label", "Folder statuses:"), this));
    layout->addWidget(createList(m_statuses), 1);
    layout->addWidget(new QLabel(i18nc("@label", "Tab colors:"), this));
    layout->addWidget(createList(m_tabColors), 1);
    scroll->setWidget(content);
}

QWidget *LabelsSettingsPage::createList(List &list)
{
    auto box = new QWidget(this);
    auto row = new QHBoxLayout(box);
    row->setContentsMargins({});

    auto tree = new QTreeWidget(box);
    list.tree = tree;
    tree->setRootIsDecorated(false);
    tree->setIconSize(QSize(22, 22));
    tree->setMinimumHeight(130);
    if (list.isColor) {
        tree->setHeaderLabels({i18nc("@title:column", "Name")});
    } else {
        tree->setHeaderLabels({i18nc("@title:column", "Name"), i18nc("@title:column", "Keep at Top")});
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->header()->setStretchLastSection(false);
    }
    row->addWidget(tree);

    auto buttons = new QVBoxLayout;
    row->addLayout(buttons);
    const auto button = [&](const QString &icon, const QString &text) {
        auto b = new QPushButton(QIcon::fromTheme(icon), text, box);
        buttons->addWidget(b);
        return b;
    };
    auto add = button(QStringLiteral("list-add"), i18nc("@action:button", "Add…"));
    auto change = button(QStringLiteral("document-edit"), i18nc("@action:button", "Edit…"));
    auto remove = button(QStringLiteral("list-remove"), i18nc("@action:button", "Remove"));
    auto up = button(QStringLiteral("arrow-up"), i18nc("@action:button", "Move Up"));
    auto down = button(QStringLiteral("arrow-down"), i18nc("@action:button", "Move Down"));
    auto defaults = button(QStringLiteral("edit-undo"), i18nc("@action:button", "Restore Defaults"));
    buttons->addStretch();

    const auto current = [&list] {
        return list.tree->indexOfTopLevelItem(list.tree->currentItem());
    };
    const auto update = [=, &list] {
        const int i = current();
        change->setEnabled(i >= 0);
        remove->setEnabled(i >= 0);
        up->setEnabled(i > 0);
        down->setEnabled(i >= 0 && i < list.styles.size() - 1);
    };
    connect(tree, &QTreeWidget::currentItemChanged, this, update);

    connect(add, &QPushButton::clicked, this, [this, &list, update] {
        FolderLabels::Style style{QUuid::createUuid().toString(QUuid::Id128).left(12),
                                  QString(),
                                  list.isColor ? QStringLiteral("#3daee9") : QStringLiteral("emblem-favorite")};
        if (edit(style, list)) {
            list.styles.append(style);
            fill(list, list.styles.size() - 1);
            update();
            Q_EMIT changed();
        }
    });
    const auto editCurrent = [this, &list, current, update] {
        const int i = current();
        if (i < 0) {
            return;
        }
        FolderLabels::Style style = list.styles.at(i);
        if (edit(style, list) && !(style == list.styles.at(i))) {
            list.styles[i] = style;
            fill(list, i);
            update();
            Q_EMIT changed();
        }
    };
    connect(change, &QPushButton::clicked, this, editCurrent);
    connect(tree, &QTreeWidget::itemDoubleClicked, this, editCurrent);

    connect(remove, &QPushButton::clicked, this, [this, &list, current, update] {
        const int i = current();
        if (i < 0) {
            return;
        }
        const int used = list.forTabs ? 0 : FolderLabels::instance()->folderCount(list.styles.at(i).id, list.isColor);
        if (used > 0
            && KMessageBox::warningContinueCancel(this,
                                                  i18ncp("@info",
                                                         "%1 folder uses “%2” and will go back to normal when you apply.",
                                                         "%1 folders use “%2” and will go back to normal when you apply.",
                                                         used,
                                                         list.styles.at(i).name))
                != KMessageBox::Continue) {
            return;
        }
        list.styles.removeAt(i);
        fill(list, qMin(i, list.styles.size() - 1));
        update();
        Q_EMIT changed();
    });
    const auto move = [this, &list, current, update](int by) {
        const int i = current();
        if (i < 0 || i + by < 0 || i + by >= list.styles.size()) {
            return;
        }
        list.styles.swapItemsAt(i, i + by);
        fill(list, i + by);
        update();
        Q_EMIT changed();
    };
    connect(up, &QPushButton::clicked, this, [move] {
        move(-1);
    });
    connect(down, &QPushButton::clicked, this, [move] {
        move(1);
    });
    connect(defaults, &QPushButton::clicked, this, [this, &list, update] {
        const auto wanted = list.forTabs ? FolderLabels::defaultTabColors() : list.isColor ? FolderLabels::defaultColors() : FolderLabels::defaultStatuses();
        if (list.styles == wanted) {
            return;
        }
        if (KMessageBox::warningContinueCancel(this,
                                               list.forTabs
                                                   ? i18nc("@info", "This removes your own entries and changes to this list.")
                                                   : i18nc("@info",
                                                           "This removes your own entries and changes to this list. Folders using an entry of yours go back to "
                                                           "normal when you apply."))
            != KMessageBox::Continue) {
            return;
        }
        list.styles = wanted;
        fill(list, 0);
        update();
        Q_EMIT changed();
    });

    fill(list, 0);
    update();
    return box;
}

void LabelsSettingsPage::fill(const List &list, int current)
{
    list.tree->clear();
    for (const FolderLabels::Style &style : list.styles) {
        auto item = new QTreeWidgetItem(list.tree, {style.name});
        // The solid large folder for colors, not the outline the theme draws at small sizes
        const int extent = list.isColor ? 64 : 22;
        QPixmap pixmap;
        if (list.forTabs) {
            pixmap = QPixmap(QSize(22, 22));
            pixmap.fill(Qt::transparent);
            QPainter painter(&pixmap);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(style.look));
            painter.drawRoundedRect(QRectF(2, 4, 18, 14), 3, 3);
        } else {
            pixmap = FolderLabels::preview(style, list.isColor).pixmap(QSize(extent, extent), devicePixelRatioF());
        }
        // The same when selected: theme icons would otherwise be recolored to plain white
        QIcon icon(pixmap);
        icon.addPixmap(pixmap, QIcon::Selected);
        if (!list.isColor) {
            item->setText(1, style.top ? i18nc("@item", "Yes") : i18nc("@item", "No"));
        }
        item->setIcon(0, icon);
    }
    list.tree->setCurrentItem(list.tree->topLevelItem(current));
}

bool LabelsSettingsPage::edit(FolderLabels::Style &style, const List &list)
{
    QDialog dialog(this);
    dialog.setWindowTitle(list.forTabs       ? i18nc("@title:window", "Tab Color")
                              : list.isColor ? i18nc("@title:window", "Folder Color")
                                             : i18nc("@title:window", "Folder Status"));
    auto form = new QFormLayout(&dialog);

    auto name = new QLineEdit(style.name, &dialog);
    form->addRow(i18nc("@label:textbox", "Name:"), name);

    bool builtIn = false;
    if (list.isColor && !list.forTabs) {
        for (const FolderLabels::Style &s : FolderLabels::defaultColors()) {
            builtIn |= s.id == style.id;
        }
    }
    QCheckBox *own = nullptr;
    KColorButton *color = nullptr;
    KIconButton *icon = nullptr;
    QCheckBox *top = nullptr;
    if (list.isColor) {
        color = new KColorButton(style.look.isEmpty() ? QColor(0x3d, 0xae, 0xe9) : QColor(style.look), &dialog);
        if (builtIn) {
            // Unchecked: the icon theme's own folder
            own = new QCheckBox(i18nc("@option:check", "Use my own color:"), &dialog);
            own->setChecked(!style.look.isEmpty());
            color->setEnabled(own->isChecked());
            connect(own, &QCheckBox::toggled, color, &QWidget::setEnabled);
            form->addRow(own, color);
        } else {
            form->addRow(i18nc("@label:chooser", "Color:"), color);
        }
    } else {
        icon = new KIconButton(&dialog);
        icon->setIconSize(32);
        icon->setIcon(style.look);
        form->addRow(i18nc("@label:chooser", "Icon:"), icon);
        top = new QCheckBox(i18nc("@option:check", "Keep these folders at the top"), &dialog);
        top->setChecked(style.top);
        form->addRow(QString(), top);
    }

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    // Names are how the Color and Status columns know an entry, so each must be its own
    const auto check = [&] {
        const QString wanted = name->text().trimmed();
        bool ok = !wanted.isEmpty();
        for (const FolderLabels::Style &other : list.styles) {
            ok &= other.id == style.id || other.name.compare(wanted, Qt::CaseInsensitive) != 0;
        }
        buttons->button(QDialogButtonBox::Ok)->setEnabled(ok);
    };
    connect(name, &QLineEdit::textChanged, &dialog, check);
    check();

    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    style.name = name->text().trimmed();
    if (list.isColor) {
        style.look = own && !own->isChecked() ? QString() : color->color().name();
    } else {
        if (!icon->icon().isEmpty()) {
            style.look = icon->icon();
        }
        style.top = top->isChecked();
    }
    return true;
}

void LabelsSettingsPage::applySettings()
{
    // An image picked as an icon is copied, so that moving or deleting the original doesn't matter
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1String("/orca-files/icons/");
    for (FolderLabels::Style &style : m_statuses.styles) {
        if (QDir::isAbsolutePath(style.look) && !style.look.startsWith(dir) && QFileInfo::exists(style.look)) {
            QDir().mkpath(dir);
            const QString copy = dir + QLatin1String("status-") + style.id + QLatin1Char('-') + QFileInfo(style.look).fileName();
            QFile::remove(copy);
            if (QFile::copy(style.look, copy)) {
                style.look = copy;
            }
        }
    }
    // Copied icons that nothing uses anymore
    const QStringList copies = QDir(dir).entryList({QStringLiteral("status-*")}, QDir::Files);
    for (const QString &file : copies) {
        bool used = false;
        for (const FolderLabels::Style &style : std::as_const(m_statuses.styles)) {
            used |= style.look == dir + file;
        }
        if (!used) {
            QFile::remove(dir + file);
        }
    }
    FolderLabels::instance()->setStyles(m_colors.styles, m_statuses.styles);
    FolderLabels::instance()->setTabColorStyles(m_tabColors.styles);
}

void LabelsSettingsPage::restoreDefaults()
{
  m_colors.styles = FolderLabels::defaultColors();
  m_statuses.styles = FolderLabels::defaultStatuses();
  m_tabColors.styles = FolderLabels::defaultTabColors();
  fill(m_colors, 0);
  fill(m_statuses, 0);
  fill(m_tabColors, 0);
  Q_EMIT changed();
}

#include "moc_labelssettingspage.cpp"
