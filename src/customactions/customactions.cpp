/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "customactions.h"

#include "customactionsdialog.h"
#include "dolphinmainwindow.h"
#include "dolphinpanebar.h"
#include "dolphintabpage.h"
#include "dolphintabwidget.h"
#include "dolphinviewcontainer.h"
#include "views/dolphinview.h"
#include "views/tooltips/infotip.h"

#include <KActionCollection>
#include <KApplicationTrader>
#include <KConfigGroup>
#include <KLocalizedString>
#include <KService>
#include <KSharedConfig>
#include <KShell>
#include <KTerminalLauncherJob>
#include <KToolBar>
#include <KXMLGUIFactory>

#include <QAction>
#include <QDir>
#include <QMenu>
#include <QMenuBar>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>

#include <sys/mman.h>
#include <unistd.h>

namespace
{
KConfigGroup settingsGroup()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("CustomActions"));
}

QString pathOf(const QUrl &url)
{
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}
}

bool CustomAction::appliesTo(const KFileItemList &items) const
{
    if (appears == Always) {
        return true;
    }
    if (items.isEmpty()) {
        return false;
    }
    const QStringList suffixes = extensions.toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const KFileItem &item : items) {
        bool fits = true;
        switch (appears) {
        case Selection:
        case Always:
        case AppearsCount:
            break;
        case Files:
            fits = !item.isDir();
            break;
        case Folders:
            fits = item.isDir();
            break;
        case Extensions: {
            const QString name = item.name().toLower();
            fits = !item.isDir() && std::any_of(suffixes.begin(), suffixes.end(), [&name](QString suffix) {
                // "cr2", ".cr2" and "*.cr2" all mean the same
                while (suffix.startsWith(QLatin1Char('*')) || suffix.startsWith(QLatin1Char('.'))) {
                    suffix.remove(0, 1);
                }
                return !suffix.isEmpty() && name.endsWith(QLatin1Char('.') + suffix);
            });
            break;
        }
        default:
            fits = !item.isDir() && InfoTip::kindOf(item) == InfoTip::Kind(InfoTip::Videos + (appears - Videos));
        }
        if (!fits) {
            return false;
        }
    }
    return true;
}

QList<CustomAction> CustomAction::samples()
{
    CustomAction editor;
    editor.id = QStringLiteral("editor");
    editor.name = i18nc("@action", "Open with Editor");
    editor.icon = QStringLiteral("accessories-text-editor");
    editor.script = QStringLiteral("# $ORCA_EDITOR is the .desktop file of your default text editor\ngio launch \"$ORCA_EDITOR\" \"$@\"\n");
    editor.appears = Files;

    CustomAction checksum;
    checksum.id = QStringLiteral("sha256");
    checksum.name = i18nc("@action", "Checksum (SHA-256)");
    checksum.icon = QStringLiteral("document-edit-verify");
    checksum.script = QStringLiteral("sha256sum -- \"$@\"\n");
    checksum.appears = Files;
    checksum.run = NewTerminal;

    CustomAction sheet;
    sheet.id = QStringLiteral("contactsheet");
    sheet.name = i18nc("@action", "Make contact sheet");
    sheet.icon = QStringLiteral("view-preview");
    sheet.script = QStringLiteral(
        "for f in \"$@\"; do\n"
        "    ffmpeg -nostdin -n -i \"$f\" -vf fps=1/60,scale=320:-1,tile=4x4 \\\n"
        "        -frames:v 1 \"${f%.*}.jpg\"\n"
        "done\n");
    sheet.appears = Videos;

    return {sheet, checksum, editor};
}

