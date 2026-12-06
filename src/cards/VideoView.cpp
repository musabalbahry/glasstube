// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "cards/VideoView.h"

#include "cards/CardMenu.h"
#include "cards/CardPreview.h"
#include "cards/CardSize.h"
#include "cards/VideoDelegate.h"
#include "cards/VideoModel.h"
#include "comments/CommentsDialog.h"
#include "downloads/DownloadDialog.h"
#include "folders/PlaylistFolder.h"
#include "library/Library.h"
#include "library/SaveMenu.h"
#include "media/Thumbnails.h"
#include "settings/Settings.h"
#include "shorts/ShortsView.h"
#include "theme/FrameClock.h"
#include "theme/Glyphs.h"
#include "theme/Hero.h"
#include "theme/Metrics.h"
#include "transcripts/TranscriptMenu.h"
#include "transcripts/Transcripts.h"
#include "widgets/SeeThrough.h"
#include "youtube/Engine.h"
#include "youtube/StreamResolver.h"
#include "youtube/YouTube.h"

#include <QAbstractButton>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextLayout>
#include <QTimer>

#include <cmath>

using namespace Qt::StringLiterals;

static QPointer<VideoView> s_returnTo; // Where Enter was pressed, and on which card
static int s_returnRow = -1;

VideoView::VideoView(Layout layout, QWidget *parent)
    : QListView(parent)
    , m_layout(layout)
{
    seeThrough(this);
    setMouseTracking(true);
    setVerticalScrollMode(ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setUniformItemSizes(true);
    setItemDelegate(new VideoDelegate(layout, this));
    if (layout != Compact) {
        setViewMode(IconMode);
        setMovement(Static);
        setResizeMode(Adjust);
    }
    m_hover = new QTimer(this); // resting on a card for a moment: it will probably be opened
    m_hover->setSingleShot(true);
    m_hover->setInterval(120);
    connect(m_hover, &QTimer::timeout, this, [this] {
        const Video v = m_hovered.data(VideoModel::VideoRole).value<Video>();
        if (v.kind == Video::Video_ && !v.live && Engine::live())
            StreamResolver::self().prefetchMedia(v.id, 1080);
    });
    m_preview = new QTimer(this); // and then it plays, silently
    m_preview->setSingleShot(true);
    m_preview->setInterval(420);
    connect(m_preview, &QTimer::timeout, this, [this] {
        if (m_hovered.isValid() && m_layout != People && m_layout != Portrait && isVisible() && !property("noPreview").toBool())
            CardPreview::self().start(this, m_hovered);
    });
    for (auto *bar : {verticalScrollBar(), horizontalScrollBar()})
        connect(bar, &QScrollBar::valueChanged, this, [this] {
            if (m_menu)
                m_menu->leave();
        });
    verticalScrollBar()->setSingleStep(40);
    m_ahead = new QTimer(this); // what is just off screen, once this has settled
    m_ahead->setSingleShot(true);
    m_ahead->setInterval(140);
    connect(m_ahead, &QTimer::timeout, this, &VideoView::lookAhead);
    for (auto *bar : {verticalScrollBar(), horizontalScrollBar()}) {
        connect(bar, &QScrollBar::valueChanged, m_ahead, qOverload<>(&QTimer::start));
        connect(bar, &QScrollBar::rangeChanged, m_ahead, qOverload<>(&QTimer::start));
    }
    // Pictures come in bursts: drawn once a frame, and only where one can see them.
    auto *redraw = new QTimer(this);
    redraw->setSingleShot(true);
    redraw->setInterval(16);
    connect(redraw, &QTimer::timeout, viewport(), qOverload<>(&QWidget::update));
    connect(&Thumbnails::self(), &Thumbnails::arrived, this, [this, redraw] {
        if (!redraw->isActive() && isVisible() && !visibleRegion().isEmpty())
            redraw->start();
    });
    connect(&CardSize::self(), &CardSize::changed, this, [this] {
        fit();
        scheduleDelayedItemsLayout();
    });
}

/// Pictures of the cards one gets to next: a page further down, or to the side.
void VideoView::lookAhead()
{
    const auto *m = qobject_cast<VideoModel *>(model());
    if (!m || !isVisible() || m_layout == People)
        return;
    const QRect seen = visibleRegion().boundingRect();
    if (seen.isEmpty())
        return;
    const QRect near = seen.adjusted(0, -seen.height() / 2, m_shelf ? seen.width() : 0, qMax(seen.height(), 400));
    int n = 0;
    for (int i = 0; i < m->rowCount() && n < 48; ++i)
        if (const QRect r = visualRect(m->index(i, 0)); near.intersects(r)) {
            Thumbnails::self().expect(m->videos()[i]);
            ++n;
        }
}

void VideoView::fit()
{
    const QFontMetrics fm(font());
    if (m_layout != Compact) {
        const int avail = width() - (m_fit ? 1 : verticalScrollBar()->sizeHint().width() + 4);
        const int person = int(Metrics::px(132) * qBound(0.75, Metrics::cardScale(), 1.6));
        const int columns = m_layout == People ? qMax(1, avail / person) : Metrics::columns(avail, m_layout == Portrait, Metrics::cardScale());
        const int w = m_layout == People ? qMin(person, avail) : avail / columns; // people stay close together
        const QSize cell = m_layout == People ? QSize(w, w * 5 / 8 + fm.height() * 3 + 22)
            : m_layout == Grid                ? QSize(w, (w - 16) * 9 / 16 + fm.height() * 4 + 34)
                                              : QSize(w, (w - 16) * 16 / 9 + fm.height() * 3 + 30);
        if (gridSize() != cell)
            setGridSize(cell);
    }
    if (m_shelf) {
        setFixedHeight(gridSize().height() + 2);
    } else if (m_fit && model()) {
        const int n = model()->rowCount();
        const int columns = m_layout == Compact ? 1 : qMax(1, (width() - 1) / qMax(1, gridSize().width()));
        const int cell = m_layout == Compact ? (n ? sizeHintForRow(0) : 0) : gridSize().height();
        const int h = (n + columns - 1) / columns * cell + 2;
        if (height() != h)
            setFixedHeight(h);
    }
}

void VideoView::setFitContents(bool on)
{
    m_fit = on;
    setVerticalScrollBarPolicy(on ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    refit();
}

void VideoView::refit()
{
    fit();
}

void VideoView::setShelf(bool on)
{
    m_shelf = on;
    setWrapping(!on);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollMode(ScrollPerPixel);
    m_fit = true;
    fit();
}

/// A page to the side, gliding.
void VideoView::slide(int direction)
{
    auto *bar = horizontalScrollBar();
    const int cell = qMax(1, gridSize().width()), page = qMax(1, width() / cell) * cell;
    m_slide.snap(bar->value());
    m_slide.target = qBound(0, (bar->value() + direction * page + cell / 2) / cell * cell, bar->maximum());
    FrameClock::self().run(bar, [this, bar](double dt) {
        const bool more = m_slide.step(dt);
        bar->setValue(qRound(m_slide.value));
        return more;
    });
}

void VideoView::setModel(QAbstractItemModel *m)
{
    QListView::setModel(m);
    connect(m, &QAbstractItemModel::modelReset, this, &VideoView::refit);
    connect(m, &QAbstractItemModel::rowsInserted, this, &VideoView::refit);
    connect(m, &QAbstractItemModel::rowsInserted, this, [this](const QModelIndex &, int first) {
        m_ahead->start();
        if (m_born.isEmpty() || first > m_born.last().first + 20)
            m_born << qMakePair(first, 0.0);
        animate();
    });
    connect(m, &QAbstractItemModel::modelReset, this, [this] {
        m_born = {qMakePair(0, 0.0)};
        animate();
    });
    if (m->rowCount()) { // cards that came with the model fade in too; without the clock running they would stay unseen
        m_born = {qMakePair(0, 0.0)};
        animate();
    }
    connect(m, &QAbstractItemModel::rowsRemoved, this, &VideoView::refit);
    if (auto *v = qobject_cast<VideoModel *>(m); v && v->flags({}) & Qt::ItemIsDropEnabled) {
        setDragDropMode(InternalMove);
        setDefaultDropAction(Qt::MoveAction);
        setDropIndicatorShown(true);
    }
}

void VideoView::wheelEvent(QWheelEvent *e)
{
    if (e->modifiers() & Qt::ControlModifier) {
        if (e->angleDelta().y())
            CardSize::self().change(e->angleDelta().y() > 0 ? 1.08 : 1 / 1.08);
        e->accept();
        return;
    }
    if (m_shelf) { // sideways here, up and down for the page
        const QPoint d = e->angleDelta();
        const int dx = d.x() ? d.x() : e->modifiers() & Qt::ShiftModifier ? d.y() : 0;
        if (dx) {
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - (e->pixelDelta().x() ? e->pixelDelta().x() : dx));
            e->accept();
            return;
        }
    }
    m_fit ? e->ignore() : QListView::wheelEvent(e); // let the page scroll
}

void VideoView::currentChanged(const QModelIndex &now, const QModelIndex &before)
{
    QListView::currentChanged(now, before);
    if (m_keyboard && hasFocus())
        rise(now);
    if (!m_fit || !now.isValid())
        return;
    for (QWidget *w = parentWidget(); w; w = w->parentWidget())
        if (auto *area = qobject_cast<QScrollArea *>(w)) {
            const QRect r = visualRect(now);
            const QPoint c = viewport()->mapTo(area->widget(), r.center());
            area->ensureVisible(c.x(), c.y(), 0, r.height() / 2);
            return;
        }
}

void VideoView::resizeEvent(QResizeEvent *e)
{
    fit();
    QListView::resizeEvent(e);
    if (m_layout == Compact)
        scheduleDelayedItemsLayout();
}

void VideoView::mouseMoveEvent(QMouseEvent *e)
{
    QListView::mouseMoveEvent(e);
    m_keyboard = false; // the pointer has it again
    m_preview->setInterval(420);
    const QModelIndex i = indexAt(e->position().toPoint());
    if (i == m_hovered)
        CardPreview::self().hover(e->position().toPoint());
    if (i.isValid()) {
        const QRect r = visualRect(i);
        m_tiltX.target = qBound(-1.0, 2 * (e->position().x() - r.left()) / qMax(1, r.width()) - 1, 1.0);
        m_tiltY.target = qBound(-1.0, 2 * (e->position().y() - r.top()) / qMax(1, r.height()) - 1, 1.0);
        animate();
    }
    if (i != m_hovered) {
        leaveHover();
        m_hovered = i;
        m_lift.target = i.isValid() ? 1 : 0;
        animate();
        i.isValid() ? m_hover->start() : m_hover->stop();
        i.isValid() ? m_preview->start() : m_preview->stop();
    }
    if (m_layout != People && !property("noMenu").toBool()) {
        if (!m_menu)
            m_menu = new CardMenu(this);
        m_menu->showFor(i);
    }
}

void VideoView::leaveEvent(QEvent *e)
{
    QListView::leaveEvent(e);
    if (m_keyboard) // the risen card is the keyboard's; the pointer leaving changes nothing
        return;
    m_hover->stop();
    leaveHover();
    animate();
}

void VideoView::leaveHover()
{
    m_preview->stop();
    if (m_menu)
        m_menu->leave();
    if (m_hovered.isValid())
        CardPreview::self().stop();
    m_fallen = m_hovered; // the card left behind sinks on its own
    m_fall.snap(m_lift.value);
    m_fall.target = 0;
    m_lift.snap(0);
    m_tiltX.target = m_tiltY.target = 0;
    m_hovered = QModelIndex();
}

// The card the keyboard is on rises like the one under the pointer, and after a second of
// rest its preview plays.
void VideoView::rise(const QModelIndex &i)
{
    if (i == m_hovered && m_lift.target == 1)
        return;
    leaveHover();
    m_hovered = i;
    m_lift.target = i.isValid() ? 1 : 0;
    animate();
    if (i.isValid()) {
        m_hover->start();
        m_preview->start();
    }
}

void VideoView::takeKeyboard(const QModelIndex &i)
{
    m_keyboard = true;
    m_preview->setInterval(1000);
    setFocus(Qt::OtherFocusReason);
    if (currentIndex() != i)
        setCurrentIndex(i);
    rise(i);
    // currentChanged() only scrolls when the card changed
    if (m_fit && i.isValid())
        for (QWidget *w = parentWidget(); w; w = w->parentWidget())
            if (auto *area = qobject_cast<QScrollArea *>(w)) {
                const QRect r = visualRect(i);
                const QPoint c = viewport()->mapTo(area->widget(), r.center());
                area->ensureVisible(c.x(), c.y(), 0, r.height() / 2 + 40);
                break;
            }
}

void VideoView::focusInEvent(QFocusEvent *e)
{
    QListView::focusInEvent(e);
    if ((e->reason() == Qt::TabFocusReason || e->reason() == Qt::BacktabFocusReason) && model() && model()->rowCount() > 0) {
        m_keyboard = true;
        m_preview->setInterval(1000);
        const QModelIndex i = currentIndex().isValid() ? currentIndex() : model()->index(e->reason() == Qt::TabFocusReason ? 0 : model()->rowCount() - 1, 0);
        if (currentIndex() != i)
            setCurrentIndex(i);
        rise(i);
    }
}

void VideoView::showEvent(QShowEvent *e)
{
    QListView::showEvent(e);
    if (s_returnTo != this)
        return;
    s_returnTo = nullptr;
    QTimer::singleShot(0, this, [this, row = s_returnRow] { // once the page is laid out
        if (isVisible() && model() && model()->rowCount() > 0)
            takeKeyboard(model()->index(qBound(0, row, model()->rowCount() - 1), 0));
    });
}

void VideoView::focusOutEvent(QFocusEvent *e)
{
    QListView::focusOutEvent(e);
    if (m_keyboard && e->reason() != Qt::PopupFocusReason && e->reason() != Qt::ActiveWindowFocusReason) {
        m_keyboard = false;
        m_hover->stop();
        leaveHover();
        animate();
    }
}

/// Every list of cards on the page `w` is on: the nearest scrolling page around it, else its window.
static QList<VideoView *> listsOnPageOf(const QWidget *w)
{
    const QWidget *root = w->window();
    for (const QWidget *p = w->parentWidget(); p; p = p->parentWidget())
        if (auto *area = qobject_cast<const QScrollArea *>(p); area && area->widget()) {
            root = area->widget();
            break;
        }
    QList<VideoView *> out;
    for (VideoView *o : root->findChildren<VideoView *>())
        if (o->isVisibleTo(root) && o->isEnabled() && o->model() && o->model()->rowCount() > 0)
            out << o;
    return out;
}

// "Show More" under a list of cards is a stop of its own between two lists.
namespace
{
int s_column = 0; // where the keyboard's column is on the screen, kept while it is on a button

/// In `best`'s row nearest to where the keyboard comes from, the card closest to straight above or below.
bool landOn(VideoView *best, int dy, int x)
{
    const int n = best->model()->rowCount();
    const int edgeRow = dy > 0 ? 0 : n - 1;
    const int rowY = best->visualRect(best->model()->index(edgeRow, 0)).center().y();
    QModelIndex to;
    int off = 0;
    for (int k = edgeRow; k >= 0 && k < n; k += dy) {
        const QModelIndex i = best->model()->index(k, 0);
        const QRect r = best->visualRect(i);
        if (qAbs(r.center().y() - rowY) > r.height() / 2)
            break;
        const int d = qAbs(best->viewport()->mapToGlobal(r.center()).x() - x);
        if (!to.isValid() || d < off) {
            to = i;
            off = d;
        }
    }
    if (!to.isValid())
        return false;
    best->takeKeyboard(to);
    return true;
}

QRect onScreen(const QWidget *w)
{
    return {w->mapToGlobal(QPoint(0, 0)), w->size()};
}

/// The nearest list of cards above (dy < 0) or below a place on the screen, among those on the page of `near`.
VideoView *nextList(const QList<VideoView *> &lists, const VideoView *self, int dy, const QPoint &from, bool sameColumn)
{
    VideoView *best = nullptr;
    int bestGap = 0;
    for (VideoView *o : lists) {
        if (o == self)
            continue;
        const QRect g = onScreen(o);
        const int gap = dy > 0 ? g.top() - from.y() : from.y() - g.bottom();
        if (gap > 0 && (!sameColumn || (g.left() <= from.x() && g.right() >= from.x())) && (!best || gap < bestGap)) {
            best = o;
            bestGap = gap;
        }
    }
    return best;
}

/// On a button reached with the arrows: Up and Down go on to the cards, Enter presses it.
class ButtonKeys : public QObject
{
public:
    using QObject::QObject;
    static ButtonKeys &self()
    {
        static ButtonKeys k;
        return k;
    }
    bool eventFilter(QObject *o, QEvent *e) override
    {
        auto *b = qobject_cast<QAbstractButton *>(o);
        if (!b || e->type() != QEvent::KeyPress)
            return false;
        const QList<VideoView *> lists = listsOnPageOf(b);
        const QPoint from(s_column, onScreen(b).center().y());
        switch (static_cast<QKeyEvent *>(e)->key()) {
        case Qt::Key_Up:
        case Qt::Key_Down: { // an arrow never leaves the cards by itself, so it counts as used either way
            const int dy = static_cast<QKeyEvent *>(e)->key() == Qt::Key_Down ? 1 : -1;
            if (VideoView *v = nextList(lists, nullptr, dy, from, false))
                landOn(v, dy, s_column);
            return true;
        }
        case Qt::Key_Return:
        case Qt::Key_Enter:
            pressFor(b, nextList(lists, nullptr, -1, from, false));
            return true;
        case Qt::Key_Escape:
            b->clearFocus();
            return true;
        default:
            return false;
        }
    }

private:
    /// Presses "Show More" for the list above it. The button turns itself off while it loads and would hand the
    /// keyboard to whatever comes next, so the keyboard waits on the list's last card and goes to the first new
    /// one when the cards arrive.
    static void pressFor(QAbstractButton *b, VideoView *above)
    {
        if (above) {
            const int before = above->model()->rowCount();
            QObject::connect(
                above->model(), &QAbstractItemModel::rowsInserted, above,
                [above, before] {
                    if (above->model()->rowCount() > before)
                        above->takeKeyboard(above->model()->index(before, 0));
                },
                Qt::SingleShotConnection);
            above->takeKeyboard(above->model()->index(before - 1, 0));
        }
        b->click();
    }
};
}

bool VideoView::crossTo(int dy)
{
    const QPoint here = viewport()->mapToGlobal(visualRect(currentIndex()).center());
    VideoView *best = nextList(listsOnPageOf(this), this, dy, here, true);
    // a button with words between this list and the next, placed beside them in the page ("Show More")
    QAbstractButton *stop = nullptr;
    const QRect mine = onScreen(this);
    if (parentWidget())
        for (QAbstractButton *b : parentWidget()->findChildren<QAbstractButton *>(Qt::FindDirectChildrenOnly)) {
            if (!b->isVisible() || !b->isEnabled() || b->text().isEmpty())
                continue;
            const QRect g = onScreen(b);
            const bool beyond = dy > 0 ? g.top() >= mine.bottom() - 2 : g.bottom() <= mine.top() + 2;
            const bool before = !best || (dy > 0 ? g.top() < onScreen(best).top() : g.bottom() > onScreen(best).bottom());
            if (beyond && before && (!stop || (dy > 0 ? g.top() < onScreen(stop).top() : g.bottom() > onScreen(stop).bottom())))
                stop = b;
        }
    if (stop) {
        s_column = here.x();
        if (!stop->property("cardKeys").toBool()) {
            stop->setProperty("cardKeys", true);
            stop->installEventFilter(&ButtonKeys::self());
        }
        stop->setFocus(Qt::TabFocusReason); // shows the focus frame
        for (QWidget *w = parentWidget(); w; w = w->parentWidget())
            if (auto *area = qobject_cast<QScrollArea *>(w)) {
                area->ensureWidgetVisible(stop, 0, 60);
                break;
            }
        return true;
    }
    return best && landOn(best, dy, here.x());
}

VideoView *VideoView::firstIn(QWidget *page)
{
    VideoView *first = nullptr;
    QPoint at;
    for (VideoView *o : page->findChildren<VideoView *>()) {
        if (!o->isVisibleTo(page) || !o->model() || o->model()->rowCount() == 0 || o->visibleRegion().isEmpty())
            continue;
        const QPoint p = o->mapTo(page, QPoint(0, 0));
        if (!first || p.y() < at.y() || (p.y() == at.y() && p.x() < at.x())) {
            first = o;
            at = p;
        }
    }
    return first;
}

double VideoView::lift(const QModelIndex &i) const
{
    return i == m_hovered ? m_lift.value : i == m_fallen ? m_fall.value : 0;
}

double VideoView::appeared(const QModelIndex &i) const
{
    if (m_born.isEmpty() || FrameClock::speed() == 0)
        return 1;
    for (auto it = m_born.crbegin(); it != m_born.crend(); ++it)
        if (i.row() >= it->first) {
            const double t = (it->second - qMin(i.row() - it->first, 14) * 0.028) / 0.34;
            return t >= 1 ? 1 : t <= 0 ? 0 : 1 - std::pow(1 - t, 3);
        }
    return 1;
}

void VideoView::animate()
{
    FrameClock::self().run(this, [this](double dt) {
        bool more = m_lift.step(dt);
        more |= m_fall.step(dt);
        more |= m_tiltX.step(dt);
        more |= m_tiltY.step(dt);
        more |= m_press.step(dt);
        bool whole = false;
        for (auto &b : m_born)
            b.second += dt;
        if (!m_born.isEmpty()) {
            whole = more = true;
            if (m_born.last().second > 0.9)
                m_born.clear();
        }
        if (m_waiting) {
            m_waiting = false; // painting sets it again while pictures are missing
            m_shimmer += dt;
            setProperty("shimmer", m_shimmer);
            whole = more = true;
        }
        if (whole) {
            viewport()->update();
        } else {
            for (const auto &i : {m_hovered, m_fallen})
                if (i.isValid())
                    viewport()->update(visualRect(i).adjusted(-14, -14, 14, 14));
        }
        return more;
    });
}

void VideoView::mousePressEvent(QMouseEvent *e)
{
    m_pressed = indexAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && m_pressed.isValid()) {
        m_press.target = 1;
        animate();
    }
    QListView::mousePressEvent(e);
}

