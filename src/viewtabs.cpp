/* Local addition: separate tabs for each split view, horizontal or vertical. */
#include "viewtabs.h"
#include "kitemviews/private/folderlabels.h"
#include "panelheader.h"

#include "search/dolphinquery.h"

#include <KLocalizedString>
#include <QAction>
#include <QBoxLayout>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QEnterEvent>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QSettings>
#include <QStyle>
#include <QStyleOption>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace
{
enum {
    IdRole = Qt::UserRole,
    ColorRole,
    PinnedRole,
    SelectedRole
};
constexpr int CloseSize = 18;
const char DetachedEnv[] = "DOLPHIN_DETACHED_TAB";

QColor mix(const QColor &top, const QColor &bottom, qreal amount)
{
    return QColor::fromRgbF(top.redF() * amount + bottom.redF() * (1 - amount),
                            top.greenF() * amount + bottom.greenF() * (1 - amount),
                            top.blueF() * amount + bottom.blueF() * (1 - amount));
}

// The + of a sidebar. It only draws the sign: hovering and pressing show on the whole
// cell around it, which the sidebar paints.
class CellButton : public QToolButton
{
public:
    explicit CellButton(QWidget *parent)
        : QToolButton(parent)
    {
        setAttribute(Qt::WA_Hover);
    }

protected:
    // The size and shape of a tab, outlined in the accent color like the + beside the tabs
    // across the top
    void paintEvent(QPaintEvent *) override
    {
        const QColor accent = palette().color(QPalette::Active, QPalette::Highlight);
        QColor fill = accent;
        fill.setAlpha(isDown() ? 90 : underMouse() ? 45 : 0);
        const QRectF r = QRectF(rect().adjusted(1, 0, -1, -1)).adjusted(0.5, 0.5, -0.5, -0.5);
        constexpr qreal radius = 3;
        QPainterPath path;
        path.moveTo(r.bottomLeft());
        path.lineTo(r.left(), r.top() + radius);
        path.quadTo(r.topLeft(), QPointF(r.left() + radius, r.top()));
        path.lineTo(r.right() - radius, r.top());
        path.quadTo(r.topRight(), QPointF(r.right(), r.top() + radius));
        path.lineTo(r.bottomRight());
        path.closeSubpath();

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(accent, 1));
        painter.setBrush(fill);
        painter.drawPath(path);
        painter.setPen(QPen(palette().color(QPalette::WindowText), 1.4));
        const QPointF centre = r.center();
        painter.drawLine(centre - QPointF(6, 0), centre + QPointF(6, 0));
        painter.drawLine(centre - QPointF(0, 6), centre + QPointF(0, 6));
    }
};

// The header of the tabs, tinted like those of the other panels. It has the
// menu of the panel, and a padlock while the panel is locked.
class TabsHeader : public QLabel
{
public:
    using QLabel::QLabel;

    std::function<void()> unlockRequested;
    std::function<void(const QPoint &)> menuRequested;

    void setLocked(bool locked) {
      if (locked == m_locked) {
        return;
      }
      m_locked = locked;
      // Grey, as the titles of the other locked panels are
      QPalette colors;
      if (locked) {
        const QColor text = palette().color(QPalette::WindowText);
        const QColor base = palette().color(QPalette::Window);
        colors.setColor(QPalette::WindowText,
                        QColor((text.red() * 60 + base.red() * 40) / 100,
                               (text.green() * 60 + base.green() * 40) / 100,
                               (text.blue() * 60 + base.blue() * 40) / 100));
      }
      setPalette(colors);
      update();
    }

    QRect padlockRect() const {
      const int size = qMin(14, height() - 4);
      return QRect(width() - size - 8, (height() - size) / 2, size, size);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QPainter(this).fillRect(rect(), panelHeaderTint(palette()));
        QLabel::paintEvent(event);
        if (m_locked) {
          QPainter painter(this);
          painter.setOpacity(0.45);
          QIcon::fromTheme(QStringLiteral("object-locked"))
              .paint(&painter, padlockRect());
        }
    }

    void mousePressEvent(QMouseEvent *event) override {
      if (m_locked && event->button() == Qt::LeftButton &&
          padlockRect()
              .adjusted(-4, -4, 4, 4)
              .contains(event->position().toPoint())) {
        unlockRequested();
        return;
      }
      QLabel::mousePressEvent(event);
    }

    void contextMenuEvent(QContextMenuEvent *event) override {
      menuRequested(event->globalPos());
      event->accept();
    }

  private:
    bool m_locked = false;
};

// The sidebar, with a line between it and the view.
class TabPanel : public QWidget
{
public:
    using QWidget::QWidget;

    void setLine(bool onRight, qreal contrast)
    {
        m_onRight = onRight;
        m_contrast = contrast;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (m_contrast < 0) {
            return;
        }
        QPainter painter(this);
        const QColor line = mix(palette().color(QPalette::WindowText), palette().color(QPalette::Window), m_contrast);
        painter.fillRect(m_onRight ? 0 : width() - 1, 0, 1, height(), line); // from top to bottom
    }

private:
    bool m_onRight = false;
    qreal m_contrast = -1; // unset for tabs across the top
};

// Drawn over a view, without getting in the way of the mouse.
class ActiveFrame : public QWidget
{
public:
    explicit ActiveFrame(QWidget *parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        painter.drawRect(rect().adjusted(1, 1, -1, -1));
    }
};

// A tab is shaped like Breeze's own: rounded at the top only, touching its neighbours.
// It is filled with its color, mixed with the theme's background so the text stays
// readable. The current tab is brighter and outlined; picked tabs get an accent outline.
void drawCard(QPainter *painter, const QRect &rect, const QPalette &palette, const QString &colorName, bool current, bool hovered, bool picked)
{
    const QColor base = palette.color(QPalette::Window);
    const QColor text = palette.color(QPalette::WindowText);
    const QColor color = QColor::fromString(colorName);
    const bool lit = hovered || picked;
    const QColor fill = color.isValid() ? mix(color, base, current ? 0.58 : lit ? 0.42 : 0.30) : mix(text, base, current ? 0.22 : lit ? 0.14 : 0.06);
    const QRectF r = QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5);
    constexpr qreal radius = 3;
    QPainterPath path;
    path.moveTo(r.bottomLeft());
    path.lineTo(r.left(), r.top() + radius);
    path.quadTo(r.topLeft(), QPointF(r.left() + radius, r.top()));
    path.lineTo(r.right() - radius, r.top());
    path.quadTo(r.topRight(), QPointF(r.right(), r.top() + radius));
    path.lineTo(r.bottomRight());
    path.closeSubpath();

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    QColor outline = text;
    outline.setAlphaF(0.55);
    if (picked) {
        painter->setPen(QPen(palette.color(QPalette::Highlight), 2));
    } else {
        painter->setPen(current ? QPen(outline, 1) : QPen(Qt::NoPen));
    }
    painter->setBrush(fill);
    painter->drawPath(path);
    painter->restore();
}

QRect closeRect(const QRect &row)
{
    return QRect(row.right() - CloseSize - 4, row.center().y() - CloseSize / 2, CloseSize, CloseSize);
}

// Where the pointer is over a tab widget, or where the button was pressed ("hover", "press").
bool pointIn(const QWidget *widget, const char *which, const QRect &rect)
{
    const QVariant point = widget->property(which);
    return point.isValid() && rect.contains(point.toPoint());
}

// A plain cross that gets a red circle under the pointer, like the window's close
// button. Drawn here rather than by the style, so both tab modes always react alike.
void drawClose(QPainter *painter, const QWidget *widget, const QRect &rect)
{
    const bool hovered = pointIn(widget, "hover", rect);
    const bool pressed = hovered && pointIn(widget, "press", rect);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    QColor cross = widget->palette().color(QPalette::WindowText);
    cross.setAlphaF(0.8);
    if (hovered) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor::fromString(pressed ? "#a3313e" : "#da4453"));
        painter->drawEllipse(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5));
        cross = Qt::white;
    }
    painter->setPen(QPen(cross, 1.5, Qt::SolidLine, Qt::RoundCap));
    const QRectF x = QRectF(rect).adjusted(5.5, 5.5, -5.5, -5.5);
    painter->drawLine(x.topLeft(), x.bottomRight());
    painter->drawLine(x.topRight(), x.bottomLeft());
    painter->restore();
}

QRect rowCard(const QRect &item)
{
    return item.adjusted(1, 0, -1, -1);
}

QRect barCard(const QRect &tab)
{
    return tab.adjusted(0, 2, -1, 0);
}

void drawPin(QPainter *painter, const QRect &rect)
{
    const QIcon icon = QIcon::fromTheme(QStringLiteral("window-pin"));
    if (icon.isNull()) {
        painter->drawText(rect, Qt::AlignCenter, QStringLiteral("\u2022"));
    } else {
        icon.paint(painter, rect);
    }
}

