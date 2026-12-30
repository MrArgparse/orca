/* Local addition: separate tabs for each pane, horizontal or vertical. */
#pragma once

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QUrl>
#include <functional>
#include <memory>

class QAction;
class QBoxLayout;
class QJsonObject;
class QLabel;
class QLineEdit;
class QListWidget;
class QMargins;
class QSettings;
class QTabBar;
class QToolButton;
class QWidget;

class ViewTabs : public QObject
{
public:
    /** Panes have fixed places: 0 top left, 1 top right, 2 bottom left, 3 bottom right.
     *  Each is a "side" here, with tabs of its own. */
    static constexpr int SideCount = 4;

    /** What the tabs need from the window. */
    struct Host {
        std::function<QWidget *(int side)> view; // nullptr if that view doesn't exist
        std::function<int(int side)> otherSide; // where "to the other panel" goes
        std::function<int(QWidget *view)> topHeight; // room the view needs above its tabs
        std::function<QUrl(QWidget *view)> url;
        std::function<void(QWidget *view, const QUrl &url)> setUrl;
        /** Calls \a then once the view has finished loading the folder it is
         * going to. */
        std::function<void(QWidget *view, std::function<void()> then)>
            whenLoaded;
        /** Shows \a kept (or a new page for \a url) in the view and returns what it showed
         *  until now, still loaded. Optional: without it, switching tabs uses setUrl. */
        std::function<QWidget *(QWidget *view, QWidget *kept, const QUrl &url)> show;
        std::function<void(QWidget *kept)> discard;
        std::function<void(QWidget *view)> openSearch;
        std::function<QIcon(const QUrl &url)> icon;
        std::function<int()> activeSide;
        std::function<void()> split;
        std::function<void(int side)> closeSide; // end the split by closing this side
        std::function<void(QWidget *view)> activate; // make this the active side
        std::function<int()> headerHeight;
        std::function<bool()> searchBox; // above the vertical tabs
        std::function<bool()> panelHeaders; // as on the other side panels
        std::function<bool(int side)>
            columnLocked; // the width cannot be dragged then
        std::function<void(int side)> unlockColumn;
        std::function<QList<QAction *>(int side)>
            columnActions; // lock and reset, for its menus
        std::function<QUrl(QWidget *view)> newTabUrl; // for the + button
        std::function<bool()> duplicateOnDoubleClick;
        std::function<qreal()> frameContrast; // how strong the theme draws its lines
        // Dolphin's own tab settings
        std::function<bool()> alwaysShow;
        std::function<bool()> closeButtons;
        std::function<bool()> openAfterLast;
        std::function<int()> tabStyle; // 0 adapts to the name, 1 spans the width, 2 fixed
    };

    ViewTabs(const Host &host, QAction *verticalAction, QAction *leftAction, QAction *rightAction, QObject *parent);
    ~ViewTabs() override;

    void addTab(const QUrl &url, bool activate); // in the active view
    void adoptTab(const QUrl &url); // keep a folder as a background tab, unless it has one already
    bool closeActiveTab(); // false if the active view has only one tab left
    void reopenClosedTab();
    bool hasClosedTab() const;
    /** The names of the tabs closed in the pane showing @p view, the latest first. */
    QStringList closedTabs(const QWidget *view) const;
    /** Opens one of them again, by its place in closedTabs(). */
    void reopenClosedTab(const QWidget *view, int index);
    void refresh();
    /** The tab sidebars which are on screen, with the side of each. */
    QList<std::pair<int, QWidget *>> columns() const;
    void setColumnWidth(int side, int width);
    /** All of them at @p width. */
    void resetWidths(int width);
    /** The tabs of the panes which are there, for a saved layout. */
    QByteArray layoutTabs() const;
    /** Replaces the tabs with those of a layout; its panes have to be in place. */
    void setLayoutTabs(const QByteArray &tabs);
    /** Moves the tabs of all panes to the one at @p side. The others are left without any,
     *  and are to be closed right away. */
    void gather(int side);

private:
    struct Tab {
        int id = 0;
        QUrl url;
        QString name;
        QString color;
        bool pinned = false;
        bool locked = false;
        qint64 accessed = 0; // when the tab was last used
        QUrl back{}; // the folder its search was started from
        bool keepsSearch = false; // locked while it showed search results, which closing the search box then leaves
    };
    struct Side {
        QList<Tab> tabs;
        QList<Tab> closed;
        QSet<int> selected; // ids picked with Ctrl or Shift
        int anchor = 0; // id a Shift range starts from
        int current = 0;
        int width = 200;
        int widthAtPress = 200;
        QUrl seen;
        QPointer<QWidget> host;
        QPointer<QWidget> panel;
        QPointer<QLabel> header;
        QPointer<QLineEdit> search;
        QString filter; // what is typed there
        QPointer<QListWidget> list;
        QPointer<QTabBar> bar;
        QPointer<QToolButton> plus;
        QPointer<QWidget> handle;
        QPointer<QWidget> frame; // outlines this side while it is the active one of a split
        bool vertical = false;
        QString drawn;
    };

    void update(int side);
    void build(int side);
    void place(int side);
    void draw(int side);
    void applyFilter(int side);
    bool isShown(int side, int index) const; // not filtered out
    void setFilter(int side, const QString &text);
    void frameActiveSide();
    void followPanes(); // tabs stay with their pane when it moves
    void setTabMargins(QWidget *view, const QMargins &margins) const;
    bool isSplit() const;
    bool canClose(int side) const; // also the only tab of a split: that closes its side
    void later();
    void showCurrent(int side, int leavingId); // bring the current tab's folder into the view
    void discardClosed(); // drop what was kept for tabs that are gone
    void load();
    void save();

    void activate(int side, int index);
    void insert(int side, int index, Tab tab, bool activate);
    void close(int side, int index);
    void setPinned(int side, int index, bool pinned);
    void reorder(int side, const QList<int> &ids);
    void toOther(int side, const QList<int> &ids, bool keep); // move, or duplicate if keep
    void sort(int side, const QList<int> &ids, int key); // 0 title, 1 file path, 2 access time, 3 color
    void detach(int side, const QList<int> &ids);
    void closeTabs(int side, const QList<int> &ids);
    void select(int side, int index, Qt::KeyboardModifiers modifiers);
    void selectAll(int side);
    void clearSelection(int side);
    void activateSide(int side);
    int closeButtonAt(int side, const QPoint &pos) const; // tab index, or -1
    static QJsonObject toJson(const Tab &tab);
    Tab fromJson(const QJsonObject &object);
    void duplicate(int side, int id); // next to the original, and switches to it
    void showMenu(int side, int index, const QPoint &globalPos);
    int indexOfId(int side, int id) const;
    QString title(const Tab &tab) const;

    bool eventFilter(QObject *watched, QEvent *event) override;

    Host m_host;
    QPointer<QAction> m_vertical;
    QPointer<QAction> m_left;
    QPointer<QAction> m_right;
    std::unique_ptr<QSettings> m_settings;
    Side m_side[SideCount];
    QHash<int, QPointer<QWidget>> m_kept; // tab id -> its loaded view, while another tab shows
    QByteArray m_detached; // tabs handed to a detached window
    bool m_onRight = false;
    bool m_persist = true;
    bool m_started = false; // the panes the window opened with have their tabs
    bool m_updatePending = false;
    int m_nextId = 1;
    int m_pressedClose = 0; // id of the tab whose close button is held down
    bool m_swallowRelease = false; // the press was handled here
};