QList<CustomAction> CustomAction::load()
{
    KConfigGroup config = settingsGroup();
    if (!config.hasKey("Order")) {
        return samples();
    }
    QList<CustomAction> actions;
    const QStringList order = config.readEntry("Order", QStringList());
    for (const QString &id : order) {
        const KConfigGroup group = config.group(id);
        CustomAction action;
        action.id = id;
        action.name = group.readEntry("Name", QString());
        action.icon = group.readEntry("Icon", QString());
        action.script = group.readEntry("Script", QString());
        action.menu = group.readEntry("Menu", true);
        action.toolbar = group.readEntry("Toolbar", false);
        action.menuListed = action.menu || group.readEntry("MenuListed", false);
        action.toolbarListed = action.toolbar || group.readEntry("ToolbarListed", false);
        action.appears = Appears(qBound(0, group.readEntry("Appears", 0), AppearsCount - 1));
        action.extensions = group.readEntry("Extensions", QString());
        action.run = Run(qBound(0, group.readEntry("Run", 0), RunCount - 1));
        action.shortcut = QKeySequence(group.readEntry("Shortcut", QString()), QKeySequence::PortableText);
        actions.append(action);
    }
    return actions;
}

void CustomAction::store(const QList<CustomAction> &actions)
{
    KConfigGroup config = settingsGroup();
    const auto flags = KConfig::Persistent | KConfig::Notify;
    const QStringList old = config.groupList();
    for (const QString &id : old) {
        config.group(id).deleteGroup(flags);
    }
    QStringList order;
    for (const CustomAction &action : actions) {
        order.append(action.id);
        KConfigGroup group = config.group(action.id);
        group.writeEntry("Name", action.name, flags);
        group.writeEntry("Icon", action.icon, flags);
        group.writeEntry("Script", action.script, flags);
        group.writeEntry("Menu", action.menu, flags);
        group.writeEntry("Toolbar", action.toolbar, flags);
        group.writeEntry("MenuListed", action.menu || action.menuListed, flags);
        group.writeEntry("ToolbarListed", action.toolbar || action.toolbarListed, flags);
        group.writeEntry("Appears", int(action.appears), flags);
        group.writeEntry("Extensions", action.extensions, flags);
        group.writeEntry("Run", int(action.run), flags);
        group.writeEntry("Shortcut", action.shortcut.toString(QKeySequence::PortableText), flags);
    }
    config.writeEntry("Order", order, flags);
    config.sync();
}

CustomActions::CustomActions(DolphinMainWindow *window)
    : QObject(window)
    , m_window(window)
{
    m_configure = window->actionCollection()->addAction(QStringLiteral("configure_custom_actions"));
    m_configure->setText(i18nc("@action:inmenu", "Configure Custom Actions…"));
    m_configure->setIcon(QIcon::fromTheme(QStringLiteral("system-run")));
    connect(m_configure, &QAction::triggered, this, &CustomActions::showDialog);

    // Other windows are other processes; this is how they hear of a change
    m_watcher = KConfigWatcher::create(KSharedConfig::openConfig());
    connect(m_watcher.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == QLatin1String("CustomActions") || group.parent().name() == QLatin1String("CustomActions")) {
            if (CustomAction::load() != m_actions) {
                reload();
                placeOnToolbar();
            }
        }
    });
}

void CustomActions::reload()
{
    for (QAction *action : std::as_const(m_windowActions)) {
        if (!action->objectName().isEmpty()) {
            m_window->actionCollection()->takeAction(action);
        }
        delete action;
    }
    m_windowActions.clear();
    m_actions = CustomAction::load();
    for (const CustomAction &action : std::as_const(m_actions)) {
        auto windowAction = new QAction(QIcon::fromTheme(action.icon, QIcon::fromTheme(QStringLiteral("system-run"))), action.name, this);
        connect(windowAction, &QAction::triggered, this, [this, action] {
            const KFileItemList items = selection();
            if (action.appliesTo(items)) {
                run(action, items);
            }
        });
        if (action.toolbarListed) {
            // Known by name, so that the toolbar settings can list and place it
            m_window->actionCollection()->addAction(action.actionName(), windowAction);
            KActionCollection::setShortcutsConfigurable(windowAction, false); // the custom actions window has it
        }
        windowAction->setShortcut(action.shortcut);
        m_window->addAction(windowAction);
        m_windowActions.append(windowAction);
    }
    updateState();
}