// Vertical rows are drawn like the horizontal tabs: accent line on top of the current
// one, tab color along the bottom, close button on the right. No focus outline.
class RowDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    bool closable = true;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(qMax(size.height() + 4, 32));
        size.setWidth(1); // the list stretches rows to its own width, whatever the names need
        return size;
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const QWidget *widget = option.widget;
        const QPalette &palette = widget->palette();
        const bool selected = option.state & QStyle::State_Selected;
        const bool hovered = option.state & QStyle::State_MouseOver;
        const QRect row = rowCard(option.rect);
        painter->save();
        drawCard(painter, row, palette, index.data(ColorRole).toString(), selected, hovered, index.data(SelectedRole).toBool());

        const QRect iconRect(row.left() + 8, row.center().y() - 8, 16, 16);
        index.data(Qt::DecorationRole).value<QIcon>().paint(painter, iconRect);
        const QRect textRect = row.adjusted(32, 0, -CloseSize - 10, 0);
        QFont font = option.font;
        font.setBold(selected);
        painter->setFont(font);
        painter->setPen(palette.color(QPalette::WindowText));
        painter->drawText(textRect,
                          Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(font).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, textRect.width()));

        if (index.data(PinnedRole).toBool()) {
            drawPin(painter, closeRect(row));
        } else if (closable) {
            // Pointer positions are those of the viewport, not of the list around it.
            drawClose(painter, static_cast<const QAbstractItemView *>(widget)->viewport(), closeRect(row));
        }
        painter->restore();
    }
};

// Horizontal tabs: the same cards. Dragging is handled here so that the cards
// simply swap places, without the style's own floating tab.
class ColorTabBar : public QTabBar
{
public:
    using QTabBar::QTabBar;
    int style = 0; // Dolphin's "Tab style": 0 adapts to the name, 1 spans the width, 2 fixed
    bool closable = true;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        m_drag = event->button() == Qt::LeftButton ? tabAt(event->position().toPoint()) : -1;
        QTabBar::mousePressEvent(event);
        update();
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        const int over = tabAt(event->position().toPoint());
        if ((event->buttons() & Qt::LeftButton) && m_drag >= 0 && m_drag < count() && over >= 0 && over != m_drag && pinned(over) == pinned(m_drag)) {
            moveTab(m_drag, over);
            m_drag = over;
        }
        QTabBar::mouseMoveEvent(event);
        update();
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        m_drag = -1;
        QTabBar::mouseReleaseEvent(event);
    }
    void leaveEvent(QEvent *event) override
    {
        QTabBar::leaveEvent(event);
        update();
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        for (int i = 0; i < count(); ++i) {
            const QRect card = barCard(tabRect(i));
            const bool current = i == currentIndex();
            const QVariantList data = tabData(i).toList(); // color, pinned, picked
            drawCard(&painter, card, palette(), data.value(0).toString(), current, pointIn(this, "hover", card), data.value(2).toBool());

            int right = card.right() - 8;
            if (pinned(i) || closable) {
                const QRect button = closeRect(card);
                right = button.left() - 4;
                if (pinned(i)) {
                    drawPin(&painter, button);
                } else {
                    drawClose(&painter, this, button);
                }
            }
            tabIcon(i).paint(&painter, QRect(card.left() + 8, card.center().y() - 8, 16, 16));
            QFont bold = font();
            bold.setBold(current);
            painter.setFont(bold);
            painter.setPen(palette().color(QPalette::WindowText));
            const QRect textRect(card.left() + 30, card.top(), right - card.left() - 30, card.height());
            painter.drawText(textRect,
                             Qt::AlignLeft | Qt::AlignVCenter | Qt::TextShowMnemonic,
                             QFontMetrics(bold).elidedText(tabText(i), Qt::ElideRight, textRect.width(), Qt::TextShowMnemonic));
        }
    }

    QSize tabSizeHint(int index) const override
    {
        QSize size = QTabBar::tabSizeHint(index);
        size.rwidth() += 8; // room for the bold current title
        if (closable || pinned(index)) {
            size.rwidth() += CloseSize + 8;
        }
        if (style == 2) {
            size.setWidth(225);
        } else if (style == 1 && count() > 0) {
            size.setWidth(qMax(25, width() / count()));
        }
        return size;
    }

private:
    bool pinned(int index) const
    {
        return tabData(index).toList().value(1).toBool();
    }
    int m_drag = -1;
};

// Strip on a sidebar's inner edge that is dragged to change its width.
class ResizeHandle : public QWidget
{
public:
    using QWidget::QWidget;
    std::function<void()> pressed;
    std::function<void(int)> dragged;
    std::function<void()> released;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        m_startX = event->globalPosition().toPoint().x();
        pressed();
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        dragged(event->globalPosition().toPoint().x() - m_startX);
    }
    void mouseReleaseEvent(QMouseEvent *) override
    {
        released();
    }

private:
    int m_startX = 0;
};

constexpr const char *SettingsGroups[] = {"Left/", "Right/", "BottomLeft/", "BottomRight/"};

bool sameFolder(const QUrl &a, const QUrl &b)
{
    return a.matches(b, QUrl::StripTrailingSlash);
}

// What Ctrl+F shows. A tag is a place which one goes to, so it does not count.
bool isSearch(const QUrl &url)
{
    return url.scheme() != QLatin1String("tags") && Search::isSupportedSearchScheme(url.scheme());
}
}

ViewTabs::ViewTabs(const Host &host, QAction *verticalAction, QAction *leftAction, QAction *rightAction, QObject *parent)
    : QObject(parent)
    , m_host(host)
    , m_vertical(verticalAction)
    , m_left(leftAction)
    , m_right(rightAction)
    , m_settings(std::make_unique<QSettings>(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("orca-files"), QStringLiteral("viewtabs")))
{
    // A window made by "Detach Tab" starts with just that tab and never overwrites the saved ones.
    m_persist = !qEnvironmentVariableIsSet(DetachedEnv);
    m_detached = qgetenv(DetachedEnv);
    qunsetenv(DetachedEnv);
    load();
    // colors edited in the settings, here or in another window
    connect(FolderLabels::instance(), &FolderLabels::changed, this, &ViewTabs::later);
    connect(m_vertical, &QAction::toggled, this, [this](bool vertical) {
        m_left->setEnabled(vertical);
        m_right->setEnabled(vertical);
        save();
        later();
    });
    m_left->setEnabled(m_vertical->isChecked());
    m_right->setEnabled(m_vertical->isChecked());
    connect(m_right, &QAction::toggled, this, [this](bool right) {
        m_onRight = right;
        save();
        later();
    });
    auto timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &ViewTabs::refresh);
    timer->start(100);
}

ViewTabs::~ViewTabs() = default;

void ViewTabs::load()
{
    m_vertical->setChecked(m_settings->value(QStringLiteral("Vertical"), false).toBool());
    m_onRight = m_settings->value(QStringLiteral("OnRight"), false).toBool();
    (m_onRight ? m_right : m_left)->setChecked(true);
    if (!m_persist) { // detached: the tabs come from the window they were taken from
        const QJsonArray array = QJsonDocument::fromJson(m_detached).array();
        for (const QJsonValue &value : array) {
            m_side[0].tabs << fromJson(value.toObject());
        }
        return;
    }
    for (int side = 0; side < SideCount; ++side) {
        Side &s = m_side[side];
        const QString group = QString::fromLatin1(SettingsGroups[side]);
        s.width = m_settings->value(group + QStringLiteral("Width"), 200).toInt();
        const QByteArray json = m_settings->value(group + QStringLiteral("Tabs")).toByteArray();
        const QJsonArray array = QJsonDocument::fromJson(json).array();
        for (const QJsonValue &value : array) {
            s.tabs << fromJson(value.toObject());
        }
        s.current = qBound(0, m_settings->value(group + QStringLiteral("Current"), 0).toInt(), qMax(0, int(s.tabs.size()) - 1));
    }
}

QJsonObject ViewTabs::toJson(const Tab &tab)
{
    return {{QStringLiteral("url"), tab.url.toString()},
            {QStringLiteral("name"), tab.name},
            {QStringLiteral("color"), tab.color},
            {QStringLiteral("pinned"), tab.pinned},
            {QStringLiteral("locked"), tab.locked},
            {QStringLiteral("accessed"), tab.accessed},
            {QStringLiteral("back"), tab.back.toString()},
            {QStringLiteral("keeps"), tab.keepsSearch}};
}

ViewTabs::Tab ViewTabs::fromJson(const QJsonObject &object)
{
    Tab tab;
    tab.id = m_nextId++;
    tab.url = QUrl(object.value(QLatin1String("url")).toString());
    tab.name = object.value(QLatin1String("name")).toString();
    tab.color = object.value(QLatin1String("color")).toString();
    tab.pinned = object.value(QLatin1String("pinned")).toBool();
    tab.locked = object.value(QLatin1String("locked")).toBool();
    tab.accessed = object.value(QLatin1String("accessed")).toInteger();
    tab.back = QUrl(object.value(QLatin1String("back")).toString());
    // Tabs saved before this was noted: one locked on results counts as locked while showing them
    tab.keepsSearch = object.contains(QLatin1String("keeps")) ? object.value(QLatin1String("keeps")).toBool() : tab.locked && isSearch(tab.url);
    return tab;
}

QByteArray ViewTabs::layoutTabs() const
{
    QJsonArray sides;
    for (int side = 0; side < SideCount; ++side) {
        const Side &s = m_side[side];
        QJsonArray tabs;
        for (const Tab &tab : s.tabs) {
            tabs << toJson(tab);
        }
        sides << QJsonObject{{QStringLiteral("tabs"), m_host.view(side) ? tabs : QJsonArray()},
                             {QStringLiteral("current"), s.current},
                             {QStringLiteral("width"), s.width}};
    }
    return QJsonDocument(sides).toJson(QJsonDocument::Compact);
}

