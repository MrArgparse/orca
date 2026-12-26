/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "batchrenamedialog.h"

#include <KColorScheme>
#include <KConfigGroup>
#include <KIO/BatchRenameJob>
#include <KIO/FileUndoManager>
#include <KJobWidgets>
#include <KLocalizedString>
#include <KMessageBox>
#include <KSharedConfig>
#include <kio_version.h>

#include <QApplication>
#include <QCheckBox>
#include <QCollator>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMimeDatabase>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QThread>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <sys/stat.h>

namespace BatchRenameUndo
{
namespace
{
QSet<quint64> dependent; // the commands which can't be redone
QList<bool> undone; // for what was undone here, the next to be redone last
}

static void watch()
{
    static bool watching = false;
    if (std::exchange(watching, true)) {
        return;
    }
    auto manager = KIO::FileUndoManager::self();
    // Anything new, or nothing left to redo, and KDE's list of what to redo is gone
    QObject::connect(manager, &KIO::FileUndoManager::jobRecordingFinished, manager, [] {
        undone.clear();
    });
    QObject::connect(manager, &KIO::FileUndoManager::redoAvailable, manager, [](bool available) {
        if (!available) {
            undone.clear();
        }
    });
}

void record(const QList<QUrl> &from, const QList<QUrl> &to)
{
    watch();
    const QSet<QUrl> old(from.begin(), from.end());
    bool depends = false;
    for (int i = 0; i < from.size(); ++i) {
        if (from.at(i) == to.at(i)) {
            continue;
        }
        depends = depends || old.contains(to.at(i));
        for (QUrl up = KIO::upUrl(from.at(i)); up != KIO::upUrl(up); up = KIO::upUrl(up)) {
            depends = depends || old.contains(up.adjusted(QUrl::StripTrailingSlash));
        }
    }
    // A job with nothing to do, to tell KDE what was done in the order Undo needs
    const auto nothing = [](QStringView) {
        return QString();
    };
#if KIO_VERSION >= QT_VERSION_CHECK(6, 31, 0)
    KIO::BatchRenameJob *note = KIO::batchRenameWithFunction(KFileItemList(), nothing, KIO::HideProgressInfo);
#else
    KIO::BatchRenameJob *note = KIO::batchRenameWithFunction(QList<QUrl>(), nothing, KIO::HideProgressInfo);
#endif
    KIO::FileUndoManager::self()->recordJob(KIO::FileUndoManager::BatchRename, from, QUrl(), note);
    if (depends) {
        QObject::connect(note, &KJob::result, KIO::FileUndoManager::self(), [] {
            // after KDE has taken the command in
            QMetaObject::invokeMethod(
                KIO::FileUndoManager::self(),
                [] {
                    dependent.insert(KIO::FileUndoManager::self()->currentCommandSerialNumber());
                },
                Qt::QueuedConnection);
        });
    }
    for (int i = from.size() - 1; i >= 0; --i) {
        if (from.at(i) != to.at(i)) {
            Q_EMIT note->fileRenamed(from.at(i), to.at(i));
        }
    }
}

void undoing()
{
    watch();
    if (KIO::FileUndoManager::self()->isUndoAvailable()) {
        undone.append(dependent.contains(KIO::FileUndoManager::self()->currentCommandSerialNumber()));
    }
}

void redoing()
{
    if (!undone.isEmpty()) {
        undone.removeLast();
    }
}

bool refusesRedo()
{
    return !undone.isEmpty() && undone.constLast();
}
}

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

QString folderOf(const QUrl &url)
{
    return url.adjusted(QUrl::RemoveFilename | QUrl::StripTrailingSlash).toString();
}

KConfigGroup savedEntries()
{
    return KSharedConfig::openStateConfig()->group(QStringLiteral("BatchRename"));
}
}