void CustomActions::placeOnToolbar(const QStringList &order) {
  QStringList wanted;
  for (const CustomAction &action : std::as_const(m_actions)) {
    if (action.toolbar) {
      wanted.append(action.actionName());
    }
  }
  KSharedConfig::openStateConfig()
      ->reparseConfiguration(); // another window may have placed them
  KConfigGroup state =
      KSharedConfig::openStateConfig()->group(QStringLiteral("Toolbar"));
  const QStringList placed = state.readEntry("CustomPlaced", QStringList());
  QStringList add;
  QStringList remove;
  for (const QString &name : std::as_const(wanted)) {
    if (!placed.contains(name)) {
      add.append(name);
    }
  }
  for (const QString &name : placed) {
    if (!wanted.contains(name)) {
      remove.append(name);
    }
  }
  const bool changed = !add.isEmpty() || !remove.isEmpty();
  if (changed) {
    state.writeEntry("CustomPlaced", wanted);
    state.sync();
  }
  // The toolbar is built again also when only the actions themselves were
  // replaced
  if (changed || !wanted.isEmpty() || !m_onToolbar.isEmpty()) {
    m_window->updateToolbarActions(add, remove, order);
  }
  m_onToolbar = wanted;
  plug();
}

void CustomActions::followToolbars()
{
    QStringList there = DolphinPaneBar::items();
    const QList<QAction *> mainActions = m_window->toolBar()->actions();
    for (const QAction *action : mainActions) {
        there.append(action->objectName());
    }
    QList<CustomAction> actions = CustomAction::load();
    QStringList ticked;
    bool changed = false;
    for (CustomAction &action : actions) {
        if (action.toolbarListed) {
            const bool on = there.contains(action.actionName());
            changed = changed || action.toolbar != on;
            action.toolbar = on;
        }
        if (action.toolbar) {
            ticked.append(action.actionName());
        }
    }
    if (!changed) {
        return;
    }
    // What is there now is as it should be: nothing left to add or take away, and nothing to
    // build anew while the toolbar settings may still be open
    KConfigGroup state = KSharedConfig::openStateConfig()->group(QStringLiteral("Toolbar"));
    state.writeEntry("CustomPlaced", ticked);
    state.sync();
    m_actions = actions;
    m_onToolbar = ticked;
    CustomAction::store(actions);
}

void CustomActions::plug()
{
    // In the Settings menu of the menu bar, where the other "Configure" entries are
    if (m_window->factory()) {
        if (auto settings = qobject_cast<QMenu *>(m_window->factory()->container(QStringLiteral("settings"), m_window))) {
            if (!settings->actions().contains(m_configure)) {
                settings->addAction(m_configure);
            }
        }
    }
    updateState();
}

void CustomActions::updateState()
{
    if (m_windowActions.isEmpty()) {
        return;
    }
    const KFileItemList items = selection();
    for (int i = 0; i < m_actions.size(); ++i) {
        m_windowActions.at(i)->setEnabled(m_actions.at(i).appliesTo(items));
    }
}

void CustomActions::addToMenu(QMenu *menu, const KFileItemList &items)
{
    // Asked anew: the context menu settings may have unticked one since the last reload
    QStringList ticked;
    for (const CustomAction &action : CustomAction::load()) {
        if (action.menu) {
            ticked.append(action.id);
        }
    }
    for (int i = 0; i < m_actions.size(); ++i) {
        const CustomAction action = m_actions.at(i);
        // On empty space only the ones made for that
        if (!ticked.contains(action.id) || !action.appliesTo(items)) {
            continue;
        }
        QAction *entry = menu->addAction(m_windowActions.at(i)->icon(), action.name);
        entry->setShortcut(action.shortcut);
        entry->setShortcutContext(Qt::WidgetShortcut); // only shown here
        connect(entry, &QAction::triggered, this, [this, action, items] {
            run(action, items);
        });
    }
}