void ViewTabs::setLayoutTabs(const QByteArray &tabs)
{
    const QJsonArray sides = QJsonDocument::fromJson(tabs).array();
    for (int side = 0; side < SideCount && side < sides.size(); ++side) {
        Side &s = m_side[side];
        const QJsonObject object = sides.at(side).toObject();
        delete s.panel.data();
        s.tabs.clear();
        s.closed.clear();
        s.selected.clear();
        s.anchor = 0;
        s.host = nullptr;
        const QJsonArray array = object.value(QLatin1String("tabs")).toArray();
        for (const QJsonValue &value : array) {
            s.tabs << fromJson(value.toObject());
        }
        s.current = qBound(0, object.value(QLatin1String("current")).toInt(), qMax(0, int(s.tabs.size()) - 1));
        s.width = object.value(QLatin1String("width")).toInt(200);
    }
    m_started = false; // the panes get these tabs as they are, as at the start
    refresh();
    save();
}

void ViewTabs::save()
{
    discardClosed();
    m_settings->setValue(QStringLiteral("Vertical"), m_vertical->isChecked());
    m_settings->setValue(QStringLiteral("OnRight"), m_onRight);
    if (!m_persist) {
        return;
    }
    for (int side = 0; side < SideCount; ++side) {
        const Side &s = m_side[side];
        const QString group = QString::fromLatin1(SettingsGroups[side]);
        QJsonArray array;
        for (const Tab &tab : s.tabs) {
            array << toJson(tab);
        }
        m_settings->setValue(group + QStringLiteral("Tabs"), QJsonDocument(array).toJson(QJsonDocument::Compact));
        m_settings->setValue(group + QStringLiteral("Current"), s.current);
        m_settings->setValue(group + QStringLiteral("Width"), s.width);
    }
}

// Redraw after the current event, so a widget is never rebuilt inside its own signal.
void ViewTabs::later()
{
    if (!m_updatePending) {
        m_updatePending = true;
        QTimer::singleShot(0, this, [this] {
            m_updatePending = false;
            refresh();
        });
    }
}

QList<std::pair<int, QWidget *>> ViewTabs::columns() const {
  QList<std::pair<int, QWidget *>> result;
  for (int side = 0; side < SideCount; ++side) {
    const Side &s = m_side[side];
    if (s.vertical && s.panel && s.panel->isVisible()) {
      result.append({side, s.panel.data()});
    }
  }
  return result;
}

void ViewTabs::setColumnWidth(int side, int width) {
  Side &s = m_side[side];
  if (s.host) {
    s.width = qBound(100, width, qMax(100, s.host->width() / 2));
    place(side);
    save();
  }
}

void ViewTabs::resetWidths(int width) {
  for (Side &side : m_side) {
    side.width = qMax(100, width);
  }
  refresh();
  save();
}

void ViewTabs::refresh()
{
    followPanes();
    for (int side = 0; side < SideCount; ++side) {
        update(side);
    }
    frameActiveSide();
    for (int side = 0; side < SideCount; ++side) {
        m_started = m_started || m_side[side].host;
    }
}

bool ViewTabs::isSplit() const
{
    int views = 0;
    for (int side = 0; side < SideCount; ++side) {
        views += m_host.view(side) ? 1 : 0;
    }
    return views > 1;
}

bool ViewTabs::canClose(int side) const
{
    return m_side[side].tabs.size() > 1 || isSplit();
}

void ViewTabs::setTabMargins(QWidget *view, const QMargins &margins) const
{
    const QMargins wanted = margins + QMargins(0, m_host.topHeight ? m_host.topHeight(view) : 0, 0, 0);
    if (view->contentsMargins() != wanted) {
        view->setContentsMargins(wanted);
    }
}

// Panes get new places when they are swapped, when another one closes and when the layout
// changes. Their tabs go along. Those of a closed pane are kept for the next one opened.
void ViewTabs::followPanes()
{
    int target[SideCount]; // where the data of each side belongs now
    bool taken[SideCount] = {};
    bool moved = false;
    for (int side = 0; side < SideCount; ++side) {
        target[side] = -1;
        for (int position = 0; m_side[side].host && position < SideCount; ++position) {
            if (m_host.view(position) == m_side[side].host) {
                target[side] = position;
                taken[position] = true;
                moved = moved || position != side;
            }
        }
    }
    if (!moved) {
        return;
    }
    for (int side = 0; side < SideCount; ++side) { // the rest stays put where it can
        if (target[side] < 0 && !taken[side]) {
            target[side] = side;
            taken[side] = true;
        }
    }
    for (int side = 0, position = 0; side < SideCount; ++side) {
        if (target[side] < 0) {
            while (taken[position]) {
                ++position;
            }
            target[side] = position;
            taken[position] = true;
        }
    }

    Side moving[SideCount];
    for (int side = 0; side < SideCount; ++side) {
        Side &s = m_side[side];
        if (target[side] != side) { // the panel's connections know its side
            delete s.panel.data();
            delete s.frame.data();
            s.selected.clear();
            s.anchor = 0;
        }
        moving[target[side]] = std::move(s);
    }
    for (int side = 0; side < SideCount; ++side) {
        m_side[side] = std::move(moving[side]);
    }
    save();
}

void ViewTabs::frameActiveSide()
{
    const bool split = isSplit();
    const int active = m_host.activeSide();
    for (int side = 0; side < SideCount; ++side) {
        Side &s = m_side[side];
        QWidget *view = m_host.view(side);
        if (s.frame && s.frame->parentWidget() != view) {
            delete s.frame.data();
        }
        if (!view) {
            continue;
        }
        if (!s.frame) {
            s.frame = new ActiveFrame(view);
        }
        s.frame->setGeometry(view->rect());
        s.frame->setVisible(split && side == active);
        s.frame->raise();
    }
}

void ViewTabs::update(int side)
{
    Side &s = m_side[side];
    QWidget *view = m_host.view(side);
    const bool vertical = m_vertical->isChecked();

    // The same pane place showing another page, rather than a pane opened again
    const bool pageSwitched = s.host && view && s.host != view;
    if (s.host && s.host != view) {
        setTabMargins(s.host, {});
        if (s.panel && s.panel->parentWidget() == s.host) {
            delete s.panel.data();
        }
        s.host = nullptr;
    }
    if (!view) {
        return;
    }

    const QUrl url = m_host.url(view);
    if (s.tabs.isEmpty()) {
        s.tabs << Tab{m_nextId++, url, {}, {}, false, false};
        s.current = 0;
        s.host = view;
        s.seen = url;
        save();
    } else if (s.host != view && m_started && !pageSwitched) {
        // A pane opened again: its tabs are as they were left
        s.host = view;
        s.seen = url;
        // It shows the folder of the pane it was split off, unless a folder was asked for
        bool askedFor = true;
        for (int other = 0; other < SideCount; ++other) {
            QWidget *otherView = other != side ? m_host.view(other) : nullptr;
            askedFor = askedFor && !(otherView && sameFolder(m_host.url(otherView), url));
        }
        if (!askedFor) {
            const QUrl wanted = s.tabs[s.current].url;
            m_host.setUrl(view, wanted);
            s.seen = m_host.url(view);
        } else {
            int index = 0;
            while (index < s.tabs.size() && !sameFolder(s.tabs[index].url, url)) {
                ++index;
            }
            if (index == s.tabs.size()) { // it gets a tab of its own
                const int id = m_nextId;
                insert(side, s.tabs.size(), Tab{0, url, {}, {}, false, false}, false);
                index = indexOfId(side, id);
            }
            s.current = index;
            save();
        }
    } else if (s.host != view) { // new view: startup, or another page
        s.host = view;
        s.seen = url;
        Tab &tab = s.tabs[s.current];
        if (tab.locked && !sameFolder(tab.url, url)) {
            m_host.setUrl(view, tab.url);
            s.seen = m_host.url(view);
        } else {
            tab.url = url;
        }
    } else if (!sameFolder(url, s.seen)) { // the user went somewhere else
        const QUrl previous = s.seen;
        s.seen = url;
        Tab &tab = s.tabs[s.current];
        // A lock does not apply to searching: results show in the tab itself, and
        // leaving them brings it back to the folder without opening another one.
        const bool searching = isSearch(url);
        const bool wasSearching = isSearch(previous);
        if (searching && !wasSearching) {
            tab.back = previous;
        }
        // The search box says where it went when its text was erased or it was closed. An index
        // search or one everywhere has no folder in its address to compare with.
        const bool leftSearch = !searching && wasSearching
            && (sameFolder(url, view->property("orcaSearchLeftTo").toUrl()) || sameFolder(url, tab.back)
                || sameFolder(url, Search::DolphinQuery(previous, QUrl()).searchPath()));
        view->setProperty("orcaSearchLeftTo", QVariant());
        // A tab locked on its results keeps them, also for the folder searched typed again
        const bool keepsResults = view->property("orcaTypedFromSearch").toBool() && tab.locked && tab.keepsSearch;
        const bool carrySearch = view->property("orcaCarrySearch").toBool();
        if (leftSearch && !keepsResults && tab.locked && tab.back.isValid() && !sameFolder(url, tab.back)) {
            // a saved search of another place: the locked tab returns to its own
            tab.url = tab.back;
            m_host.setUrl(view, tab.url);
            s.seen = m_host.url(view);
            save();
        } else if (!tab.locked || searching || (leftSearch && !keepsResults)) {
            tab.url = url;
            save();
        } else if (!sameFolder(url, tab.url)) { // a locked tab keeps what it shows: go there in a new tab
            m_host.setUrl(view, tab.url);
            s.seen = m_host.url(view);
            // Only once the folder is back, so that its scroll position is too.
            m_host.whenLoaded(view, [this, side, url, carrySearch, id = tab.id] {
                Side &s = m_side[side];
                if (s.host && s.tabs.value(s.current).id == id) {
                    insert(side, m_host.openAfterLast() ? s.tabs.size() : s.current + 1, Tab{0, url, {}, {}, false, false}, true);
                    if (carrySearch && s.host) {
                        m_host.openSearch(s.host);
                    }
                }
            });
        }
    }

    // Read by the search box when it is closed
    Tab &shown = s.tabs[s.current];
    shown.keepsSearch = shown.keepsSearch && shown.locked && isSearch(shown.url);
    view->setProperty("orcaKeepsSearch", shown.keepsSearch);

    if (!s.panel || s.vertical != vertical || s.panel->parentWidget() != view
        || (vertical && (m_host.searchBox() != bool(s.search) || m_host.panelHeaders() != bool(s.header)))) {
        delete s.panel.data();
        s.vertical = vertical;
        build(side);
    }
    draw(side);
    place(side);
}