BatchRenameDialog::BatchRenameDialog(const KFileItemList &items, QWidget *parent, bool hidden)
    : QDialog(parent)
    , m_items(items)
    , m_hidden(hidden)
{
    setWindowTitle(i18ncp("@title:window", "Rename %1 Item", "Rename %1 Items", items.count()));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(860, 700);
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
    m_scope = combo({i18nc("@item:inlistbox", "Filename only"), i18nc("@item:inlistbox", "Filename + extension"), i18nc("@item:inlistbox", "Extension only")});
    m_scope->setItemData(0, int(BatchRename::Scope::Name));
    m_scope->setItemData(1, int(BatchRename::Scope::Both));
    m_scope->setItemData(2, int(BatchRename::Scope::Extension));
    left->addRow(i18nc("@label:textbox", "Search for:"), m_search);
    left->addRow(i18nc("@label:textbox", "Replace with:"), m_replacement);
    left->addRow(QString(), m_regex);
    left->addRow(QString(), m_matchCase);
    left->addRow(QString(), m_allMatches);
    left->addRow(i18nc("@label:listbox", "Apply to:"), m_scope);
    m_inside = new QCheckBox(i18nc("@option:check", "Include what’s inside folders"), this);
    m_inside->setEnabled(std::any_of(items.begin(), items.end(), [](const KFileItem &item) {
        return item.isDir() && !item.isLink() && !item.localPath().isEmpty();
    }));
    left->addRow(QString(), m_inside);

    m_newName = edit(i18nc("@info:placeholder", "Keep each name"));
    m_prefix = edit();
    m_suffix = edit();
    m_case = combo({i18nc("@item:inlistbox", "Keep"),
                    i18nc("@item:inlistbox", "lowercase"),
                    i18nc("@item:inlistbox", "UPPERCASE"),
                    i18nc("@item:inlistbox", "First letter capital"),
                    i18nc("@item:inlistbox", "Title Case")});
    right->addRow(i18nc("@label:textbox", "New name:"), m_newName);
    right->addRow(i18nc("@label:textbox", "Prefix:"), m_prefix);
    right->addRow(i18nc("@label:textbox", "Suffix:"), m_suffix);
    right->addRow(i18nc("@label:listbox", "Text formatting:"), m_case);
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
    m_preview->setHeaderLabels({i18nc("@title:column", "Name"), i18nc("@title:column", "New Name"), i18nc("@title:column", "Conflict")});
    m_preview->setUniformRowHeights(true);
    m_preview->setSelectionMode(QAbstractItemView::NoSelection);
    m_preview->setAlternatingRowColors(true);
    m_preview->setItemDelegate(new ColumnLineDelegate(m_preview));
    m_preview->header()->setStretchLastSection(false);
    m_preview->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_preview->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_preview->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(m_preview, 1);

    auto bottom = new QHBoxLayout;
    layout->addLayout(bottom);
    m_remember = new QCheckBox(i18nc("@option:check", "Remember my entries"), this);
    bottom->addWidget(m_remember);
    bottom->addSpacing(16);
    m_status = new QLabel(this);
    bottom->addWidget(m_status, 1);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_rename = buttons->addButton(i18nc("@action:button", "Rename"), QDialogButtonBox::AcceptRole);
    m_rename->setIcon(QIcon::fromTheme(QStringLiteral("edit-rename")));
    m_rename->setDefault(true);
    bottom->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &BatchRenameDialog::start);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    remembered();
#if KIO_VERSION < QT_VERSION_CHECK(6, 31, 0)
    // KDE's job can't change extensions before this version
    m_scope->setCurrentIndex(0);
    m_scope->setEnabled(false);
#endif

    connect(m_inside, &QCheckBox::toggled, this, &BatchRenameDialog::scan);
    connect(m_preview, &QTreeWidget::itemChanged, this, &BatchRenameDialog::preview);
    // Unticking it forgets, also when nothing is renamed
    connect(this, &QDialog::finished, this, [this] {
        if (!m_remember->isChecked()) {
            savedEntries().deleteGroup();
        }
    });

    fill(Scan()); // the items themselves show at once
    scan();
    m_search->setFocus();
    m_search->selectAll();
}