void VideoView::mouseReleaseEvent(QMouseEvent *e)
{
    const QModelIndex i = indexAt(e->position().toPoint());
    m_press.target = 0;
    animate();
    if (e->button() == Qt::LeftButton && CardPreview::self().click(e->position().toPoint()))
        return;
    const bool same = i.isValid() && i == m_pressed;
    m_pressed = QPersistentModelIndex();
    QListView::mouseReleaseEvent(e);
    const QVariant v = same ? i.data(VideoModel::VideoRole) : QVariant();
    if (!v.isValid())
        return;
    if (e->button() == Qt::LeftButton && i.data(VideoModel::RemovableRole).toBool()
        && VideoDelegate::removeRect(visualRect(i)).contains(e->position().toPoint())) {
        Q_EMIT removeRequested(i.row());
        return;
    }
    if (e->button() == Qt::MiddleButton || e->button() == Qt::LeftButton)
        Q_EMIT rowOpened(i.row());
    if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && e->modifiers() & Qt::ControlModifier))
        open(v.value<Video>(), true);
    else if (e->button() == Qt::LeftButton && e->modifiers() == Qt::NoModifier)
        open(v.value<Video>(), false);
}

void VideoView::open(const Video &v, bool newTab)
{
    if (m_choosing && !newTab) {
        Q_EMIT openVideo(v, false);
        return;
    }
    if (v.kind == Video::Video_ && !newTab && m_pressed.isValid() == false) {
        const QModelIndex at = indexAt(viewport()->mapFromGlobal(QCursor::pos()));
        const QModelIndex i = at.isValid() ? at : currentIndex();
        if (i.isValid() && i.data(VideoModel::VideoRole).value<Video>().id == v.id) {
            const QRect t = VideoDelegate::thumbRect(m_layout, visualRect(i));
            Hero::remember(v.id, Thumbnails::self().get(v, t.size(), devicePixelRatioF()), QRect(viewport()->mapToGlobal(t.topLeft()), t.size()));
        }
    }
    if (v.shorts && !newTab && v.kind == Video::Video_) { // in the Shorts player, with the rest of its row
        QList<Video> list;
        int at = 0;
        if (auto *m = qobject_cast<VideoModel *>(model()))
            for (const Video &x : m->videos())
                if (x.shorts && x.kind == Video::Video_) {
                    if (x.id == v.id)
                        at = int(list.size());
                    list << x;
                }
        ShortsView::hand(list.isEmpty() ? QList<Video> {v} : list, at);
        Q_EMIT openSection(u"Short:"_s + v.id);
        return;
    }
    if (v.kind == Video::Channel)
        Q_EMIT openSection(u"Channel:%1|%2"_s.arg(v.channelId, v.title));
    else if (v.kind == Video::List && !v.id.isEmpty() && v.listId.startsWith("RD"_L1)) { // a mix starts playing; its list becomes the queue
        Video first = v;
        first.kind = Video::Video_;
        first.seconds = 0;
        Q_EMIT openVideo(first, newTab);
    } else if (v.kind == Video::List) {
        QRect from;
        for (int row = 0; model() && row < model()->rowCount() && from.isNull(); ++row) {
            const QModelIndex i = model()->index(row, 0);
            const Video x = i.data(VideoModel::VideoRole).value<Video>();
            if (x.handle == v.handle && x.listId == v.listId && x.title == v.title) {
                const QRect t = VideoDelegate::thumbRect(m_layout, visualRect(i));
                from = QRect(viewport()->mapToGlobal(t.topLeft()), t.size());
            }
        }
        if (newTab || !PlaylistFolder::open(this, v, from)) // over this page, like a folder
            Q_EMIT openSection(v.listId.isEmpty() ? u"List:%1|%2"_s.arg(v.handle, v.title) : u"Channel:VL%1|%2"_s.arg(v.listId, v.title));
    } else {
        Video x = v;
        if (const double at = CardPreview::self().position(v.id); at > 14) // goes on where the preview is
            x.startSeconds = int(at);
        CardPreview::self().stop();
        Q_EMIT openVideo(x, newTab);
    }
}