void ViewTabs::build(int side)
{
    Side &s = m_side[side];
    auto panel = new TabPanel(s.host);
    s.panel = panel;
    s.drawn.clear();

    // Below the list it is a cell of its own; beside a horizontal bar, an ordinary button.
    QToolButton *plus = s.vertical ? new CellButton(panel) : new QToolButton(panel);
    plus->setIcon(QIcon::fromTheme(QStringLiteral("list-add")));
    if (plus->icon().isNull()) {
        plus->setText(QStringLiteral("+"));
    }
    plus->setToolTip(i18nc("@info:tooltip", "Open a new tab"));
    plus->setAutoRaise(true);
    s.plus = plus;
    connect(plus, &QToolButton::clicked, this, [this, side] {
        Side &s = m_side[side];
        if (s.host) {
            activateSide(side);
            insert(side, s.tabs.size(), Tab{0, m_host.newTabUrl(s.host), {}, {}, false, false}, true);
        }
    });
    panel->installEventFilter(this);

    if (s.vertical) {
        auto layout = new QVBoxLayout(panel);
        layout->setSpacing(0);

        if (m_host.panelHeaders()) {
          auto header = new TabsHeader(
              i18nc("@title of the list of tabs", "Tabs"), panel);
          header->setContentsMargins(6, 0, 0, 0);
          header->unlockRequested = [this, side] { m_host.unlockColumn(side); };
          header->menuRequested = [this, side](const QPoint &at) {
            QMenu menu(m_side[side].host ? m_side[side].host->window()
                                         : nullptr);
            menu.addActions(m_host.columnActions(side));
            menu.exec(at);
          };
          s.header = header;
        }

        if (m_host.searchBox()) {
            auto search = new QLineEdit(panel);
            search->setPlaceholderText(i18nc("@info:placeholder", "Search tabs…"));
            search->setAccessibleName(search->placeholderText());
            search->addAction(QIcon::fromTheme(QStringLiteral("edit-find")), QLineEdit::LeadingPosition);
            search->setClearButtonEnabled(true);
            search->setFocusPolicy(Qt::ClickFocus);
            search->setText(s.filter);
            search->installEventFilter(this);
            connect(search, &QLineEdit::textChanged, this, [this, side](const QString &text) {
                setFilter(side, text);
            });
            connect(search, &QLineEdit::returnPressed, this, [this, side] {
                Side &s = m_side[side];
                for (int i = 0; i < s.tabs.size(); ++i) {
                    if (!s.filter.isEmpty() && isShown(side, i)) { // the first match
                        s.search->clear();
                        activate(side, i);
                        if (s.host) {
                            s.host->setFocus();
                        }
                        return;
                    }
                }
            });
            s.search = search;
        } else {
            s.filter.clear();
        }

        auto list = new QListWidget(panel);
        list->setItemDelegate(new RowDelegate(list));
        list->setFrameShape(QFrame::NoFrame);
        list->setDragDropMode(QAbstractItemView::InternalMove);
        list->setContextMenuPolicy(Qt::PreventContextMenu); // handled by the event filter
        list->setFocusPolicy(Qt::NoFocus); // focused by hand, so a plain click leaves it in the view
        list->setMouseTracking(true);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setResizeMode(QListView::Adjust);
        list->installEventFilter(this);
        list->viewport()->installEventFilter(this);
        list->viewport()->setMouseTracking(true);
        s.list = list;
        connect(list, &QListWidget::currentRowChanged, this, [this, side](int row) {
            activate(side, row);
        });
        connect(
            list->model(),
            &QAbstractItemModel::rowsMoved,
            this,
            [this, side] {
                Side &s = m_side[side];
                QList<int> ids;
                for (int i = 0; s.list && i < s.list->count(); ++i) {
                    ids << s.list->item(i)->data(IdRole).toInt();
                }
                reorder(side, ids);
            },
            Qt::QueuedConnection);

        // The + is a slot as large as a tab, right under the last one. The list takes
        // what its tabs need and scrolls once that is more than there is.
        plus->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        list->setMinimumHeight(0);
        if (s.header) {
            layout->addWidget(s.header);
        }
        if (s.search) {
            if (s.header) {
                layout->addSpacing(2);
            }
            layout->addWidget(s.search);
            layout->addSpacing(2);
        }
        layout->addWidget(list, 1000);
        layout->addWidget(plus);
        layout->addStretch(1);

        auto handle = new ResizeHandle(panel);
        handle->setCursor(Qt::SplitHCursor);
        handle->pressed = [this, side] {
            m_side[side].widthAtPress = m_side[side].width;
        };
        handle->dragged = [this, side](int delta) {
            Side &s = m_side[side];
            if (s.host) {
                const int wanted = s.widthAtPress + (m_onRight ? -delta : delta);
                s.width = qBound(100, wanted, qMax(100, s.host->width() / 2));
                place(side);
            }
        };
        handle->released = [this] {
            save();
        };
        handle->setObjectName(
            QStringLiteral("orca_tabs_width")); // for the size guides
        handle->setProperty("side", side);
        s.handle = handle;
    } else {
        auto bar = new ColorTabBar(panel);
        bar->setDocumentMode(true);
        bar->setMouseTracking(true);
        bar->setElideMode(Qt::ElideRight);
        bar->setDrawBase(false);
        bar->setFocusPolicy(Qt::NoFocus);
        bar->installEventFilter(this);
        s.bar = bar;
        connect(bar, &QTabBar::currentChanged, this, [this, side](int index) {
            activate(side, index);
        });
        connect(bar, &QTabBar::tabMoved, this, [this, side](int from, int to) {
            Side &s = m_side[side];
            const int currentId = s.tabs[s.current].id;
            s.tabs.move(from, to);
            s.current = indexOfId(side, currentId);
            s.drawn.clear();
            // Wait for the drag to end before moving unpinned tabs back behind pinned ones.
            save();
        });
    }
    panel->show();
}

void ViewTabs::place(int side)
{
    Side &s = m_side[side];
    QWidget *view = s.host;
    QWidget *panel = s.panel;
    if (!view || !panel) {
        return;
    }
    if (s.tabs.size() < 2 && !m_host.alwaysShow()) {
        panel->hide();
        setTabMargins(view, {});
        return;
    }
    panel->show();
    const int top = m_host.topHeight ? m_host.topHeight(view) : 0;
    QMargins margins;
    QRect geometry;
    if (s.vertical) {
        const int width = s.width;
        margins = QMargins(m_onRight ? 0 : width, 0, m_onRight ? width : 0, 0);
        geometry = QRect(m_onRight ? view->width() - width : 0, top, width, view->height() - top);
        panel->layout()->setContentsMargins(m_onRight ? 4 : 0, 0, m_onRight ? 0 : 4, 0); // room for the handle
        if (s.header) {
            // Level with the header of the Places panel beside it
            const int header = m_host.headerHeight();
            s.header->setFixedHeight(header > 0 ? header : panel->fontMetrics().height() + 8);
            static_cast<TabsHeader *>(s.header.data())
                ->setLocked(m_host.columnLocked(side));
        }
        // As tall as a tab
        s.plus->setFixedHeight(s.list && s.list->count() ? s.list->sizeHintForRow(0) : 32);
        static_cast<TabPanel *>(panel)->setLine(m_onRight, m_host.frameContrast ? m_host.frameContrast() : 0.2);
        s.handle->setGeometry(m_onRight ? 0 : width - 4, 0, 4, view->height() - top);
        s.handle->raise();
        s.handle->setVisible(!m_host.columnLocked(side));
    } else {
        const int height = qMax(s.bar->sizeHint().height(), s.plus->sizeHint().height());
        margins = QMargins(0, height, 0, 0);
        geometry = QRect(0, top, view->width(), height);
        const int plusWidth = s.plus->sizeHint().width();
        const int available = qMax(0, view->width() - plusWidth);
        const bool spans = m_host.tabStyle() == 1;
        const int barWidth = spans ? available : qMin(available, s.bar->sizeHint().width());
        s.bar->setGeometry(0, 0, barWidth, height);
        s.plus->setGeometry(barWidth, 0, plusWidth, height);
    }
    setTabMargins(view, margins);
    if (panel->geometry() != geometry) {
        panel->setGeometry(geometry);
    }
    panel->raise();
    if (s.frame) {
        s.frame->raise();
    }
}