BatchRenameDialog::~BatchRenameDialog()
{
    if (m_stop) {
        *m_stop = true;
    }
}

void BatchRenameDialog::scan()
{
    if (m_stop) {
        *m_stop = true;
    }
    m_stop = std::make_shared<std::atomic_bool>(false);
    m_listed = false;
    m_rename->setEnabled(false);

    // Only plain values go to the thread: a share which hangs must not freeze the window
    struct Start {
        QString folder; // as the rows will name it
        QString path; // of the folder which holds the item
        QString inside; // of the item, when its contents are wanted
    };
    QList<Start> starts;
    for (const KFileItem &item : m_items) {
        const QString path = item.localPath();
        Start start;
        if (!path.isEmpty()) {
            start.folder = folderOf(item);
            start.path = path.left(path.lastIndexOf(QLatin1Char('/')) + 1);
            if (m_inside->isChecked() && item.isDir() && !item.isLink()) {
                start.inside = path;
            }
        }
        starts.append(start);
    }

    auto found = std::make_shared<Scan>();
    auto stop = m_stop;
    const bool hidden = m_hidden;
    QThread *thread = QThread::create([starts, found, stop, hidden] {
        QSet<QString> listed;
        const auto names = [&](const QString &folder, const QString &path) {
            if (listed.contains(folder)) {
                return;
            }
            listed.insert(folder);
            const QStringList there = QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
            for (const QString &name : there) {
                found->existing.insert(folder + QLatin1Char('/') + name);
            }
        };
        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        int count = starts.size();
        const std::function<QList<Found>(const QString &)> walk = [&](const QString &path) {
            QList<Found> result;
            if (*stop || found->tooMany) {
                return result;
            }
            const QString folder = QUrl::fromLocalFile(path).toString();
            names(folder, path);
            QDir::Filters filters = QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot;
            if (hidden) {
                filters |= QDir::Hidden;
            }
            QFileInfoList entries = QDir(path).entryInfoList(filters);
            std::sort(entries.begin(), entries.end(), [&collator](const QFileInfo &a, const QFileInfo &b) {
                if (a.isDir() != b.isDir()) {
                    return a.isDir();
                }
                return collator.compare(a.fileName(), b.fileName()) < 0;
            });
            for (const QFileInfo &entry : std::as_const(entries)) {
                // It holds the folder's own settings under a name which has to stay
                if (entry.fileName() == QLatin1String(".directory")) {
                    continue;
                }
                if (++count > MaximumRows) {
                    found->tooMany = true;
                    break;
                }
                Found one{entry.fileName(), entry.isDir(), {}};
                // A link is renamed itself; what it points to is left alone
                if (entry.isDir() && !entry.isSymLink()) {
                    one.inside = walk(entry.absoluteFilePath());
                }
                result.append(one);
            }
            return result;
        };
        for (int i = 0; i < starts.size(); ++i) {
            const Start &start = starts.at(i);
            if (start.path.isEmpty()) {
                continue;
            }
            names(start.folder, start.path);
            if (!start.inside.isEmpty()) {
                found->inside.insert(i, walk(start.inside));
            }
        }
    });
    QPointer<BatchRenameDialog> self(this);
    connect(thread, &QThread::finished, qApp, [self, found, stop] {
        if (self && !*stop) {
            self->m_existing = found->existing;
            self->m_tooMany = found->tooMany;
            self->m_listed = true;
            self->fill(*found);
        }
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
    preview();
}

void BatchRenameDialog::fill(const Scan &scan)
{
    // What was unticked stays so
    QSet<QUrl> unticked;
    for (const Row &row : std::as_const(m_rows)) {
        if (row.node->checkState(0) == Qt::Unchecked) {
            unticked.insert(row.url);
        }
    }

    const QSignalBlocker blocker(m_preview);
    m_preview->clear();
    m_rows.clear();
    m_preview->setRootIsDecorated(!scan.inside.isEmpty());

    QMimeDatabase mimes;
    QSet<QUrl> shown;
    const auto add = [&](QTreeWidgetItem *parent, const QUrl &url, bool folder, const QString &icon) {
        auto node = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_preview);
        node->setText(0, url.fileName());
        node->setIcon(0, QIcon::fromTheme(icon, QIcon::fromTheme(folder ? QStringLiteral("folder") : QStringLiteral("unknown"))));
        node->setCheckState(0, unticked.contains(url) ? Qt::Unchecked : Qt::Checked);
        m_rows.append({url, folder, node});
        shown.insert(url);
        return node;
    };
    const std::function<void(QTreeWidgetItem *, const QString &, const QList<Found> &)> addInside =
        [&](QTreeWidgetItem *parent, const QString &path, const QList<Found> &inside) {
            for (const Found &one : inside) {
                const QString childPath = path + QLatin1Char('/') + one.name;
                const QUrl url = QUrl::fromLocalFile(childPath);
                if (shown.contains(url)) {
                    continue;
                }
                const QString icon = one.folder ? QStringLiteral("folder") : mimes.mimeTypeForFile(one.name, QMimeDatabase::MatchExtension).iconName();
                addInside(add(parent, url, one.folder, icon), childPath, one.inside);
            }
        };
    for (int i = 0; i < m_items.count(); ++i) {
        const KFileItem &item = m_items.at(i);
        if (shown.contains(item.url())) {
            continue; // selected, and already shown inside a selected folder
        }
        QTreeWidgetItem *node = add(nullptr, item.url(), item.isDir(), item.iconName());
        addInside(node, item.localPath(), scan.inside.value(i));
    }
    m_preview->expandAll();
    preview();
}

void BatchRenameDialog::remembered()
{
    const KConfigGroup group = savedEntries();
    if (!group.readEntry("Remember", false)) {
        return;
    }
    m_remember->setChecked(true);
    m_search->setText(group.readEntry("Search", QString()));
    m_replacement->setText(group.readEntry("Replace", QString()));
    m_newName->setText(group.readEntry("NewName", QString()));
    m_prefix->setText(group.readEntry("Prefix", QString()));
    m_suffix->setText(group.readEntry("Suffix", QString()));
    m_regex->setChecked(group.readEntry("Regex", false));
    m_matchCase->setChecked(group.readEntry("MatchCase", false));
    m_allMatches->setChecked(group.readEntry("EveryMatch", true));
    m_scope->setCurrentIndex(qMax(0, m_scope->findData(group.readEntry("ApplyTo", 0))));
    m_case->setCurrentIndex(qBound(0, group.readEntry("Formatting", 0), m_case->count() - 1));
    m_number->setChecked(group.readEntry("Number", false));
    m_numberPlace->setCurrentIndex(group.readEntry("NumberInFront", false) ? 1 : 0);
    m_start->setValue(group.readEntry("Start", 1));
    m_step->setValue(group.readEntry("Step", 1));
    m_digits->setValue(group.readEntry("Digits", m_digits->value()));
    m_inside->setChecked(m_inside->isEnabled() && group.readEntry("Inside", false));
}

void BatchRenameDialog::remember()
{
    KConfigGroup group = savedEntries();
    if (!m_remember->isChecked()) {
        group.deleteGroup();
    } else {
        group.writeEntry("Remember", true);
        group.writeEntry("Search", m_search->text());
        group.writeEntry("Replace", m_replacement->text());
        group.writeEntry("NewName", m_newName->text());
        group.writeEntry("Prefix", m_prefix->text());
        group.writeEntry("Suffix", m_suffix->text());
        group.writeEntry("Regex", m_regex->isChecked());
        group.writeEntry("MatchCase", m_matchCase->isChecked());
        group.writeEntry("EveryMatch", m_allMatches->isChecked());
        group.writeEntry("ApplyTo", m_scope->currentData().toInt());
        group.writeEntry("Formatting", m_case->currentIndex());
        group.writeEntry("Number", m_number->isChecked());
        group.writeEntry("NumberInFront", m_numberPlace->currentIndex() == 1);
        group.writeEntry("Start", m_start->value());
        group.writeEntry("Step", m_step->value());
        group.writeEntry("Digits", m_digits->value());
        if (m_inside->isEnabled()) {
            group.writeEntry("Inside", m_inside->isChecked());
        }
    }
    group.sync();
}

BatchRename::Rules BatchRenameDialog::rules() const
{
    BatchRename::Rules r;
    r.scope = static_cast<BatchRename::Scope>(m_scope->currentData().toInt());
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
    int number = 0; // unticked ones take no number
    for (const Row &row : std::as_const(m_rows)) {
        const QString from = row.url.fileName();
        const bool ticked = row.node->checkState(0) == Qt::Checked;
        m_entries.append({folderOf(row.url), from, ticked ? BatchRename::newName(now, from, row.folder, number++) : from});
    }
    m_plan = BatchRename::plan(m_entries, m_existing);

    const KColorScheme scheme(QPalette::Active, KColorScheme::View);
    int changes = 0;
    int problems = 0;
    const QSignalBlocker blocker(m_preview);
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
        QTreeWidgetItem *row = m_rows.at(i).node;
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
        status = i18ncp("@info", "%1 conflict to solve", "%1 conflicts to solve", problems);
    }
    if (m_tooMany) {
        status = i18nc("@info", "More than %1 items: rename fewer at a time", MaximumRows);
        m_plan.possible = false;
    } else if (!m_listed) {
        status = i18nc("@info", "Reading folders…");
    }
    m_status->setText(status);
    m_rename->setEnabled(m_plan.possible && m_listed);
}