/// An arrow moves the risen card; Up and Down past the list's edge go on into the list above or below.
/// True when `e` was an arrow (it is then dealt with, even at the end of the page, where nothing moves).
bool VideoView::arrowKey(QKeyEvent *e)
{
    const bool arrow = e->key() == Qt::Key_Left || e->key() == Qt::Key_Right || e->key() == Qt::Key_Up || e->key() == Qt::Key_Down;
    if (!arrow || (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
        return false;
    m_keyboard = true;
    m_preview->setInterval(1000); // holding an arrow passes cards without playing each
    if (!currentIndex().isValid() && model() && model()->rowCount() > 0) {
        takeKeyboard(model()->index(0, 0));
        return true;
    }
    const QModelIndex before = currentIndex();
    QListView::keyPressEvent(e);
    if (currentIndex() != before)
        return true;
    rise(before); // it stayed: still show where the keyboard is
    if (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down)
        crossTo(e->key() == Qt::Key_Up ? -1 : 1);
    return true;
}

void VideoView::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        if (const QVariant v = currentIndex().data(VideoModel::VideoRole); v.isValid()) {
            if (m_keyboard && !(e->modifiers() & Qt::ControlModifier)) { // coming back, the keyboard is on this card again
                s_returnTo = this;
                s_returnRow = currentIndex().row();
            }
            Q_EMIT rowOpened(currentIndex().row());
            open(v.value<Video>(), e->modifiers() & Qt::ControlModifier);
            return;
        }
    } else if (e->key() == Qt::Key_Delete && currentIndex().data(VideoModel::RemovableRole).toBool()) {
        Q_EMIT removeRequested(currentIndex().row());
        return;
    }
    if (arrowKey(e))
        return;
    if (e->key() == Qt::Key_Escape && m_keyboard) { // lets go of the cards
        clearFocus();
        e->accept();
        return;
    }
    QListView::keyPressEvent(e);
}