QString ViewTabs::title(const Tab &tab) const
{
    if (!tab.name.isEmpty()) {
        return tab.name;
    }
    if (Search::isSupportedSearchScheme(tab.url.scheme())) {
        const Search::DolphinQuery query(tab.url, QUrl{});
        return query.searchTerm().isEmpty() ? query.title() : i18nc("@title:tab %1 is what is searched for", "Search: %1", query.searchTerm());
    }
    const QString name = tab.url.adjusted(QUrl::StripTrailingSlash).fileName();
    return name.isEmpty() ? tab.url.toDisplayString(QUrl::PreferLocalFile) : name;
}

void ViewTabs::draw(int side)
{
    Side &s = m_side[side];
    const bool closable = m_host.closeButtons();
    const int style = m_host.tabStyle();
    QString state = QStringLiteral("%1,%2,%3,%4").arg(s.current).arg(closable).arg(style).arg(canClose(side));
    for (const Tab &tab : std::as_const(s.tabs)) {
        state += QStringLiteral("|%1,%2,%3,%4,%5,%6")
                     .arg(tab.id)
                     .arg(tab.url.toString(), tab.name, FolderLabels::instance()->tabColor(tab.color))
                     .arg(tab.pinned)
                     .arg(tab.locked);
    }
    for (const Tab &tab : std::as_const(s.tabs)) {
        state += s.selected.contains(tab.id) ? QLatin1Char('1') : QLatin1Char('0');
    }
    if (state == s.drawn) {
        return;
    }
    s.drawn = state;

    auto iconFor = [this](const Tab &tab) {
        return tab.locked ? QIcon::fromTheme(QStringLiteral("object-locked"), m_host.icon(tab.url)) : m_host.icon(tab.url);
    };
    auto tipFor = [](const Tab &tab) {
        const QString path =
            Search::isSupportedSearchScheme(tab.url.scheme()) ? Search::DolphinQuery(tab.url, QUrl{}).title() : tab.url.toDisplayString(QUrl::PreferLocalFile);
        return tab.locked
                   ? i18nc("@info:tooltip %1 is a folder", "%1 (locked)", path)
                   : path;
    };

    if (s.list) {
        const QSignalBlocker blocker(s.list);
        static_cast<RowDelegate *>(s.list->itemDelegate())->closable = closable && canClose(side);
        s.list->clear();
        for (const Tab &tab : std::as_const(s.tabs)) {
            auto item = new QListWidgetItem(iconFor(tab), title(tab), s.list);
            item->setToolTip(tipFor(tab));
            item->setData(IdRole, tab.id);
            item->setData(ColorRole, FolderLabels::instance()->tabColor(tab.color));
            item->setData(PinnedRole, tab.pinned);
            item->setData(SelectedRole, s.selected.contains(tab.id));
        }
        s.list->setCurrentRow(s.current);
        applyFilter(side);
        s.list->scrollToItem(s.list->currentItem());
    } else if (s.bar) {
        const QSignalBlocker blocker(s.bar);
        while (s.bar->count() > 0) {
            s.bar->removeTab(0);
        }
        auto colorBar = static_cast<ColorTabBar *>(s.bar.data());
        colorBar->style = style;
        colorBar->closable = closable && canClose(side);
        s.bar->setExpanding(style == 1);
        s.bar->setUsesScrollButtons(style != 1);
        for (int i = 0; i < s.tabs.size(); ++i) {
            const Tab &tab = s.tabs[i];
            QString text = title(tab);
            text.replace(QLatin1Char('&'), QStringLiteral("&&"));
            s.bar->addTab(iconFor(tab), text);
            s.bar->setTabToolTip(i, tipFor(tab));
            s.bar->setTabData(i, QVariantList{FolderLabels::instance()->tabColor(tab.color), tab.pinned, s.selected.contains(tab.id)});
        }
        s.bar->setElideMode(Qt::ElideRight); // lays the tabs out again, now that pins are known
        s.bar->setCurrentIndex(s.current);
    }
}

bool ViewTabs::isShown(int side, int index) const
{
    const Side &s = m_side[side];
    return s.filter.isEmpty() || title(s.tabs[index]).contains(s.filter, Qt::CaseInsensitive);
}

void ViewTabs::setFilter(int side, const QString &text)
{
    Side &s = m_side[side];
    if (s.filter != text) {
        s.filter = text;
        clearSelection(side); // nothing hidden stays picked
        applyFilter(side);
    }
}

void ViewTabs::applyFilter(int side)
{
    Side &s = m_side[side];
    if (!s.list) {
        return;
    }
    int height = 2 * s.list->frameWidth();
    for (int i = 0; i < s.list->count() && i < s.tabs.size(); ++i) {
        const bool shown = isShown(side, i);
        s.list->setRowHidden(i, !shown);
        height += shown ? s.list->sizeHintForRow(i) : 0;
    }
    s.list->setDragDropMode(s.filter.isEmpty() ? QAbstractItemView::InternalMove : QAbstractItemView::NoDragDrop);
    s.list->setMaximumHeight(height);
    if (s.panel) {
        s.panel->update();
    }
}

int ViewTabs::indexOfId(int side, int id) const
{
    const Side &s = m_side[side];
    for (int i = 0; i < s.tabs.size(); ++i) {
        if (s.tabs[i].id == id) {
            return i;
        }
    }
    return -1;
}

void ViewTabs::showCurrent(int side, int leavingId)
{
    Side &s = m_side[side];
    const Tab &tab = s.tabs[s.current];
    if (!m_host.show) {
        m_host.setUrl(s.host, tab.url);
        s.seen = m_host.url(s.host);
        return;
    }
    QWidget *left = m_host.show(s.host, m_kept.take(tab.id), tab.url);
    if (indexOfId(side, leavingId) >= 0) {
        m_kept.insert(leavingId, left);
    } else {
        m_host.discard(left);
    }
    if (m_host.url(s.host) != tab.url) {
        m_host.setUrl(s.host, tab.url);
    }
    s.seen = m_host.url(s.host);
}

void ViewTabs::discardClosed()
{
    for (auto it = m_kept.begin(); it != m_kept.end();) {
        bool alive = false;
        for (int side = 0; side < SideCount; ++side) {
            alive = alive || indexOfId(side, it.key()) >= 0;
        }
        if (alive) {
            ++it;
            continue;
        }
        if (it.value() && m_host.discard) {
            m_host.discard(it.value());
        }
        it = m_kept.erase(it);
    }
}

void ViewTabs::activate(int side, int index)
{
    Side &s = m_side[side];
    if (!s.host || index < 0 || index >= s.tabs.size() || index == s.current) {
        return;
    }
    s.tabs[s.current].accessed = QDateTime::currentMSecsSinceEpoch(); // leaving this one
    const int leaving = s.tabs[s.current].id;
    s.current = index;
    s.selected.clear();
    s.tabs[index].accessed = QDateTime::currentMSecsSinceEpoch();
    showCurrent(side, leaving);
    save();
    later();
}

void ViewTabs::insert(int side, int index, Tab tab, bool activateIt)
{
    Side &s = m_side[side];
    tab.id = m_nextId++;
    tab.accessed = QDateTime::currentMSecsSinceEpoch();
    if (s.search) {
        s.search->clear(); // the new tab must not be filtered out
    }
    s.filter.clear();
    int pinned = 0;
    while (pinned < s.tabs.size() && s.tabs[pinned].pinned) {
        ++pinned;
    }
    index = tab.pinned ? qBound(0, index, pinned) : qBound(pinned, index, int(s.tabs.size()));
    s.tabs.insert(index, tab);
    if (index <= s.current && s.tabs.size() > 1) {
        ++s.current;
    }
    if (activateIt) {
        activate(side, index);
    }
    save();
    later();
}

void ViewTabs::close(int side, int index)
{
    Side &s = m_side[side];
    if (index < 0 || index >= s.tabs.size() || !canClose(side) || s.tabs[index].pinned) {
        return;
    }
    if (s.tabs.size() == 1) {
        // Deferred: this may be running inside one of the closing view's own events.
        QTimer::singleShot(0, this, [this, side] {
            if (isSplit()) {
                m_host.closeSide(side);
                refresh();
            }
        });
        return;
    }
    const bool wasCurrent = index == s.current;
    s.closed << s.tabs.takeAt(index);
    if (index < s.current || s.current >= s.tabs.size()) {
        --s.current;
    }
    if (wasCurrent && s.host) {
        showCurrent(side, s.closed.last().id);
    }
    save();
    later();
}

void ViewTabs::gather(int side)
{
    followPanes();
    update(side);
    for (int other = 0; other < SideCount; ++other) {
        if (other == side || !m_host.view(other)) {
            continue;
        }
        update(other);
        Side &from = m_side[other];
        const QList<Tab> tabs = from.tabs;
        for (const Tab &tab : tabs) {
            insert(side, m_side[side].tabs.size(), tab, false);
        }
        // Nothing of this pane is left: the next one opened here starts fresh
        delete from.panel.data();
        delete from.frame.data();
        if (from.host) {
            setTabMargins(from.host, {});
        }
        from.host = nullptr;
        from.tabs.clear();
        from.selected.clear();
        from.anchor = 0;
        from.current = 0;
    }
    save();
}

