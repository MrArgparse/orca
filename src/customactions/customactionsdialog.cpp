/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "customactionsdialog.h"

#include "dolphinmainwindow.h"

#include <KActionCollection>
#include <KIconButton>
#include <KIconLoader>
#include <KKeySequenceWidget>
#include <KLocalizedString>
#include <KMessageBox>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUuid>
#include <QVBoxLayout>

CustomActionsDialog::CustomActionsDialog(DolphinMainWindow *window)
    : QDialog(window)
    , m_window(window)
    , m_actions(CustomAction::load())
{
    setWindowTitle(i18nc("@title:window", "Custom Actions"));

    auto layout = new QVBoxLayout(this);
    auto columns = new QHBoxLayout;
    layout->addLayout(columns);

    auto left = new QVBoxLayout;
    columns->addLayout(left);
    m_list = new QListWidget;
    m_list->setFixedWidth(230);
    left->addWidget(m_list);
    auto listButtons = new QHBoxLayout;
    left->addLayout(listButtons);
    auto newButton = new QPushButton(i18nc("@action:button", "New"));
    auto copyButton = new QPushButton(i18nc("@action:button", "Copy"));
    auto deleteButton = new QPushButton(i18nc("@action:button", "Delete"));
    for (QPushButton *button : {newButton, copyButton, deleteButton}) {
        button->setAutoDefault(false);
        listButtons->addWidget(button);
    }

    auto moveButtons = new QHBoxLayout;
    left->addLayout(moveButtons);
    auto upButton = new QPushButton(QIcon::fromTheme(QStringLiteral("go-up")),
                                    i18nc("@action:button", "Move Up"));
    auto downButton =
        new QPushButton(QIcon::fromTheme(QStringLiteral("go-down")),
                        i18nc("@action:button", "Move Down"));
    for (QPushButton *button : {upButton, downButton}) {
      button->setAutoDefault(false);
      moveButtons->addWidget(button);
    }
    const auto enableMoves = [this, upButton, downButton] {
      upButton->setEnabled(m_list->currentRow() > 0);
      downButton->setEnabled(m_list->currentRow() >= 0 &&
                             m_list->currentRow() < m_list->count() - 1);
    };
    connect(m_list, &QListWidget::currentRowChanged, this, enableMoves);
    connect(upButton, &QPushButton::clicked, this, [this] { moveAction(-1); });
    connect(downButton, &QPushButton::clicked, this, [this] { moveAction(1); });

    m_editing = new QWidget;
    columns->addWidget(m_editing, 1);
    auto form = new QFormLayout(m_editing);
    form->setContentsMargins({});
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

    m_name = new QLineEdit;
    form->addRow(i18nc("@label", "Name:"), m_name);

    m_icon = new KIconButton;
    m_icon->setIconSize(KIconLoader::SizeSmallMedium);
    m_icon->setIconType(KIconLoader::NoGroup, KIconLoader::Any);
    form->addRow(i18nc("@label", "Icon:"), m_icon);

    m_script = new QPlainTextEdit;
    m_script->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_script->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_script->setTabChangesFocus(false);
    m_script->setMinimumHeight(180);
    form->addRow(i18nc("@label", "Bash script:"), m_script);
    auto hint = new QLabel(i18nc("@info", "\"$@\" selected items · $ORCA_FOLDER this folder · $ORCA_OTHER_FOLDER other pane"));
    hint->setWordWrap(true);
    form->addRow(QString(), hint);

    auto showIn = new QHBoxLayout;
    m_menu = new QCheckBox(i18nc("@option:check", "Context menu"));
    m_toolbar = new QCheckBox(i18nc("@option:check", "Toolbar"));
    showIn->addWidget(m_menu);
    showIn->addWidget(m_toolbar);
    showIn->addStretch();
    form->addRow(i18nc("@label", "Show in:"), showIn);

    auto appears = new QHBoxLayout;
    m_appears = new QComboBox;
    // In the order of CustomAction::Appears
    m_appears->addItems({i18nc("@item:inlistbox", "Anything selected"),
                         i18nc("@item:inlistbox", "Files"),
                         i18nc("@item:inlistbox", "Folders"),
                         i18nc("@item:inlistbox", "Videos"),
                         i18nc("@item:inlistbox", "Music"),
                         i18nc("@item:inlistbox", "Images"),
                         i18nc("@item:inlistbox", "Documents"),
                         i18nc("@item:inlistbox", "Archives"),
                         i18nc("@item:inlistbox", "Programs"),
                         i18nc("@item:inlistbox", "These extensions"),
                         i18nc("@item:inlistbox", "Always, even with nothing selected")});
    m_extensions = new QLineEdit;
    m_extensions->setPlaceholderText(i18nc("@info:placeholder", "e.g. cr2 nef"));
    appears->addWidget(m_appears);
    appears->addWidget(m_extensions, 1);
    appears->addStretch();
    form->addRow(i18nc("@label", "Appears for:"), appears);

    m_run = new QComboBox;
    m_run->addItems(
        {i18nc("@item:inlistbox", "In the background"), i18nc("@item:inlistbox", "In the terminal panel"), i18nc("@item:inlistbox", "In a new terminal")});
    form->addRow(i18nc("@label", "Run:"), m_run);

    m_shortcut = new KKeySequenceWidget;
    m_shortcut->setCheckForConflictsAgainst(KKeySequenceWidget::None);
    form->addRow(i18nc("@label", "Shortcut:"), m_shortcut);

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &CustomActionsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    for (const CustomAction &action : std::as_const(m_actions)) {
        m_list->addItem(new QListWidgetItem(QIcon::fromTheme(action.icon, QIcon::fromTheme(QStringLiteral("system-run"))), action.name));
    }

    connect(m_list, &QListWidget::currentRowChanged, this, &CustomActionsDialog::showRow);
    connect(newButton, &QPushButton::clicked, this, [this] {
        CustomAction action;
        action.name = i18nc("@item", "New action");
        action.icon = QStringLiteral("system-run");
        add(action);
    });
    connect(copyButton, &QPushButton::clicked, this, [this] {
        if (m_current >= 0) {
            keep();
            CustomAction action = m_actions.at(m_current);
            action.name = i18nc("@item", "%1 (copy)", action.name);
            action.shortcut = QKeySequence();
            add(action);
        }
    });
    connect(deleteButton, &QPushButton::clicked, this, [this] {
        const int row = m_current;
        if (row >= 0) {
            m_current = -1;
            m_actions.removeAt(row);
            delete m_list->takeItem(row);
            showRow(m_list->currentRow());
        }
    });
    connect(m_name, &QLineEdit::textChanged, this, [this](const QString &name) {
        if (m_current >= 0) {
            m_list->item(m_current)->setText(name);
        }
    });
    connect(m_icon, &KIconButton::iconChanged, this, [this](const QString &icon) {
        if (m_current >= 0) {
            m_list->item(m_current)->setIcon(QIcon::fromTheme(icon));
        }
    });
    connect(m_appears, &QComboBox::currentIndexChanged, this, [this](int index) {
        m_extensions->setVisible(index == CustomAction::Extensions);
    });
    connect(m_shortcut, &KKeySequenceWidget::keySequenceChanged, this, &CustomActionsDialog::checkShortcut);

    m_list->setCurrentRow(0);
    showRow(m_list->currentRow());
    enableMoves();
    resize(860, 560);
}

