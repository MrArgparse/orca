/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "folderpicturesdialog.h"

#include "kitemviews/private/folderpictures.h"

#include <KLocalizedString>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

FolderPicturesDialog::FolderPicturesDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(i18nc("@title:window", "Folder Pictures"));
    const FolderPictures::Settings settings = FolderPictures::instance().settings();

    auto layout = new QVBoxLayout(this);
    m_enabled = new QCheckBox(i18nc("@option:check", "Use a picture from inside the folder as its thumbnail"));
    m_enabled->setChecked(settings.enabled);
    layout->addWidget(m_enabled);

    auto rest = new QWidget;
    layout->addWidget(rest);
    auto inner = new QVBoxLayout(rest);
    inner->setContentsMargins({});
    inner->addWidget(new QLabel(i18nc("@label", "File names to look for, first match wins (* matches any text)")));

    auto row = new QHBoxLayout;
    inner->addLayout(row);
    m_names = new QListWidget;
    m_names->addItems(settings.names);
    m_names->setCurrentRow(0);
    row->addWidget(m_names);
    auto column = new QVBoxLayout;
    row->addLayout(column);
    auto button = [column](const QString &text) {
        auto result = new QPushButton(text);
        result->setAutoDefault(false);
        column->addWidget(result);
        return result;
    };
    connect(button(i18nc("@action:button", "Add…")), &QPushButton::clicked, this, [this] {
        const QString name = QInputDialog::getText(this, i18nc("@title:window", "Folder Pictures"), i18nc("@label", "File name:")).trimmed();
        if (!name.isEmpty()) {
            m_names->addItem(name);
            m_names->setCurrentRow(m_names->count() - 1);
        }
    });
    connect(button(i18nc("@action:button", "Edit…")), &QPushButton::clicked, this, [this] {
        QListWidgetItem *item = m_names->currentItem();
        if (!item) {
            return;
        }
        const QString name =
            QInputDialog::getText(this, i18nc("@title:window", "Folder Pictures"), i18nc("@label", "File name:"), QLineEdit::Normal, item->text()).trimmed();
        if (!name.isEmpty()) {
            item->setText(name);
        }
    });
    connect(button(i18nc("@action:button", "Remove")), &QPushButton::clicked, this, [this] {
        delete m_names->takeItem(m_names->currentRow());
    });
    const auto move = [this](int by) {
        const int from = m_names->currentRow();
        const int to = from + by;
        if (from >= 0 && to >= 0 && to < m_names->count()) {
            QListWidgetItem *item = m_names->takeItem(from);
            m_names->insertItem(to, item);
            m_names->setCurrentRow(to);
        }
    };
    connect(button(i18nc("@action:button", "Up")), &QPushButton::clicked, this, [move] {
        move(-1);
    });
    connect(button(i18nc("@action:button", "Down")), &QPushButton::clicked, this, [move] {
        move(1);
    });
    column->addStretch();

    m_onShares = new QCheckBox(i18nc("@option:check", "Also on network shares (slower)"));
    m_onShares->setChecked(settings.onShares);
    inner->addWidget(m_onShares);

    auto looks = new QHBoxLayout;
    inner->addLayout(looks);
    looks->addWidget(new QLabel(i18nc("@label", "Show it:")));
    m_onFolder = new QRadioButton(i18nc("@option:radio", "On the folder"));
    m_pictureOnly = new QRadioButton(i18nc("@option:radio", "Picture only"));
    (settings.pictureOnly ? m_pictureOnly : m_onFolder)->setChecked(true);
    looks->addWidget(m_onFolder);
    looks->addWidget(m_pictureOnly);
    looks->addStretch();

    inner->addWidget(new QLabel(i18nc("@info", "Shown in views which have previews switched on.")));

    rest->setEnabled(settings.enabled);
    connect(m_enabled, &QCheckBox::toggled, rest, &QWidget::setEnabled);

    // Apart from the above: these count whether or not that is switched on
    layout->addSpacing(12);
    layout->addWidget(new QLabel(i18nc("@title:group", "Folder previews")));
    m_previewTilt = new QCheckBox(i18nc("@option:check", "Tilt pictures"));
    m_previewTilt->setChecked(settings.previewTilt);
    layout->addWidget(m_previewTilt);
    m_previewBorder = new QCheckBox(
        i18nc("@option:check",
              "Border around pictures in folders without a matching picture"));
    m_previewBorder->setChecked(settings.previewBorder);
    layout->addWidget(m_previewBorder);

    auto buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel |
                             QDialogButtonBox::RestoreDefaults);
    // Only fills in the dialog: nothing changes before OK
    connect(
        buttons->button(QDialogButtonBox::RestoreDefaults),
        &QPushButton::clicked, this, [this] {
          const FolderPictures::Settings defaults;
          m_enabled->setChecked(defaults.enabled);
          m_names->clear();
          m_names->addItems(FolderPictures::defaultNames());
          m_names->setCurrentRow(0);
          m_onShares->setChecked(defaults.onShares);
          (defaults.pictureOnly ? m_pictureOnly : m_onFolder)->setChecked(true);
          m_previewBorder->setChecked(defaults.previewBorder);
          m_previewTilt->setChecked(defaults.previewTilt);
        });
    connect(buttons, &QDialogButtonBox::accepted, this, &FolderPicturesDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    resize(560, 520);
}

void FolderPicturesDialog::accept()
{
    FolderPictures::Settings settings;
    settings.enabled = m_enabled->isChecked();
    for (int i = 0; i < m_names->count(); ++i) {
        settings.names.append(m_names->item(i)->text());
    }
    settings.onShares = m_onShares->isChecked();
    settings.pictureOnly = m_pictureOnly->isChecked();
    settings.previewBorder = m_previewBorder->isChecked();
    settings.previewTilt = m_previewTilt->isChecked();
    FolderPictures::instance().store(settings);
    QDialog::accept();
}

#include "moc_folderpicturesdialog.cpp"