void ViewTabs::addTab(const QUrl &url, bool activateIt)
{
    followPanes();
    const int side = m_host.activeSide();
    update(side);
    insert(side, m_host.openAfterLast() ? m_side[side].tabs.size() : m_side[side].current + 1, Tab{0, url, {}, {}, false, false}, activateIt);
}

void ViewTabs::adoptTab(const QUrl &url)
{
    followPanes();
    const int side = m_host.activeSide();
    update(side);
    for (const Side &s : m_side) {
        for (const Tab &tab : s.tabs) {
            if (tab.url.matches(url, QUrl::StripTrailingSlash)) {
                return;
            }
        }
    }
    insert(side, m_side[side].tabs.size(), Tab{0, url, {}, {}, false, false}, false);
}

bool ViewTabs::closeActiveTab()
{
    const int side = m_host.activeSide();
    Side &s = m_side[side];
    if (s.tabs.size() < 2) {
        return false;
    }
    close(side, s.current);
    return true;
}

bool ViewTabs::hasClosedTab() const
{
    return std::any_of(std::begin(m_side), std::end(m_side), [](const Side &s) {
        return !s.closed.isEmpty();
    });
}

QStringList ViewTabs::closedTabs(const QWidget *view) const
{
    QStringList names;
    for (const Side &s : m_side) {
        if (s.host == view) {
            for (const Tab &tab : s.closed) {
                const QString folder = tab.url.adjusted(QUrl::StripTrailingSlash).fileName();
                names.prepend(!tab.name.isEmpty() ? tab.name : !folder.isEmpty() ? folder : tab.url.toDisplayString(QUrl::PreferLocalFile));
            }
        }
    }
    return names;
}

void ViewTabs::reopenClosedTab(const QWidget *view, int index)
{
    for (int side = 0; side < SideCount; ++side) {
        Side &s = m_side[side];
        if (s.host == view && index >= 0 && index < s.closed.size()) {
            insert(side, s.tabs.size(), s.closed.takeAt(s.closed.size() - 1 - index), true);
            return;
        }
    }
}

void ViewTabs::reopenClosedTab()
{
    int side = m_host.activeSide();
    for (int step = 0; step < SideCount && m_side[side].closed.isEmpty(); ++step) {
        side = step;
    }
    if (!m_side[side].closed.isEmpty() && m_side[side].host) {
        insert(side, m_side[side].tabs.size(), m_side[side].closed.takeLast(), true);
    }
}

void ViewTabs::setPinned(int side, int index, bool pinned)
{
    Side &s = m_side[side];
    const int currentId = s.tabs[s.current].id;
    Tab tab = s.tabs.takeAt(index);
    tab.pinned = pinned;
    int count = 0;
    while (count < s.tabs.size() && s.tabs[count].pinned) {
        ++count;
    }
    s.tabs.insert(count, tab); // last of the pinned ones, or first of the others
    s.current = indexOfId(side, currentId);
    save();
    later();
}

void ViewTabs::reorder(int side, const QList<int> &ids)
{
    Side &s = m_side[side];
    if (ids.size() != s.tabs.size()) {
        return;
    }
    const int currentId = s.tabs[s.current].id;
    QList<Tab> tabs;
    for (int id : ids) {
        const int index = indexOfId(side, id);
        if (index < 0) {
            return;
        }
        tabs << s.tabs[index];
    }
    std::stable_partition(tabs.begin(), tabs.end(), [](const Tab &tab) {
        return tab.pinned;
    });
    s.tabs = tabs;
    s.current = indexOfId(side, currentId);
    s.drawn.clear();
    save();
    later();
}

// Sorts the given tabs among the places they already occupy. Pinned and unpinned
// tabs are sorted separately, so pinned ones stay in front.
void ViewTabs::sort(int side, const QList<int> &ids, int key)
{
    Side &s = m_side[side];
    const int currentId = s.tabs[s.current].id;
    s.tabs[s.current].accessed = QDateTime::currentMSecsSinceEpoch(); // the tab in use is the latest
    auto colorRank = [](const Tab &tab) {
        const auto colors = FolderLabels::instance()->tabColorStyles();
        for (int i = 0; i < colors.size(); ++i) {
            if (tab.color == colors[i].id) {
                return i;
            }
        }
        return int(colors.size()); // no color: last
    };
    auto before = [&](const Tab &a, const Tab &b) {
        switch (key) {
        case 0:
            return title(a).localeAwareCompare(title(b)) < 0;
        case 1:
            return a.url.toString().localeAwareCompare(b.url.toString()) < 0;
        case 2:
            return a.accessed > b.accessed; // most recently used first
        default:
            return colorRank(a) < colorRank(b);
        }
    };
    for (bool pinned : {true, false}) {
        QList<int> places;
        QList<Tab> picked;
        for (int i = 0; i < s.tabs.size(); ++i) {
            if (s.tabs[i].pinned == pinned && ids.contains(s.tabs[i].id)) {
                places << i;
                picked << s.tabs[i];
            }
        }
        std::stable_sort(picked.begin(), picked.end(), before);
        for (int i = 0; i < places.size(); ++i) {
            s.tabs[places[i]] = picked[i];
        }
    }
    s.current = indexOfId(side, currentId);
    save();
    later();
}

void ViewTabs::closeTabs(int side, const QList<int> &ids)
{
    Side &s = m_side[side];
    auto goes = [&](const Tab &tab) {
        return !tab.pinned && ids.contains(tab.id);
    };
    // A panel always keeps a tab: if all of them go, start over with a new one here.
    if (s.host && s.tabs.size() > 1 && std::all_of(s.tabs.cbegin(), s.tabs.cend(), goes)) {
        insert(side, s.tabs.size(), Tab{0, m_host.url(s.host), {}, {}, false, false}, false);
    }
    // If the current tab is going, switch to a survivor once instead of stepping through folders.
    if (goes(s.tabs[s.current])) {
        for (int step = 1; step < s.tabs.size(); ++step) {
            const int next = s.current + step < s.tabs.size() ? s.current + step : s.tabs.size() - 1 - step;
            if (!goes(s.tabs[next])) {
                activate(side, next);
                break;
            }
        }
    }
    for (int id : ids) {
        close(side, indexOfId(side, id));
    }
}

void ViewTabs::toOther(int side, const QList<int> &ids, bool keep)
{
    const int other = m_host.otherSide(side);
    QList<Tab> tabs;
    for (const Tab &tab : std::as_const(m_side[side].tabs)) {
        if (ids.contains(tab.id)) {
            tabs << tab;
        }
    }
    if (tabs.isEmpty() || (!keep && m_side[side].tabs.size() < 2)) {
        return;
    }
    const bool fresh = !m_host.view(other) && m_side[other].tabs.isEmpty();
    if (!m_host.view(other)) {
        m_host.split();
    }
    update(other);
    if (!m_host.view(other)) {
        return;
    }
    const int placeholder = fresh && !m_side[other].tabs.isEmpty() ? m_side[other].tabs.first().id : 0;
    if (!keep) {
        for (const Tab &tab : std::as_const(tabs)) { // unpin so that close() accepts them
            m_side[side].tabs[indexOfId(side, tab.id)].pinned = false;
        }
        const int closed = m_side[side].closed.size();
        closeTabs(side, ids);
        m_side[side].closed.resize(closed); // moved, not closed
    }
    int first = 0;
    for (Tab tab : std::as_const(tabs)) {
        if (keep) {
            tab.pinned = false;
        }
        insert(other, m_side[other].tabs.size(), tab, false);
        if (!first) {
            first = m_nextId - 1;
        }
    }
    activate(other, indexOfId(other, first));
    // A panel opened just for these tabs shouldn't also keep the split's placeholder tab.
    // It isn't always first: moved pinned tabs go in front of it.
    Side &o = m_side[other];
    const int extra = placeholder ? indexOfId(other, placeholder) : -1;
    if (extra >= 0 && extra != o.current) {
        o.tabs.removeAt(extra);
        if (extra < o.current) {
            --o.current;
        }
    }
    save();
    later();
}

void ViewTabs::detach(int side, const QList<int> &ids)
{
    Side &s = m_side[side];
    QJsonArray array;
    QString firstUrl;
    QList<int> taken;
    for (const Tab &tab : std::as_const(s.tabs)) {
        if (ids.contains(tab.id)) {
            array << toJson(tab);
            taken << tab.id;
            if (firstUrl.isEmpty()) {
                firstUrl = tab.url.toString();
            }
        }
    }
    if (taken.isEmpty() || s.tabs.size() < 2) {
        return;
    }
    QProcess process;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QString::fromLatin1(DetachedEnv), QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
    process.setProcessEnvironment(environment);
    process.setProgram(QCoreApplication::applicationFilePath()); // this patched build
    process.setArguments({QStringLiteral("--new-window"), firstUrl});
    if (process.startDetached()) {
        for (int id : std::as_const(taken)) { // unpin so that they can be removed
            s.tabs[indexOfId(side, id)].pinned = false;
        }
        const int closed = s.closed.size();
        closeTabs(side, taken);
        s.closed.resize(closed); // moved, not closed
    }
}