void VideoView::contextMenuEvent(QContextMenuEvent *e)
{
    const QVariant d = indexAt(e->pos()).data(VideoModel::VideoRole);
    if (!d.isValid())
        return;
    const Video v = d.value<Video>();
    auto *m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    if (v.kind != Video::Video_) {
        connect(m->addAction(Glyphs::theme("document-open"), tr("Open")), &QAction::triggered, this, [this, v] { open(v, false); });
        if (v.kind == Video::List && !v.listId.isEmpty() && !v.listId.startsWith("RD"_L1)) // a mix has no end
            connect(m->addAction(Glyphs::theme("view-list-text"), tr("Save all transcripts")), &QAction::triggered, this, [v] {
                Transcripts::self().fetchLinks(u"https://www.youtube.com/playlist?list="_s + v.listId, Settings::Transcripts::language.get());
                Q_EMIT Library::self().notice(tr("Saving transcripts…"), {});
            });
        m->popup(e->globalPos());
        return;
    }
    connect(m->addAction(Glyphs::theme("media-playback-start"), tr("Play")), &QAction::triggered, this, [this, v] { Q_EMIT openVideo(v, false); });
    connect(m->addAction(Glyphs::theme("tab-new"), tr("Open in new tab")), &QAction::triggered, this, [this, v] { Q_EMIT openVideo(v, true); });
    m->addSeparator();
    connect(m->addAction(Glyphs::theme("media-skip-forward"), tr("Play next")), &QAction::triggered, this, [v] { Library::self().enqueue(v, true); });
    connect(m->addAction(Glyphs::theme("media-playlist-append"), tr("Add to queue")), &QAction::triggered, this,
            [this, v, at = QPersistentModelIndex(indexAt(e->pos()))] {
                Library::self().enqueue(v);
                if (at.isValid()) {
                    const QRect t = VideoDelegate::thumbRect(m_layout, visualRect(at));
                    Q_EMIT Library::self().queuedFrom(Thumbnails::self().get(v, t.size(), devicePixelRatioF()),
                                                      QRect(viewport()->mapToGlobal(t.topLeft()), t.size()));
                }
            });
    const QRect pic = VideoDelegate::thumbRect(m_layout, visualRect(indexAt(e->pos())));
    CardMenu::fill(m, v, this, QRect(viewport()->mapToGlobal(pic.topLeft()), pic.size()));
    SaveMenu::fill(m->addMenu(Glyphs::theme("bookmark-new"), tr("Save to")), v);
    connect(m->addAction(Glyphs::theme("folder-download"), tr("Download…")), &QAction::triggered, this, [this, v] { DownloadDialog::ask(v, window()); });
    TranscriptMenu::add(m, v, this, [this](const QString &s) { Q_EMIT openSection(s); });
    CommentsDialog::addTo(m, v, this);
    if (auto *vm = qobject_cast<VideoModel *>(model())) {
        QList<Video> all;
        for (const Video &x : vm->videos())
            if (x.kind == Video::Video_ && !x.live && !x.upcoming && !x.id.isEmpty() && Transcripts::self().anyKey(x.id).isEmpty())
                all << x;
        if (all.size() > 1)
            connect(m->addAction(Glyphs::theme("view-list-text"), tr("Save transcripts of all shown…")), &QAction::triggered, this,
                    [this, all] { TranscriptMenu::askAll(window(), all, property("listTitle").toString()); });
    }
    if (indexAt(e->pos()).data(VideoModel::RemovableRole).toBool())
        connect(m->addAction(Glyphs::theme("list-remove"), tr("Remove")), &QAction::triggered, this,
                [this, row = indexAt(e->pos()).row()] { Q_EMIT removeRequested(row); });
    m->addSeparator();
    if (!v.channelId.isEmpty())
        connect(m->addAction(Glyphs::theme("im-user"), tr("Open Channel")), &QAction::triggered, this,
                [this, v] { Q_EMIT openSection(u"Channel:%1|%2"_s.arg(v.channelId, v.channel)); });
    if (v.canDismiss && !v.handle.isEmpty() && Engine::self().signedIn()) {
        const int row = indexAt(e->pos()).row();
        const auto dismiss = [this, v, row](const QString &method) {
            Engine::self().act(method, {{u"item"_s, v.handle}}, [this, row, id = v.id](const QString &error) {
                auto *vm = qobject_cast<VideoModel *>(model());
                if (error.isEmpty() && vm && row < vm->rowCount() && vm->videos()[row].id == id)
                    vm->removeAt(row);
            });
        };
        connect(m->addAction(Glyphs::theme("dialog-cancel"), tr("Not interested")), &QAction::triggered, this, [dismiss] { dismiss(u"notInterested"_s); });
        connect(m->addAction(Glyphs::theme("im-ban-user"), tr("Don’t recommend channel")), &QAction::triggered, this,
                [dismiss] { dismiss(u"notRecommendChannel"_s); });
    }
    if (YouTube::isReal(v.id))
        connect(m->addAction(Glyphs::theme("edit-copy"), tr("Copy link")), &QAction::triggered, this,
                [v] { QGuiApplication::clipboard()->setText(YouTube::url(v.id)); });
    connect(m->addAction(Glyphs::theme("edit-copy"), tr("Copy title")), &QAction::triggered, this, [v] { QGuiApplication::clipboard()->setText(v.title); });
    m->popup(e->globalPos());
}

VideoModel *VideoView::videoModel() const
{
    return static_cast<VideoModel *>(model());
}