void CustomActions::showDialog()
{
    auto dialog = new CustomActionsDialog(m_window);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    QStringList before; // ticked for a toolbar
    QStringList orderBefore;
    for (const CustomAction &action : CustomAction::load()) {
      orderBefore.append(action.actionName());
      if (action.toolbar) {
        before.append(action.id);
      }
    }
    connect(dialog, &QDialog::accepted, this, [this, before, orderBefore] {
      // Unticked here: off the pane toolbar too (the main one is seen to below)
      QStringList panes = DolphinPaneBar::items();
      bool removed = false;
      for (const CustomAction &action : CustomAction::load()) {
        if (!action.toolbar && before.contains(action.id)) {
          removed = panes.removeAll(action.actionName()) > 0 || removed;
        }
      }
      QStringList order;
      for (const CustomAction &action : CustomAction::load()) {
        order.append(action.actionName());
      }
      const bool moved = order != orderBefore;
      if (moved) {
        // The buttons of the actions keep their places and take the new order
        // among them
        QList<qsizetype> places;
        QStringList there;
        for (qsizetype i = 0; i < panes.size(); ++i) {
          if (order.contains(panes.at(i))) {
            places.append(i);
            there.append(panes.at(i));
          }
        }
        qsizetype next = 0;
        for (const QString &name : std::as_const(order)) {
          if (there.contains(name)) {
            panes[places.at(next++)] = name;
          }
        }
      }
      if (removed || moved) {
        DolphinPaneBar::setItems(panes);
      }
      reload();
      placeOnToolbar(moved ? order : QStringList());
    });
    dialog->show();
}

KFileItemList CustomActions::selection() const
{
    DolphinViewContainer *container = m_window->activeViewContainer();
    return container ? container->view()->selectedItems() : KFileItemList();
}

void CustomActions::showError(const QString &message)
{
    if (DolphinViewContainer *container = m_window->activeViewContainer()) {
        container->showMessage(message, KMessageWidget::Error);
    }
}