void ViewTabs::select(int side, int index, Qt::KeyboardModifiers modifiers)
{
    Side &s = m_side[side];
    if (index < 0 || index >= s.tabs.size()) {
        return;
    }
    const int id = s.tabs[index].id;
    if (modifiers & Qt::ShiftModifier) { // a range; with Ctrl it adds to what is picked
        int from = indexOfId(side, s.anchor);
        if (from < 0 || s.selected.isEmpty()) {
            from = s.current;
            s.anchor = s.tabs[from].id;
        }
        if (!(modifiers & Qt::ControlModifier)) {
            s.selected.clear();
        }
        for (int i = qMin(from, index); i <= qMax(from, index); ++i) {
            if (isShown(side, i)) {
                s.selected.insert(s.tabs[i].id);
            }
        }
    } else { // Ctrl: toggle one; the current tab is part of a new selection
        if (s.selected.isEmpty()) {
            s.selected.insert(s.tabs[s.current].id);
            if (index != s.current) {
                s.selected.insert(id);
            }
        } else if (!s.selected.remove(id)) {
            s.selected.insert(id);
        }
        s.anchor = id;
    }
    later();
}

void ViewTabs::selectAll(int side)
{
    Side &s = m_side[side];
    for (int i = 0; i < s.tabs.size(); ++i) {
        if (isShown(side, i)) {
            s.selected.insert(s.tabs[i].id);
        }
    }
    later();
}

void ViewTabs::duplicate(int side, int id)
{
    const int at = indexOfId(side, id);
    if (at >= 0 && m_side[side].host) {
        Tab copy = m_side[side].tabs[at];
        copy.pinned = false;
        insert(side, at + 1, copy, true);
    }
}

void ViewTabs::activateSide(int side)
{
    if (m_side[side].host) {
        m_host.activate(m_side[side].host);
    }
}

int ViewTabs::closeButtonAt(int side, const QPoint &pos) const
{
    const Side &s = m_side[side];
    if (!m_host.closeButtons() || !canClose(side)) {
        return -1;
    }
    int index = -1;
    QRect card;
    if (s.bar) {
        index = s.bar->tabAt(pos);
        card = barCard(s.bar->tabRect(index));
    } else if (s.list) {
        if (const QListWidgetItem *item = s.list->itemAt(pos)) {
            index = s.list->row(item);
            card = rowCard(s.list->visualItemRect(item));
        }
    }
    const bool shown = index >= 0 && index < s.tabs.size() && !s.tabs[index].pinned;
    return shown && closeRect(card).contains(pos) ? index : -1;
}

void ViewTabs::clearSelection(int side)
{
    if (!m_side[side].selected.isEmpty()) {
        m_side[side].selected.clear();
        later();
    }
}

// The menu acts on one tab, on the picked tabs if it is opened on one of them,
// or on all of them if it is opened on empty space.
void ViewTabs::showMenu(int side, int index, const QPoint &globalPos)
{
    Side &s = m_side[side];
    const bool onTab = index >= 0 && index < s.tabs.size();
    const int clicked = onTab ? s.tabs[index].id : 0;
    if (onTab && !s.selected.contains(clicked)) {
        clearSelection(side);
    }
    QList<int> ids;
    QList<Tab> targets;
    for (const Tab &tab : std::as_const(s.tabs)) {
        if (!onTab || tab.id == clicked || (s.selected.contains(clicked) && s.selected.contains(tab.id))) {
            ids << tab.id;
            targets << tab;
        }
    }
    if (targets.isEmpty()) {
        return;
    }
    const bool many = targets.size() > 1;
    const Tab first = targets.first();
    const bool allPinned = std::all_of(targets.cbegin(), targets.cend(), [](const Tab &t) {
        return t.pinned;
    });
    const bool allLocked = std::all_of(targets.cbegin(), targets.cend(), [](const Tab &t) {
        return t.locked;
    });
    const bool sameColor = std::all_of(targets.cbegin(), targets.cend(), [&](const Tab &t) {
        return t.color == first.color;
    });
    const int unpinned = std::count_if(targets.cbegin(), targets.cend(), [](const Tab &t) {
        return !t.pinned;
    });
    // A lone tab has nowhere to go. Removing all of several leaves a fresh one.
    const bool several = s.tabs.size() > 1;

    // What "Close Other / Before / After" would close.
    QList<int> others, before, after;
    const int low = indexOfId(side, ids.first());
    const int high = indexOfId(side, ids.last());
    for (int i = 0; i < s.tabs.size(); ++i) {
        const Tab &tab = s.tabs[i];
        if (tab.pinned) {
            continue;
        }
        if (!ids.contains(tab.id)) {
            others << tab.id;
        }
        if (i < low) {
            before << tab.id;
        }
        if (i > high) {
            after << tab.id;
        }
    }

    // Owned by the window, not the panel, which can be rebuilt while the menu is open.
    QMenu menu(s.host ? s.host->window() : nullptr);
    auto add = [](QMenu *to, const char *icon, const QString &text, bool enabled = true) {
        QAction *action = to->addAction(QIcon::fromTheme(QString::fromLatin1(icon)), text);
        action->setEnabled(enabled);
        return action;
    };
    auto label = [many](const QString &one, const QString &several) {
      return many ? several : one;
    };

    QAction *newTab = add(&menu, "tab-new", i18nc("@action:inmenu", "New Tab"));
    QAction *detachTab = add(&menu, "tab-detach",
                             label(i18nc("@action:inmenu", "Detach Tab"),
                                   i18nc("@action:inmenu", "Detach Tabs")),
                             several);
    QAction *duplicateIt =
        add(&menu, "tab-duplicate",
            label(i18nc("@action:inmenu", "Duplicate Tab"),
                  i18nc("@action:inmenu", "Duplicate Tabs")));
    QAction *copyOver =
        add(&menu, "view-split-left-right",
            i18nc("@action:inmenu", "Duplicate to Other Panel"));
    QAction *pin = add(&menu, "window-pin",
                       allPinned ? label(i18nc("@action:inmenu", "Unpin Tab"),
                                         i18nc("@action:inmenu", "Unpin Tabs"))
                                 : label(i18nc("@action:inmenu", "Pin Tab"),
                                         i18nc("@action:inmenu", "Pin Tabs")));
    QAction *undo =
        add(&menu, "edit-undo", i18nc("@action:inmenu", "Undo Close Tab"),
            !s.closed.isEmpty());
    menu.addSeparator();
    QAction *rename =
        add(&menu, "edit-rename", i18nc("@action:inmenu", "Rename Tab"), !many);
    QAction *lock =
        add(&menu, "object-locked",
            allLocked ? label(i18nc("@action:inmenu", "Unlock Tab"),
                              i18nc("@action:inmenu", "Unlock Tabs"))
                      : label(i18nc("@action:inmenu", "Lock Tab"),
                              i18nc("@action:inmenu", "Lock Tabs")));
    QMenu *colorMenu =
        menu.addMenu(QIcon::fromTheme(QStringLiteral("color-management")),
                     i18nc("@title:menu", "Tab Color"));
    QList<QAction *> colors;
    const FolderLabels *labels = FolderLabels::instance();
    QList<FolderLabels::Style> choices = labels->tabColorStyles();
    choices.prepend(
        {QString(), i18nc("@item:inmenu no tab color", "None"), QString()});
    for (const FolderLabels::Style &choice : std::as_const(choices)) {
        QAction *action = colorMenu->addAction(QString(choice.name).replace(QLatin1Char('&'), QLatin1String("&&")));
        action->setData(choice.id);
        action->setCheckable(true);
        // a tab whose color was removed counts as having none
        action->setChecked(sameColor && (labels->tabColor(first.color).isEmpty() ? choice.id.isEmpty() : first.color == choice.id));
        if (!choice.look.isEmpty()) {
            QPixmap swatch(CloseSize, CloseSize);
            swatch.fill(QColor(choice.look));
            action->setIcon(QIcon(swatch));
        }
        colors << action;
    }
    QAction *move =
        add(&menu, "exchange-positions",
            i18nc("@action:inmenu", "Move to Other Panel"), several);
    QList<QAction *> sorts;
    if (many) {
      QMenu *sortMenu =
          menu.addMenu(QIcon::fromTheme(QStringLiteral("view-sort")),
                       i18nc("@title:menu", "Sort Tabs"));
      for (const QString &key :
           {i18nc("@action:inmenu sort tabs", "By Title"),
            i18nc("@action:inmenu sort tabs", "By File Path"),
            i18nc("@action:inmenu sort tabs", "By Access Time"),
            i18nc("@action:inmenu sort tabs", "By Color")}) {
        sorts << sortMenu->addAction(key);
      }
    }
    menu.addSeparator();
    QAction *closeOthers =
        add(&menu, "tab-close-other",
            i18nc("@action:inmenu", "Close Other Tabs"), !others.isEmpty());
    QAction *closeBefore =
        add(&menu, "go-previous", i18nc("@action:inmenu", "Close Tabs Before"),
            !before.isEmpty());
    QAction *closeAfter =
        add(&menu, "go-next", i18nc("@action:inmenu", "Close Tabs After"),
            !after.isEmpty());
    QAction *closeIt = add(&menu, "tab-close",
                           label(i18nc("@action:inmenu", "Close Tab"),
                                 i18nc("@action:inmenu", "Close Tabs")),
                           canClose(side) && unpinned > 0);

    // The column is a panel too, also when its header is not shown
    if (s.vertical) {
      menu.addSeparator();
      menu.addActions(m_host.columnActions(side));
    }

    QAction *chosen = menu.exec(globalPos);
    if (!chosen || !s.host || m_host.columnActions(side).contains(chosen)) {
      return;
    }
    // Things may have changed while the menu was open: work with ids from here on.
    if (chosen == newTab) {
        insert(side, s.tabs.size(), Tab{0, m_host.url(s.host), {}, {}, false, false}, true);
    } else if (chosen == undo) {
        if (!s.closed.isEmpty()) {
            insert(side, s.tabs.size(), s.closed.takeLast(), true);
        }
    } else if (sorts.contains(chosen)) {
        sort(side, ids, sorts.indexOf(chosen));
    } else if (chosen == detachTab) {
        detach(side, ids);
    } else if (chosen == duplicateIt) {
        int at = indexOfId(side, ids.last()) + 1;
        for (Tab copy : std::as_const(targets)) {
            copy.pinned = false;
            insert(side, at++, copy, !many);
        }
    } else if (chosen == copyOver) {
        toOther(side, ids, true);
    } else if (chosen == move) {
        toOther(side, ids, false);
    } else if (chosen == pin) {
        // Unpinning goes backwards so the tabs keep their order.
        for (int i = 0; i < ids.size(); ++i) {
            const int at = indexOfId(side, ids[allPinned ? ids.size() - 1 - i : i]);
            if (at >= 0 && s.tabs[at].pinned == allPinned) {
                setPinned(side, at, !allPinned);
            }
        }
    } else if (chosen == rename) {
        bool ok = false;
        const QString name = QInputDialog::getText(
            s.host->window(), i18nc("@title:window", "Rename Tab"),
            i18nc("@label:textbox", "New name (leave empty to reset):"),
            QLineEdit::Normal, title(first), &ok);
        const int at = indexOfId(side, first.id);
        if (ok && at >= 0) {
            s.tabs[at].name = name.trimmed();
        }
    } else if (chosen == lock || colors.contains(chosen)) {
        for (Tab &tab : s.tabs) {
            if (!ids.contains(tab.id)) {
                continue;
            }
            if (chosen == lock) {
                tab.locked = !allLocked;
                tab.keepsSearch = tab.locked && isSearch(tab.url);
            } else {
                tab.color = chosen->data().toString();
            }
        }
    } else if (chosen == closeIt) {
        closeTabs(side, ids);
    } else if (chosen == closeOthers) {
        closeTabs(side, others);
    } else if (chosen == closeBefore) {
        closeTabs(side, before);
    } else if (chosen == closeAfter) {
        closeTabs(side, after);
    }
    save();
    later();
}