void CustomActionsDialog::add(CustomAction action)
{
    action.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    keep();
    m_actions.append(action);
    m_list->addItem(new QListWidgetItem(QIcon::fromTheme(action.icon), action.name));
    m_list->setCurrentRow(m_list->count() - 1);
    m_name->setFocus();
    m_name->selectAll();
}

void CustomActionsDialog::moveAction(int by) {
  const int from = m_list->currentRow();
  const int to = from + by;
  if (from < 0 || to < 0 || to >= m_list->count()) {
    return;
  }
  keep();
  m_current = -1; // rows are changing under the form
  m_actions.move(from, to);
  {
    const QSignalBlocker blocker(m_list);
    m_list->insertItem(to, m_list->takeItem(from));
    m_list->setCurrentRow(-1);
  }
  m_list->setCurrentRow(to);
}

void CustomActionsDialog::showRow(int row)
{
    keep();
    m_current = -1;
    m_editing->setEnabled(row >= 0 && row < m_actions.size());
    const CustomAction action = m_editing->isEnabled() ? m_actions.at(row) : CustomAction();
    m_name->setText(action.name);
    m_icon->setIcon(action.icon);
    m_script->setPlainText(action.script);
    m_menu->setChecked(action.menu);
    m_toolbar->setChecked(action.toolbar);
    m_appears->setCurrentIndex(action.appears);
    m_extensions->setText(action.extensions);
    m_extensions->setVisible(action.appears == CustomAction::Extensions);
    m_run->setCurrentIndex(action.run);
    m_shortcut->setKeySequence(action.shortcut, KKeySequenceWidget::NoValidate);
    if (m_editing->isEnabled()) {
        m_current = row;
    }
}

void CustomActionsDialog::keep()
{
    if (m_current < 0 || m_current >= m_actions.size()) {
        return;
    }
    CustomAction &action = m_actions[m_current];
    action.name = m_name->text();
    action.icon = m_icon->icon();
    action.script = m_script->toPlainText();
    action.menu = m_menu->isChecked();
    action.toolbar = m_toolbar->isChecked();
    action.appears = CustomAction::Appears(m_appears->currentIndex());
    action.extensions = m_extensions->text();
    action.run = CustomAction::Run(m_run->currentIndex());
    action.shortcut = m_shortcut->keySequence();
}

void CustomActionsDialog::checkShortcut(const QKeySequence &shortcut)
{
    if (m_current < 0 || shortcut.isEmpty()) {
        return;
    }
    QString taken;
    const QList<QAction *> builtIn = m_window->actionCollection()->actions();
    for (QAction *action : builtIn) {
        if (action->shortcuts().contains(shortcut)) {
            taken = KLocalizedString::removeAcceleratorMarker(action->text());
        }
    }
    for (int i = 0; i < m_actions.size(); ++i) {
        if (i != m_current && m_actions.at(i).shortcut == shortcut) {
            taken = m_actions.at(i).name;
        }
    }
    if (!taken.isEmpty()) {
        m_shortcut->clearKeySequence();
        KMessageBox::error(this, i18nc("@info", "%1 is already used by “%2”.", shortcut.toString(QKeySequence::NativeText), taken));
    }
}

void CustomActionsDialog::accept()
{
    keep();
    CustomAction::store(m_actions);
    QDialog::accept();
}

#include "moc_customactionsdialog.cpp"
