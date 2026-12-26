/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "batchrenamedialog.h"

#include <KColorScheme>
#include <KIO/BatchRenameJob>
#include <KIO/FileUndoManager>
#include <KJobWidgets>
#include <KLocalizedString>
#include <KMessageBox>
#include <kio_version.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QThread>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <sys/stat.h>

namespace
{
/** Draws a line at the right of each cell, so that the columns are told apart */
class ColumnLineDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);
        if (index.column() < index.model()->columnCount() - 1) {
            const QColor line = KColorScheme::shade(option.palette.color(QPalette::Base), KColorScheme::MidShade);
            const int x = option.direction == Qt::RightToLeft ? option.rect.left() : option.rect.right();
            painter->fillRect(x, option.rect.top(), 1, option.rect.height(), line);
        }
    }
};

QString folderOf(const KFileItem &item)
{
    return item.url().adjusted(QUrl::RemoveFilename | QUrl::StripTrailingSlash).toString();
}
}

BatchRenameDialog::BatchRenameDialog(const KFileItemList &items, QWidget *parent)
    : QDialog(parent)
    , m_items(items)
{
    setWindowTitle(i18ncp("@title:window", "Rename %1 Item", "Rename %1 Items", items.count()));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(820, 620);
    auto layout = new QVBoxLayout(this);

    auto columns = new QHBoxLayout;
    layout->addLayout(columns);
    auto left = new QFormLayout;
    auto right = new QFormLayout;
    columns->addLayout(left, 1);
    columns->addSpacing(16);
    columns->addLayout(right, 1);

    const auto edit = [this](const QString &placeholder = QString()) {
        auto e = new QLineEdit(this);
        e->setPlaceholderText(placeholder);
        e->setClearButtonEnabled(true);
        connect(e, &QLineEdit::textChanged, this, &BatchRenameDialog::preview);
        return e;
    };
    const auto check = [this](const QString &text, bool checked = false) {
        auto c = new QCheckBox(text, this);
        c->setChecked(checked);
        connect(c, &QCheckBox::toggled, this, &BatchRenameDialog::preview);
        return c;
    };
    const auto combo = [this](const QStringList &entries) {
        auto c = new QComboBox(this);
        c->addItems(entries);
        connect(c, &QComboBox::currentIndexChanged, this, &BatchRenameDialog::preview);
        return c;
    };
    const auto spin = [this](int value, int minimum, int maximum) {
        auto s = new QSpinBox(this);
        s->setRange(minimum, maximum);
        s->setValue(value);
        connect(s, &QSpinBox::valueChanged, this, &BatchRenameDialog::preview);
        return s;
    };

    m_search = edit();
    m_replacement = edit();
    m_regex = check(i18nc("@option:check", "Regular expression"));
    m_matchCase = check(i18nc("@option:check", "Match case"));
    m_allMatches = check(i18nc("@option:check", "Every match"), true);
    m_scope = combo({i18nc("@item:inlistbox", "Name"), i18nc("@item:inlistbox", "Extension"), i18nc("@item:inlistbox", "Name and extension")});
    left->addRow(i18nc("@label:textbox", "Search for:"), m_search);
    left->addRow(i18nc("@label:textbox", "Replace with:"), m_replacement);
    left->addRow(QString(), m_regex);
    left->addRow(QString(), m_matchCase);
    left->addRow(QString(), m_allMatches);
    left->addRow(i18nc("@label:listbox", "Apply to:"), m_scope);

    m_newName = edit(i18nc("@info:placeholder", "Keep each name"));
    m_prefix = edit();
    m_suffix = edit();
    m_case = combo({i18nc("@item:inlistbox", "Keep"),
                    i18nc("@item:inlistbox", "lower case"),
                    i18nc("@item:inlistbox", "UPPER CASE"),
                    i18nc("@item:inlistbox", "Title Case")});
    right->addRow(i18nc("@label:textbox", "New name:"), m_newName);
    right->addRow(i18nc("@label:textbox", "Prefix:"), m_prefix);
    right->addRow(i18nc("@label:textbox", "Suffix:"), m_suffix);
    right->addRow(i18nc("@label:listbox", "Letters:"), m_case);
    m_number = check(i18nc("@option:check", "Add a number"));
    m_numberPlace = combo({i18nc("@item:inlistbox where a number goes", "After the name"), i18nc("@item:inlistbox where a number goes", "Before the name")});
    auto numberRow = new QHBoxLayout;
    numberRow->addWidget(m_number);
    numberRow->addWidget(m_numberPlace, 1);
    right->addRow(i18nc("@label", "Numbering:"), numberRow);
    m_start = spin(1, 0, 999999999);
    m_step = spin(1, 1, 100000);
    m_digits = spin(qMax(1, int(QString::number(items.count()).size())), 1, 12);
    auto spins = new QHBoxLayout;
    const auto labelled = [this, spins](const QString &text, QWidget *widget) {
        spins->addWidget(new QLabel(text, this));
        spins->addWidget(widget, 1);
    };
    labelled(i18nc("@label:spinbox first number", "Start"), m_start);
    labelled(i18nc("@label:spinbox", "Step"), m_step);
    labelled(i18nc("@label:spinbox", "Digits"), m_digits);
    right->addRow(QString(), spins);

    m_preview = new QTreeWidget(this);
    m_preview->setHeaderLabels({i18nc("@title:column", "Name"), i18nc("@title:column", "New Name"), i18nc("@title:column", "Problem")});
    m_preview->setRootIsDecorated(false);
    m_preview->setUniformRowHeights(true);
    m_preview->setSelectionMode(QAbstractItemView::NoSelection);
    m_preview->setAlternatingRowColors(true);
    m_preview->setItemDelegate(new ColumnLineDelegate(m_preview));
    m_preview->header()->setStretchLastSection(false);
    m_preview->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_preview->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_preview->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    for (const KFileItem &item : items) {
        new QTreeWidgetItem(m_preview, {item.url().fileName(), QString(), QString()});
    }
    layout->addWidget(m_preview, 1);

    auto bottom = new QHBoxLayout;
    layout->addLayout(bottom);
    m_status = new QLabel(this);
    bottom->addWidget(m_status, 1);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_rename = buttons->addButton(i18nc("@action:button", "Rename"), QDialogButtonBox::AcceptRole);
    m_rename->setIcon(QIcon::fromTheme(QStringLiteral("edit-rename")));
    m_rename->setDefault(true);
    bottom->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &BatchRenameDialog::start);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

