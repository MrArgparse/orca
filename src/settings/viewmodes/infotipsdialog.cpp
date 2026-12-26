/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "infotipsdialog.h"

#include <KLocalizedString>

#include <QCheckBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTextCursor>
#include <QUuid>
#include <QVBoxLayout>
#include <functional>

InfoTipsDialog::InfoTipsDialog(QWidget *parent)
    : QDialog(parent)
    , m_list(new QListWidget)
    , m_own(new QWidget)
    , m_name(new QLineEdit)
    , m_extensions(new QLineEdit)
    , m_disabled(new QCheckBox(i18nc("@option:check", "No info tip for this type")))
    , m_editor(new QPlainTextEdit)
    , m_insert(new QPushButton(i18nc("@action:button", "Insert Field")))
    , m_delete(new QPushButton(i18nc("@action:button", "Delete")))
    , m_types(InfoTip::types())
{
    setWindowTitle(i18nc("@title:window", "Info Tips"));
    for (const InfoTip::Type &type : std::as_const(m_types)) {
        m_list->addItem(type.name);
    }
    m_list->item(InfoTip::AllFiles)->setToolTip(i18nc("@info:tooltip", "Any file which is none of the other types"));
    m_list->setFixedWidth(200);
    m_editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_editor->setTabStopDistance(m_editor->fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);

    auto ownLayout = new QFormLayout(m_own);
    ownLayout->setContentsMargins(0, 0, 0, 0);
    ownLayout->addRow(i18nc("@label:textbox", "Name:"), m_name);
    ownLayout->addRow(i18nc("@label:textbox", "Extensions:"), m_extensions);
    m_extensions->setPlaceholderText(i18nc("@info:placeholder", "cr2, nef, arw"));
    connect(m_name, &QLineEdit::textEdited, this, [this](const QString &name) {
        m_list->item(m_shown)->setText(name);
    });

    auto menu = new QMenu(this);
    QHash<QString, QMenu *> groups;
    auto insert = [this](QMenu *into, const QString &label, const QString &text) {
        connect(into->addAction(label), &QAction::triggered, this, [this, text] {
            m_editor->insertPlainText(text);
            m_editor->setFocus();
        });
    };
    const auto fields = InfoTip::fields();
    for (const InfoTip::Field &field : fields) {
        if (field.group.isEmpty()) {
            continue;
        }
        QMenu *&group = groups[field.group];
        if (!group) {
            group = menu->addMenu(field.group);
        }
        insert(group, field.label, QLatin1Char('{') + field.key + QLatin1Char('}'));
    }
    // These are commands: they read the whole file or folder
    QMenu *checksums = menu->addMenu(i18nc("@title:menu", "Checksums"));
    for (const auto &[label, program] : {std::pair{QStringLiteral("MD5"), QStringLiteral("md5sum")},
                                         std::pair{QStringLiteral("SHA-1"), QStringLiteral("sha1sum")},
                                         std::pair{QStringLiteral("SHA-256"), QStringLiteral("sha256sum")}}) {
        insert(checksums, label, QStringLiteral("{command:%1 \"$1\" | cut -d\" \" -f1}").arg(program));
    }
    menu->addSeparator();
    insert(menu, i18nc("@action:inmenu", "Command Output"), QStringLiteral("{command:wc -c < \"$1\"}"));
    menu->addSeparator();
    insert(menu, i18nc("@action:inmenu", "Folder Size"), QStringLiteral("{command:du -sh \"$1\" | cut -f1}"));
    for (const InfoTip::Field &field : fields) {
        if (field.group.isEmpty()) {
            insert(menu, field.label, QLatin1Char('{') + field.key + QLatin1Char('}'));
        }
    }
    m_insert->setMenu(menu);

    auto reset = new QPushButton(i18nc("@action:button", "Reset"));
    connect(reset, &QPushButton::clicked, this, [this] {
        const bool own = m_types.at(m_shown).custom;
        m_editor->setPlainText(InfoTip::defaultTemplate(own ? InfoTip::AllFiles : InfoTip::Kind(m_shown)));
        m_disabled->setChecked(false);
    });
    connect(m_disabled, &QCheckBox::toggled, this, [this](bool off) {
        m_editor->setEnabled(!off);
        m_insert->setEnabled(!off);
        for (QPushButton *button : std::as_const(m_styleButtons)) {
            button->setEnabled(!off);
        }
    });

    auto newType = new QPushButton(i18nc("@action:button", "New"));
    connect(newType, &QPushButton::clicked, this, [this] {
        add({{}, i18nc("@item:inlistbox", "New type"), {}, InfoTip::defaultTemplate(InfoTip::AllFiles), false, true});
    });
    auto duplicate = new QPushButton(i18nc("@action:button", "Duplicate"));
    connect(duplicate, &QPushButton::clicked, this, [this] {
        keepShown();
        InfoTip::Type copy = m_types.at(m_shown);
        copy.name = i18nc("@item:inlistbox a copy of a file type", "%1 (copy)", copy.name);
        copy.extensions.clear(); // two types cannot both claim them
        copy.custom = true;
        add(copy);
    });
    connect(m_delete, &QPushButton::clicked, this, [this] {
        const int row = std::exchange(m_shown, -1);
        m_types.removeAt(row);
        delete m_list->takeItem(row);
        showType(m_list->currentRow());
    });

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
    // The built-in types only, and like everything here it counts once OK is pressed
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, [this] {
        for (int kind = 0; kind < InfoTip::KindCount; ++kind) {
            m_types[kind].text = InfoTip::defaultTemplate(InfoTip::Kind(kind));
            m_types[kind].off = false;
        }
        const int row = std::exchange(m_shown, -1);
        if (row >= InfoTip::KindCount) {
            m_shown = row;
            keepShown(); // what is being typed for an own type stays
        }
        showType(row);
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &InfoTipsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &InfoTipsDialog::reject);

    auto listing = new QVBoxLayout;
    listing->addWidget(m_list);
    auto typeButtons = new QHBoxLayout;
    typeButtons->addWidget(newType);
    typeButtons->addWidget(duplicate);
    listing->addLayout(typeButtons);
    listing->addWidget(m_delete);

    auto editing = new QVBoxLayout;
    editing->addWidget(m_own);
    editing->addWidget(m_disabled);
    editing->addWidget(m_editor);
    auto note =
        new QLabel(i18nc("@info", "Two or more spaces start a new column. A command runs in bash on every hover, with the file as \"$1\"; one to a line."));
    note->setWordWrap(true);
    editing->addWidget(note);
    // Each puts its tags around what is selected
    auto styles = new QHBoxLayout;
    auto style = [this, styles](const QString &label, const QString &tip, std::function<std::pair<QString, QString>()> tags) {
        auto button = new QPushButton(label);
        button->setToolTip(tip);
        button->setAutoDefault(false);
        styles->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, tags] {
            const auto [open, close] = tags();
            if (open.isEmpty()) {
                return;
            }
            QTextCursor cursor = m_editor->textCursor();
            // The selection has a paragraph separator where the text has a new line
            const QString selected = cursor.selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
            cursor.insertText(open + selected + close);
            if (selected.isEmpty()) {
                cursor.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, close.size());
                m_editor->setTextCursor(cursor);
            }
            m_editor->setFocus();
        });
        m_styleButtons << button;
    };
    auto plainTag = [](const char *name) {
        return [name] {
            return std::pair{QStringLiteral("<%1>").arg(QLatin1String(name)), QStringLiteral("</%1>").arg(QLatin1String(name))};
        };
    };
    style(i18nc("@action:button", "Bold"), QString(), plainTag("b"));
    style(i18nc("@action:button", "Italic"), QString(), plainTag("i"));
    style(i18nc("@action:button", "Underline"), QString(), plainTag("u"));
    style(i18nc("@action:button", "Bigger"), QString(), plainTag("big"));
    style(i18nc("@action:button", "Smaller"), QString(), plainTag("small"));
    style(i18nc("@action:button", "Color…"), QString(), [this] {
        const QColor color = QColorDialog::getColor(Qt::white, this);
        if (!color.isValid()) {
            return std::pair{QString(), QString()};
        }
        return std::pair{QStringLiteral("<color=%1>").arg(color.name()), QStringLiteral("</color>")};
    });
    styles->addStretch();
    editing->insertLayout(editing->indexOf(m_editor), styles);
    auto under = new QHBoxLayout;
    under->addWidget(m_insert);
    under->addWidget(reset);
    under->addStretch();
    editing->addLayout(under);

    auto top = new QHBoxLayout;
    top->addLayout(listing);
    top->addLayout(editing, 1);
    auto layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(buttons);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        keepShown();
        showType(row);
    });
    m_list->setCurrentRow(InfoTip::AllFiles);
    resize(820, 580);
}