void CustomActions::run(const CustomAction &action, const KFileItemList &items)
{
    DolphinViewContainer *container = m_window->activeViewContainer();
    if (!container) {
        return;
    }
    const QString folder = pathOf(container->view()->url());
    QString otherFolder;
    if (DolphinTabPage *page = m_window->currentTabPage()) {
        if (page->splitViewEnabled() && page->inactiveViewContainer()) {
            otherFolder = pathOf(page->inactiveViewContainer()->view()->url());
        }
    }
    QStringList paths;
    for (const KFileItem &item : items) {
        paths.append(pathOf(item.mostLocalUrl()));
    }
    QString editor;
    if (const KService::Ptr service = KApplicationTrader::preferredService(QStringLiteral("text/plain"))) {
        editor = service->entryPath();
        if (QDir::isRelativePath(editor)) {
            editor = QStandardPaths::locate(QStandardPaths::ApplicationsLocation, editor);
        }
    }
    const QString directory = QDir(folder).exists() ? folder : QDir::homePath();

    if (action.run == CustomAction::Background) {
        auto process = new QProcess; // not a child: what it runs goes on when the window closes
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("ORCA_FOLDER"), folder);
        environment.insert(QStringLiteral("ORCA_OTHER_FOLDER"), otherFolder);
        environment.insert(QStringLiteral("ORCA_EDITOR"), editor);
        process->setProcessEnvironment(environment);
        process->setWorkingDirectory(directory);
        process->setStandardInputFile(QProcess::nullDevice());
        process->setStandardOutputFile(QProcess::nullDevice());
        // Errors go to memory, so nothing is left on disk and nobody has to keep reading
        const int errors = memfd_create("orca-action", MFD_CLOEXEC);
        if (errors >= 0) {
            process->setChildProcessModifier([errors] {
                dup2(errors, STDERR_FILENO);
            });
        }
        connect(process,
                &QProcess::finished,
                process,
                [self = QPointer<CustomActions>(this), process, errors, name = action.name](int code, QProcess::ExitStatus status) {
                    if (self && (code != 0 || status != QProcess::NormalExit)) {
                        QByteArray text(2000, Qt::Uninitialized);
                        const ssize_t length =
                            errors >= 0 ? pread(errors, text.data(), text.size(), qMax<off_t>(0, lseek(errors, 0, SEEK_END) - text.size())) : 0;
                        text.truncate(qMax<ssize_t>(0, length));
                        const QStringList lines = QString::fromUtf8(text).trimmed().split(QLatin1Char('\n'));
                        self->showError(i18nc("@info",
                                              "“%1” failed: %2",
                                              name,
                                              lines.last().isEmpty() ? i18nc("@info", "exit code %1", code)
                                                                     : lines.mid(qMax<qsizetype>(0, lines.size() - 3)).join(QLatin1Char('\n'))));
                    }
                    if (errors >= 0) {
                        close(errors);
                    }
                    process->deleteLater();
                });
        connect(process,
                &QProcess::errorOccurred,
                process,
                [self = QPointer<CustomActions>(this), process, errors, name = action.name](QProcess::ProcessError error) {
                    if (error == QProcess::FailedToStart) {
                        if (self) {
                            self->showError(i18nc("@info", "“%1” failed: %2", name, process->errorString()));
                        }
                        if (errors >= 0) {
                            close(errors);
                        }
                        process->deleteLater();
                    }
                });
        process->start(QStringLiteral("bash"), QStringList{QStringLiteral("-c"), action.script, QStringLiteral("orca")} + paths);
        return;
    }

    // For a terminal everything goes into a file, so no file name is ever typed at a prompt
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + QStringLiteral("/orca-files");
    QDir().mkpath(runtime);
    QTemporaryFile file(runtime + QStringLiteral("/action-XXXXXX.sh"));
    file.setAutoRemove(false);
    if (!file.open()) {
        showError(i18nc("@info", "“%1” failed: %2", action.name, file.errorString()));
        return;
    }
    QStringList quoted;
    for (const QString &path : std::as_const(paths)) {
        quoted.append(KShell::quoteArg(path));
    }
    QString text = QStringLiteral("rm -f -- \"$0\"\n");
    if (action.run == CustomAction::NewTerminal) {
        text += QStringLiteral("trap 'echo; read -r -p \"Press Enter to close. \"' EXIT\n");
    }
    text += QStringLiteral("export ORCA_FOLDER=") + KShell::quoteArg(folder) + QStringLiteral("\nexport ORCA_OTHER_FOLDER=") + KShell::quoteArg(otherFolder)
        + QStringLiteral("\nexport ORCA_EDITOR=") + KShell::quoteArg(editor) + QStringLiteral("\nset -- ") + quoted.join(QLatin1Char(' ')) + QLatin1Char('\n')
        + action.script + QLatin1Char('\n');
    file.write(QFile::encodeName(text));
    file.close();
    const QString command = QStringLiteral("bash ") + KShell::quoteArg(file.fileName());

    if (action.run == CustomAction::TerminalPanel) {
        const QString problem = m_window->runInTerminalPanel(command);
        if (!problem.isEmpty()) {
            QFile::remove(file.fileName());
            showError(i18nc("@info", "“%1” failed: %2", action.name, problem));
        }
        return;
    }
    auto job = new KTerminalLauncherJob(command);
    job->setWorkingDirectory(directory);
    connect(job, &KJob::result, this, [this, job, name = action.name, path = file.fileName()] {
        if (job->error()) {
            QFile::remove(path);
            showError(i18nc("@info", "“%1” failed: %2", name, job->errorString()));
        }
    });
    job->start();
}

#include "moc_customactions.cpp"