void BatchRenameDialog::start()
{
    if (!m_rename->isEnabled()) {
        return;
    }
    remember();
    // What is inside a folder goes before the folder, while its path still holds
    QList<int> order = m_plan.order;
    std::stable_sort(order.begin(), order.end(), [this](int a, int b) {
        return m_rows.at(a).url.path().count(QLatin1Char('/')) > m_rows.at(b).url.path().count(QLatin1Char('/'));
    });
    QList<QUrl> urls;
    QStringList names; // what the job is told for each, in the same order
#if KIO_VERSION >= QT_VERSION_CHECK(6, 31, 0)
    KFileItemList whole;
#endif
    for (const int i : std::as_const(order)) {
        const Row &row = m_rows.at(i);
        urls.append(row.url);
        const QString &to = m_entries.at(i).to;
#if KIO_VERSION >= QT_VERSION_CHECK(6, 31, 0)
        // The job keeps the extension of a file and asks only for the rest. Told that every item
        // is a folder, which has none, it asks for the whole name.
        KIO::UDSEntry entry;
        entry.fastInsert(KIO::UDSEntry::UDS_NAME, m_entries.at(i).from);
        entry.fastInsert(KIO::UDSEntry::UDS_FILE_TYPE, S_IFDIR);
        whole.append(KFileItem(entry, row.url));
        names.append(to);
#else
        const qsizetype extension = m_entries.at(i).from.size() - m_entries.at(i).from.lastIndexOf(QLatin1Char('.'));
        names.append(row.folder || !m_entries.at(i).from.contains(QLatin1Char('.')) ? to : to.chopped(extension));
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
            // also what was done before something failed
            BatchRenameUndo::record(*from, *to);
            Q_EMIT renamed(*from, *to);
        }
        if (job->error() && job->error() != KIO::ERR_USER_CANCELED) {
            KMessageBox::error(parentWidget(), job->errorString());
        }
        deleteLater();
    });
    accept();
}