void InfoTipsDialog::keepShown()
{
    if (m_shown < 0 || m_shown >= m_types.size()) {
        return;
    }
    InfoTip::Type &type = m_types[m_shown];
    type.text = m_editor->toPlainText();
    type.off = m_disabled->isChecked();
    if (type.custom) {
        type.name = m_name->text();
        type.extensions.clear();
        // "cr2 nef", ".cr2, *.nef": all mean the same
        static const QRegularExpression between(QStringLiteral("[\\s,;]+"));
        static const QRegularExpression before(QStringLiteral("^\\*?\\."));
        const QStringList written = m_extensions->text().split(between, Qt::SkipEmptyParts);
        for (QString extension : written) {
            type.extensions << extension.remove(before);
        }
    }
}

void InfoTipsDialog::showType(int row)
{
    m_shown = row;
    if (row < 0) {
        return;
    }
    const InfoTip::Type &type = m_types.at(row);
    m_own->setVisible(type.custom);
    m_delete->setEnabled(type.custom);
    m_name->setText(type.name);
    m_extensions->setText(type.extensions.join(QLatin1String(", ")));
    m_editor->setPlainText(type.text);
    m_disabled->setChecked(type.off);
}

void InfoTipsDialog::add(InfoTip::Type type)
{
    type.id = QStringLiteral("Own") + QUuid::createUuid().toString(QUuid::Id128).left(10);
    m_types << type;
    m_list->addItem(type.name);
    m_list->setCurrentRow(m_list->count() - 1);
    m_name->selectAll();
    m_name->setFocus();
}

void InfoTipsDialog::accept()
{
    keepShown();
    InfoTip::store(m_types);
    QDialog::accept();
}
