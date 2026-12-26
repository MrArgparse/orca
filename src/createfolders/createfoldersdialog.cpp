/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "createfoldersdialog.h"

#include "operations/operationslog.h"

#include "multicursoredit.h"

#include <KConfigGroup>
#include <KFileUtils>
#include <KIO/FileUndoManager>
#include <KIO/JobUiDelegateFactory>
#include <KIO/MkdirJob>
#include <KIO/MkpathJob>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QTextBlock>
#include <QVBoxLayout>

namespace
{
KConfigGroup settings()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("CreateFolders"));
}

QUrl childOf(const QUrl &folder, const QString &name)
{
    QUrl url = folder;
    QString path = url.path();
    if (!path.endsWith(QLatin1Char('/'))) {
        path += QLatin1Char('/');
    }
    url.setPath(path + name);
    return url;
}

/** The parts of a name between slashes. */
QStringList partsOf(const QString &name)
{
    return name.split(QLatin1Char('/'), Qt::SkipEmptyParts);
}
} // namespace

CreateFoldersDialog::CreateFoldersDialog(const QUrl &location, QWidget *parent)
    : QDialog(parent)
    , m_location(location)
{
    setWindowTitle(i18nc("@title:window", "Create Folder"));
    setWindowModality(Qt::WindowModal);

    auto layout = new QVBoxLayout(this);
    auto top = new QHBoxLayout;
    layout->addLayout(top);
    auto icon = new QLabel;
    icon->setPixmap(QIcon::fromTheme(QStringLiteral("folder-new")).pixmap(48));
    top->addWidget(icon, 0, Qt::AlignTop);
    auto right = new QVBoxLayout;
    top->addLayout(right);

    m_prompt = new QLabel;
    right->addWidget(m_prompt);
    m_edit = new MultiCursorEdit;
    m_edit->setAccessibleName(i18nc("@info", "Folder names"));
    m_prompt->setBuddy(m_edit);
    right->addWidget(m_edit, 1);
    m_note = new QLabel;
    m_note->setWordWrap(true);
    m_note->setTextFormat(Qt::PlainText);
    right->addWidget(m_note);
    m_multiple = new QCheckBox(i18nc("@option:check", "Create multiple folders"));
    m_multiple->setToolTip(i18nc("@info:tooltip",
                                 "Ctrl+click adds or removes a cursor, Ctrl+drag adds a selection, Ctrl+Shift+drag selects the same "
                                 "part of several lines. Ctrl+Enter creates the folders."));
    right->addWidget(m_multiple);
    auto where = new QLabel(i18nc("@info", "Location: %1", location.toDisplayString(QUrl::PreferLocalFile | QUrl::StripTrailingSlash)));
    where->setTextFormat(Qt::PlainText);
    where->setTextInteractionFlags(Qt::TextSelectableByMouse);
    right->addWidget(where);
    m_length = new QLabel;
    right->addWidget(m_length);

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &CreateFoldersDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    m_edit->installEventFilter(this);

    // A free name to start with
    QString suggestion = i18nc("Default name for a new folder", "New Folder");
    if (location.isLocalFile() && QFileInfo::exists(childOf(location, suggestion).toLocalFile())) {
        suggestion = KFileUtils::suggestName(location, suggestion);
    }
    m_edit->setPlainText(suggestion);
    m_edit->selectAll();

    connect(m_edit, &QPlainTextEdit::textChanged, this, &CreateFoldersDialog::update);
    connect(m_edit, &QPlainTextEdit::cursorPositionChanged, this, &CreateFoldersDialog::update);
    connect(m_multiple, &QCheckBox::toggled, this, &CreateFoldersDialog::setMultiple);
    m_multiple->setChecked(settings().readEntry("Multiple", false));
    setMultiple(m_multiple->isChecked());
    m_edit->setFocus();
}

void CreateFoldersDialog::setMultiple(bool multiple)
{
    m_prompt->setText(multiple ? i18nc("@label", "Enter the folder names, one per line:") : i18nc("@label", "Enter the folder name:"));
    if (multiple) {
        // Characters of equal width, so that the same columns line up from line to line
        m_edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    } else {
        m_edit->setFont(font());
    }
    const int line = m_edit->fontMetrics().lineSpacing();
    const int frame = 2 * (m_edit->frameWidth() + int(m_edit->document()->documentMargin()));
    if (multiple) {
        m_edit->setMaximumHeight(QWIDGETSIZE_MAX);
        m_edit->setMinimumHeight(line * 10 + frame);
        m_edit->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        m_edit->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    } else {
        // Back to one name: the first line
        const QString first = names().value(0);
        if (m_edit->document()->blockCount() > 1) {
            m_edit->setPlainText(first);
            m_edit->selectAll();
        }
        m_edit->setFixedHeight(line + frame);
        m_edit->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_edit->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
    m_ok->setDefault(true);
    setMinimumWidth(fontMetrics().averageCharWidth() * 70);
    update();
    layout()->activate();
    resize(width(), sizeHint().height()); // no gaps after going back to one name
}

QStringList CreateFoldersDialog::names() const
{
    QStringList result;
    const auto lines = m_edit->toPlainText().split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString name = partsOf(line).join(QLatin1Char('/'));
        if (!name.trimmed().isEmpty() && !result.contains(name)) {
            result << name;
        }
    }
    return result;
}