#if KIO_VERSION < QT_VERSION_CHECK(6, 31, 0)
    // KDE's job can't change extensions before this version
    m_scope->setEnabled(false);
#endif

    // What is in the folders now, read aside: a share which hangs must not freeze the window
    QStringList folders;
    for (const KFileItem &item : items) {
        const QString path = item.localPath();
        if (!path.isEmpty()) {
            const QString pair = folderOf(item) + QLatin1Char('\n') + path.left(path.lastIndexOf(QLatin1Char('/')) + 1);
            if (!folders.contains(pair)) {
                folders.append(pair);
            }
        }
    }
    QPointer<BatchRenameDialog> self(this);
    auto found = std::make_shared<QSet<QString>>();
    QThread *thread = QThread::create([folders, found] {
        for (const QString &pair : folders) {
            const QStringList parts = pair.split(QLatin1Char('\n'));
            const QStringList names = QDir(parts.at(1)).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
            for (const QString &name : names) {
                found->insert(parts.at(0) + QLatin1Char('/') + name);
            }
        }
    });
    connect(thread, &QThread::finished, qApp, [self, found] {
        if (self) {
            self->m_existing = *found;
            self->m_listed = true;
            self->preview();
        }
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();

    preview();
    m_search->setFocus();
}

BatchRename::Rules BatchRenameDialog::rules() const
{
    BatchRename::Rules r;
    r.scope = static_cast<BatchRename::Scope>(m_scope->currentIndex());
    r.newName = m_newName->text();
    r.search = m_search->text();
    r.replacement = m_replacement->text();
    r.regex = m_regex->isChecked();
    r.matchCase = m_matchCase->isChecked();
    r.allMatches = m_allMatches->isChecked();
    r.letters = static_cast<BatchRename::Case>(m_case->currentIndex());
    r.prefix = m_prefix->text();
    r.suffix = m_suffix->text();
    r.number = m_number->isChecked();
    r.numberInFront = m_numberPlace->currentIndex() == 1;
    r.start = m_start->value();
    r.step = m_step->value();
    r.digits = m_digits->value();
    return r;
}

void BatchRenameDialog::preview()
{
    if (!m_rename) {
        return; // still being built
    }
    const BatchRename::Rules now = rules();
    for (QWidget *widget :
         {static_cast<QWidget *>(m_numberPlace), static_cast<QWidget *>(m_start), static_cast<QWidget *>(m_step), static_cast<QWidget *>(m_digits)}) {
        widget->setEnabled(now.number);
    }

    m_entries.clear();
    for (int i = 0; i < m_items.count(); ++i) {
        const KFileItem &item = m_items.at(i);
        const QString from = item.url().fileName();
        m_entries.append({folderOf(item), from, BatchRename::newName(now, from, item.isDir(), i)});
    }
    m_plan = BatchRename::plan(m_entries, m_existing);

    const KColorScheme scheme(QPalette::Active, KColorScheme::View);
    int changes = 0;
    int problems = 0;
    for (int i = 0; i < m_entries.size(); ++i) {
        QString problem;
        switch (m_plan.problems.at(i)) {
        case BatchRename::Problem::None:
            ++changes;
            break;
        case BatchRename::Problem::Unchanged:
            break;
        case BatchRename::Problem::Invalid:
            problem = i18nc("@info", "Not a possible name");
            break;
        case BatchRename::Problem::Twice:
            problem = i18nc("@info", "Two items get this name");
            break;
        case BatchRename::Problem::Exists:
            problem = i18nc("@info", "Name is taken");
            break;
        case BatchRename::Problem::Circle:
            problem = i18nc("@info", "Would swap names");
            break;
        }
        problems += !problem.isEmpty();
        QTreeWidgetItem *row = m_preview->topLevelItem(i);
        const bool same = m_entries.at(i).to == m_entries.at(i).from;
        row->setText(1, m_entries.at(i).to);
        row->setText(2, problem);
        row->setForeground(1,
                           !problem.isEmpty() ? scheme.foreground(KColorScheme::NegativeText)
                               : same         ? scheme.foreground(KColorScheme::InactiveText)
                                              : scheme.foreground(KColorScheme::PositiveText));
        row->setForeground(2, scheme.foreground(KColorScheme::NegativeText));
    }

    QString status = i18ncp("@info", "%1 item will be renamed", "%1 items will be renamed", changes);
    if (now.regex && !QRegularExpression(now.search).isValid()) {
        status = i18nc("@info", "Not a valid regular expression: %1", QRegularExpression(now.search).errorString());
        m_plan.possible = false;
    } else if (problems > 0) {
        status = i18ncp("@info", "%1 problem to solve", "%1 problems to solve", problems);
    }
    m_status->setText(status);
    m_rename->setEnabled(m_plan.possible && m_listed);
}

void BatchRenameDialog::start()
{
    if (!m_rename->isEnabled()) {
        return;
    }
    QList<QUrl> urls;
    QStringList names; // what the job is told for each, in the same order
#if KIO_VERSION >= QT_VERSION_CHECK(6, 31, 0)
    KFileItemList whole;
#endif
    for (const int i : std::as_const(m_plan.order)) {
        const KFileItem &item = m_items.at(i);
        urls.append(item.url());
        const QString &to = m_entries.at(i).to;
#if KIO_VERSION >= QT_VERSION_CHECK(6, 31, 0)
        // The job keeps the extension of a file and asks only for the rest. Told that every item
        // is a folder, which has none, it asks for the whole name.
        KIO::UDSEntry entry;
        entry.fastInsert(KIO::UDSEntry::UDS_NAME, m_entries.at(i).from);
        entry.fastInsert(KIO::UDSEntry::UDS_FILE_TYPE, S_IFDIR);
        whole.append(KFileItem(entry, item.url()));
        names.append(to);
#else
        const qsizetype extension = m_entries.at(i).from.size() - m_entries.at(i).from.lastIndexOf(QLatin1Char('.'));
        names.append(item.isDir() || !m_entries.at(i).from.contains(QLatin1Char('.')) ? to : to.chopped(extension));
#endif
    }
    const auto next = [names, at = 0](QStringView) mutable {
        return names.value(at++);
    };
#if KIO_VERSION >= QT_VERSION_CHECK(6, 31, 0)
    KIO::BatchRenameJob *job = KIO::batchRenameWithFunction(whole, next);
#else
    KIO::BatchRenameJob *job = KIO::batchRenameWithFunction(urls, next);
#endif
    KJobWidgets::setWindow(job, parentWidget());
    KIO::FileUndoManager::self()->recordJob(KIO::FileUndoManager::BatchRename, urls, QUrl(), job);

    auto from = std::make_shared<QList<QUrl>>();
    auto to = std::make_shared<QList<QUrl>>();
    connect(job, &KIO::BatchRenameJob::fileRenamed, job, [from, to](const QUrl &old, const QUrl &now) {
        from->append(old);
        to->append(now);
    });
    // The dialog closes now; the view and the log hear of the result through it
    QPointer<BatchRenameDialog> self(this);
    setAttribute(Qt::WA_DeleteOnClose, false);
    connect(job, &KJob::result, this, [this, job, from, to] {
        if (!from->isEmpty()) {
            Q_EMIT renamed(*from, *to);
        }
        if (job->error() && job->error() != KIO::ERR_USER_CANCELED) {
            KMessageBox::error(parentWidget(), job->errorString());
        }
        deleteLater();
    });
    accept();
}