bool ViewTabs::eventFilter(QObject *watched, QEvent *event)
{
    for (int side = 0; side < SideCount; ++side) {
        Side &s = m_side[side];
        if (s.search && watched == s.search) {
            if (event->type() == QEvent::FocusIn && side != m_host.activeSide()) {
                activateSide(side);
                QTimer::singleShot(0, s.search.data(), qOverload<>(&QWidget::setFocus)); // activating focuses the view
            } else if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)
                       && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
                if (event->type() == QEvent::ShortcutOverride) {
                    event->accept();
                } else {
                    s.search->clear();
                    if (s.host) {
                        s.host->setFocus();
                    }
                }
                return true;
            }
            return false;
        }
        // A widget being destroyed still sends events, but is no longer a list or a bar.
        const auto owner = qobject_cast<QListWidget *>(watched->parent());
        const bool isList = owner && s.list && owner == s.list && watched == owner->viewport();
        const bool isBar = qobject_cast<QTabBar *>(watched) && s.bar && watched == s.bar;
        const bool isListFrame = qobject_cast<QListWidget *>(watched) && s.list && watched == s.list; // gets the keyboard
        if (!isList && !isBar && !isListFrame && watched != s.panel) {
            continue;
        }
        if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
            auto key = static_cast<QKeyEvent *>(event);
            const bool all = key->matches(QKeySequence::SelectAll);
            const bool escape = key->key() == Qt::Key_Escape && !s.selected.isEmpty();
            if (!all && !escape) {
                return false;
            }
            if (event->type() == QEvent::ShortcutOverride) {
                event->accept(); // the window's "Select All" is for files
            } else if (all) {
                selectAll(side);
            } else {
                clearSelection(side);
            }
            return true;
        }
        if (event->type() == QEvent::FocusOut) { // clicking elsewhere drops the picks
            const auto reason = static_cast<QFocusEvent *>(event)->reason();
            if (reason != Qt::PopupFocusReason && reason != Qt::ActiveWindowFocusReason) {
                clearSelection(side);
            }
            return false;
        }
        if (isListFrame) {
            return false;
        }
        if (isList || isBar) { // keep track of the pointer for the close buttons
            QWidget *widget = static_cast<QWidget *>(watched);
            if (event->type() == QEvent::MouseMove) {
                widget->setProperty("hover", static_cast<QMouseEvent *>(event)->position().toPoint());
                widget->update();
                return m_pressedClose != 0; // no drag-selecting from a close button
            }
            if (event->type() == QEvent::Enter) {
                widget->setProperty("hover", static_cast<QEnterEvent *>(event)->position().toPoint());
                widget->update();
            } else if (event->type() == QEvent::Leave) {
                widget->setProperty("hover", QVariant());
                widget->update();
            }
        }
        if (event->type() == QEvent::ContextMenu) {
            activateSide(side);
            auto context = static_cast<QContextMenuEvent *>(event);
            int index = -1;
            if (isList) {
                index = s.list->row(s.list->itemAt(context->pos()));
            } else if (isBar) {
                index = s.bar->tabAt(context->pos());
            }
            const QPoint at = context->globalPos();
            const int id = index >= 0 && index < s.tabs.size() ? s.tabs[index].id : 0;
            QTimer::singleShot(0, this, [this, side, id, at] {
                showMenu(side, indexOfId(side, id), at);
            });
            return true;
        }
        const auto type = event->type();
        if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease && type != QEvent::MouseButtonDblClick) {
            return false;
        }
        auto mouse = static_cast<QMouseEvent *>(event);
        const QPoint pos = mouse->position().toPoint();
        // A click anywhere on a panel's tabs makes that side the active one. This comes
        // first because activating moves the keyboard to the view.
        if (type == QEvent::MouseButtonPress) {
            activateSide(side);
        }
        QWidget *keyboard = s.list ? static_cast<QWidget *>(s.list) : static_cast<QWidget *>(s.bar);
        int tabUnderMouse = -1;
        if (isBar) {
            tabUnderMouse = s.bar->tabAt(pos);
        } else if (isList) {
            tabUnderMouse = s.list->row(s.list->itemAt(pos));
        }
        if (mouse->button() == Qt::RightButton) {
            event->accept(); // Qt only opens the menu after an accepted click
            return true; // and the menu must not switch tabs
        }
        if (type == QEvent::MouseButtonDblClick && mouse->button() == Qt::LeftButton && (isList || isBar)
            && !(mouse->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) && tabUnderMouse >= 0 && tabUnderMouse < s.tabs.size()
            && closeButtonAt(side, pos) < 0 && m_host.duplicateOnDoubleClick()) {
            m_swallowRelease = true;
            QTimer::singleShot(0, this, [this, side, id = s.tabs[tabUnderMouse].id] {
                duplicate(side, id);
            });
            return true;
        }
        if (mouse->button() == Qt::LeftButton) {
            if (type == QEvent::MouseButtonRelease && m_swallowRelease) {
                m_swallowRelease = false;
                return true;
            }
            if (type != QEvent::MouseButtonRelease) {
                const auto modifiers = mouse->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
                if (tabUnderMouse < 0 || modifiers) {
                    m_swallowRelease = true;
                    if (type == QEvent::MouseButtonDblClick) {
                        return true; // the press before it already counted
                    }
                    keyboard->setFocus(Qt::MouseFocusReason); // Ctrl+A and Esc now mean tabs
                    if (tabUnderMouse < 0) {
                        clearSelection(side);
                    } else {
                        select(side, tabUnderMouse, modifiers);
                    }
                    return true;
                }
                clearSelection(side);
                s.anchor = s.tabs.value(tabUnderMouse).id;
            }
        }
        if (!isList && !isBar) {
            return false;
        }
        if (mouse->button() == Qt::MiddleButton) {
            if (type == QEvent::MouseButtonRelease) {
                close(side, tabUnderMouse);
            }
            return true;
        }
        if (mouse->button() == Qt::LeftButton) {
            // Handled here so that clicking the close button doesn't switch to the tab first.
            QWidget *widget = static_cast<QWidget *>(watched);
            const int button = closeButtonAt(side, pos);
            if (type != QEvent::MouseButtonRelease && button >= 0) {
                m_pressedClose = s.tabs[button].id;
                widget->setProperty("press", pos);
                widget->setProperty("hover", pos);
                widget->update();
                return true;
            }
            if (type == QEvent::MouseButtonRelease && m_pressedClose) {
                const int pressed = std::exchange(m_pressedClose, 0);
                widget->setProperty("press", QVariant());
                widget->update();
                if (button >= 0 && s.tabs[button].id == pressed) {
                    close(side, button);
                }
                return true;
            }
        }
        return false;
    }
    return QObject::eventFilter(watched, event);
}