bool CreateFoldersDialog::isTaken(const QString &name) const
{
    return m_location.isLocalFile() && QFileInfo::exists(childOf(m_location, name).toLocalFile());
}

void CreateFoldersDialog::update()
{
    // With one name there is one line: pasted line breaks do not make a second
    if (!m_multiple->isChecked() && m_edit->document()->blockCount() > 1) {
        const QString joined = m_edit->toPlainText().trimmed().replace(QLatin1Char('\n'), QLatin1Char(' '));
        m_edit->setPlainText(joined);
        m_edit->moveCursor(QTextCursor::End);
        return; // setting the text has called this again
    }

    const QString line = m_edit->textCursor().block().text();
    const QString location = m_location.toDisplayString(QUrl::PreferLocalFile | QUrl::StripTrailingSlash);
    m_length->setText(i18nc("@info number of characters",
                            "Length:  Name: %1   Path: %2",
                            line.size(),
                            location.size() + (location.endsWith(QLatin1Char('/')) ? 0 : 1) + line.size()));

    const QStringList all = names();
    QString error;
    QString warning;
    QStringList taken;
    for (const QString &name : all) {
        const QStringList parts = partsOf(name);
        if (parts.contains(QLatin1String(".")) || parts.contains(QLatin1String(".."))) {
            error = i18nc("@info", "\".\" and \"..\" can't be used as folder names.");
        } else if (isTaken(name)) {
            taken << name;
        } else if (std::any_of(parts.begin(), parts.end(), [](const QString &part) {
                       return part.startsWith(QLatin1Char('.'));
                   })) {
            warning = i18nc("@info", "Names starting with a dot make hidden folders.");
        }
    }
    if (error.isEmpty() && !taken.isEmpty()) {
        if (taken.size() == all.size()) {
            error = all.size() == 1 ? i18nc("@info", "\"%1\" already exists.", taken.first()) : i18nc("@info", "All of these already exist.");
        } else {
            warning = i18nc("@info %1 is a list of names", "Already there and left as they are: %1", taken.join(QLatin1String(", ")));
        }
    }
    m_note->setText(error.isEmpty() ? warning : error);
    m_note->setVisible(!m_note->text().isEmpty());
    m_ok->setEnabled(error.isEmpty() && !all.isEmpty());
}

void CreateFoldersDialog::accept()
{
    if (!m_ok->isEnabled()) {
        return;
    }
    settings().writeEntry("Multiple", m_multiple->isChecked());
    settings().sync();

    const QStringList all = names();
    QDialog::accept(); // gets out of the way while the folders are made
    for (const QString &name : all) {
        if (isTaken(name)) {
            continue;
        }
        const QUrl url = childOf(m_location, name);
        const QUrl top = childOf(m_location, partsOf(name).value(0));
        KIO::Job *job;
        if (name.contains(QLatin1Char('/'))) {
            job = KIO::mkpath(url, m_location);
            KIO::FileUndoManager::self()->recordJob(KIO::FileUndoManager::Mkpath, {}, url, job);
        } else {
            job = KIO::mkdir(url);
            KIO::FileUndoManager::self()->recordJob(KIO::FileUndoManager::Mkdir, {}, url, job);
        }
        ++m_pending;
        connect(job, &KJob::result, this, [this, top, url](KJob *job) {
            if (job->error()) {
                Q_EMIT errorMessage(job->errorString());
            } else {
                m_madeAll << url;
                if (!m_made.contains(top)) {
                    m_made << top;
                }
            }
            if (--m_pending == 0) {
                if (!m_made.isEmpty()) {
                    OperationsLog::instance().addCreated(Operation::CreateFolders, m_madeAll);
                    Q_EMIT created(m_made);
                }
                deleteLater();
            }
        });
    }
    if (m_pending == 0) {
        deleteLater();
    }
}

void CreateFoldersDialog::reject()
{
    QDialog::reject();
    deleteLater();
}

bool CreateFoldersDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_edit && event->type() == QEvent::KeyPress) {
        const auto key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && (!m_multiple->isChecked() || key->modifiers() & Qt::ControlModifier)) {
            accept();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

#include "moc_createfoldersdialog.cpp"
