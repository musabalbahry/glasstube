// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "cards/VideoDelegate.h"

#include "cards/CardMenu.h"
#include "cards/CardPainting.h"
#include "cards/CardPreview.h"
#include "cards/VideoModel.h"
#include "cards/VideoView.h"
#include "comments/CommentsDialog.h"
#include "folders/PlaylistFolder.h"
#include "media/Thumbnails.h"
#include "model/Duration.h"
#include "theme/Glyphs.h"
#include "theme/Metrics.h"
#include "transcripts/TranscriptMenu.h"
#include "youtube/YouTube.h"

#include <QClipboard>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextLayout>
#include <QTimer>

using namespace Qt::StringLiterals;

VideoDelegate::VideoDelegate(VideoView::Layout layout, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_layout(layout)
{
}

QRect VideoDelegate::thumbRect(VideoView::Layout l, const QRect &item)
{
    if (l == VideoView::Compact) {
        const QRect box = item.adjusted(8, 5, -6, -5);
        const int tw = CardPainting::thumbWidth(item.width());
        return {box.left(), box.top(), tw, tw * 9 / 16};
    }
    const QRect box = item.adjusted(8, 8, -8, -8);
    return {box.topLeft(), QSize(box.width(), l == VideoView::Grid ? box.width() * 9 / 16 : box.width() * 16 / 9)};
}

VideoDelegate::Lift VideoDelegate::lifted(VideoView::Layout l, const QRect &item, const QRect &viewport)
{
    if (l == VideoView::Compact || item.isEmpty())
        return {0.022, QPointF(0, -3)};
    // A card's picture and words start 8 px inside its place. Toward a neighbour it may grow 14 px (its own 8 and
    // 6 of the neighbour's 8); toward an edge of the view, 6 px. What one side cannot take, the other does not get:
    // a card in the first column would otherwise be pushed over the second.
    const double near = 14, edge = 6;
    const double roomL = qBound(0.0, item.left() - viewport.left() + edge, near), roomR = qBound(0.0, viewport.right() - item.right() + edge, near);
    const double roomT = qBound(0.0, item.top() - viewport.top() + edge, near);
    const double widen = qMin(roomL + roomR, item.width() * 0.07); // in all, left and right
    Lift out;
    out.grow = widen / item.width();
    const double left = qBound(qMax(0.0, widen - roomR), widen / 2, roomL);
    out.shift.rx() = widen / 2 - left;
    const double taller = item.height() * out.grow, top = qMin(taller / 2 + 4, roomT); // it also rises 4 px
    out.shift.ry() = taller / 2 - top;
    return out;
}

QRect VideoDelegate::liftedThumbRect(VideoView::Layout l, const QRect &item, const QRect &viewport)
{
    const QRectF t = thumbRect(l, item);
    const QPointF c = QRectF(item).center();
    const Lift lift = lifted(l, item, viewport);
    const double s = 1 + lift.grow;
    return QRectF(c.x() + lift.shift.x() + (t.left() - c.x()) * s, c.y() + lift.shift.y() + (t.top() - c.y()) * s, t.width() * s, t.height() * s).toRect();
}

QRect VideoDelegate::removeRect(const QRect &item)
{
    return {item.right() - 32, item.center().y() - 13, 26, 26};
}

/// What every part of a card's drawing needs to know.
struct VideoDelegate::Card
{
    QPainter *p;
    const QStyleOptionViewItem &o;
    const QModelIndex &i;
    Video v;
    bool hover, chapter;
    qreal dpr;
    QFontMetrics fm;
    QFont bold;
    QString badge;
};

/// The small label on a thumbnail: LIVE, UPCOMING, the length, or how many videos a list holds.
QString VideoDelegate::badgeFor(const Video &v, bool chapter)
{
    if (v.live)
        return tr("LIVE");
    if (chapter)
        return {};
    if (v.upcoming)
        return tr("UPCOMING");
    if (v.kind == Video::List)
        return v.badge.isEmpty() ? QString() : u"☰ "_s + v.badge;
    return v.seconds > 0 ? Duration::clock(v.seconds) : QString();
}

void VideoDelegate::paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const
{
    const Video v = i.data(VideoModel::VideoRole).value<Video>();
    const bool chapter = i.data(VideoModel::StartRole).isValid();
    QFont bold = o.font;
    bold.setBold(true);
    const Card card {
        p, o, i, v, bool(o.state & QStyle::State_MouseOver), chapter, p->device()->devicePixelRatioF(), QFontMetrics(o.font), bold, badgeFor(v, chapter)};
    // The card under the pointer is larger than its place and is painted last, over its neighbours
    // (VideoView::paintEvent); in the usual pass it is left out.
    if (const auto *owner = qobject_cast<const VideoView *>(o.widget);
        owner && m_layout != VideoView::Compact && !owner->paintingRisen() && owner->lift(i) > 0.002)
        return;
    p->save();
    p->setLayoutDirection(v.title.isRightToLeft() ? Qt::RightToLeft : Qt::LeftToRight); // the words decide, not the interface
    paintMotion(card);
    paintBackground(card);
    switch (m_layout) {
    case VideoView::People:
        paintPerson(card);
        break;
    case VideoView::Grid:
        v.kind == Video::Channel ? paintChannelTile(card) : paintGridCard(card);
        break;
    case VideoView::Portrait:
        paintPortraitCard(card);
        break;
    case VideoView::Compact:
        paintRow(card);
        break;
    }
    if (o.state & QStyle::State_HasFocus && o.state & QStyle::State_KeyboardFocusChange)
        paintFocus(card);
    p->restore();
}

/// A card appears by fading in from below; under the pointer it rises, leans toward it and casts a shadow, and gives when pressed.
void VideoDelegate::paintMotion(const Card &c) const
{
    const auto *owner = qobject_cast<const VideoView *>(c.o.widget);
    if (!owner)
        return;
    const double up = owner->lift(c.i), in = owner->appeared(c.i), pressed = owner->pressed(c.i);
    if (in < 1) {
        c.p->setOpacity(in);
        c.p->translate(0, (1 - in) * 18);
    }
    if (up > 0.002 || pressed > 0.002) {
        const QPointF center = QRectF(c.o.rect).center(), tilt = owner->tilt(c.i);
        const Lift lift = lifted(m_layout, c.o.rect, owner->viewport()->rect());
        const double s = 1 + lift.grow * up - 0.03 * pressed;
        const QPointF shift = lift.shift * up;
        QTransform t;
        t.translate(center.x() + shift.x(), center.y() + shift.y());
        if (m_layout != VideoView::Compact) {
            t.rotate(tilt.x() * 2.6 * up, Qt::YAxis, 900);
            t.rotate(-tilt.y() * 2.2 * up, Qt::XAxis, 900);
        }
        t.scale(s, s);
        t.translate(-center.x(), -center.y());
        c.p->setTransform(t, true);
    }
    if (up > 0.01 && m_layout != VideoView::Compact) {
        const QRectF th = thumbRect(m_layout, c.o.rect);
        c.p->setRenderHint(QPainter::Antialiasing);
        c.p->setPen(Qt::NoPen);
        for (int k = 5; k > 0; --k) {
            c.p->setBrush(QColor(0, 0, 0, int(9 * up)));
            c.p->drawRoundedRect(th.adjusted(-k * 1.6, -k * 0.6 + 4 * up, k * 1.6, k * 2.2 + 4 * up), 9 + k, 9 + k);
        }
    }
}

/// Under the pointer or chosen: a tint. The video playing now: a stronger tint, and in a list a bar at its side.
void VideoDelegate::paintBackground(const Card &c) const
{
    const bool selected = c.o.state & QStyle::State_Selected;
    const bool current = c.i.data(VideoModel::CurrentRole).toBool();
    const QRectF r = QRectF(c.o.rect).adjusted(2, 2, -2, -2);
    QColor tint = c.o.palette.color(QPalette::Highlight);
    c.p->setRenderHint(QPainter::Antialiasing);
    c.p->setPen(Qt::NoPen);
    // While a card is grown its tint is drawn smaller, so that it too ends before the next card's picture
    // and words (grown by 28 px in all, it ends exactly where the neighbour's inner margin does).
    QRectF plate = r;
    if (const auto *owner = qobject_cast<const VideoView *>(c.o.widget); owner && m_layout != VideoView::Compact && owner->lift(c.i) > 0.002) {
        const double in = 4 * owner->lift(c.i);
        plate = r.adjusted(in, in, -in, -in);
    }
    if (c.hover || selected) {
        tint.setAlphaF(selected ? 0.30f : 0.16f);
        c.p->setBrush(tint);
        c.p->drawRoundedRect(plate, 8, 8);
    }
    if (!current)
        return;
    tint.setAlphaF(0.20f);
    c.p->setBrush(tint);
    c.p->drawRoundedRect(r, 8, 8);
    if (m_layout != VideoView::Compact) // a card in a grid has its own mark (see paintPlayingMark); a bar beside its words would be a stray line
        return;
    c.p->setBrush(c.o.palette.color(QPalette::Highlight));
    c.p->drawRoundedRect(QRectF(c.o.rect.left() + 2, c.o.rect.top() + 14, 3, c.o.rect.height() - 28), 1.5, 1.5);
}

/// A name, centered, bold; under it a line in the faded color.
void VideoDelegate::paintCenteredWords(const Card &c, const QRect &box, int y, const QString &title, const QString &below) const
{
    c.p->setPen(c.o.palette.color(QPalette::Text));
    c.p->setFont(c.bold);
    c.p->drawText(QRect(box.left(), y, box.width(), c.fm.height()), Qt::AlignHCenter, QFontMetrics(c.bold).elidedText(title, Qt::ElideRight, box.width()));
    c.p->setPen(CardPainting::faded(c.o.palette));
    c.p->setFont(c.o.font);
    c.p->drawText(QRect(box.left(), y + c.fm.height(), box.width(), c.fm.height()), Qt::AlignHCenter, c.fm.elidedText(below, Qt::ElideRight, box.width()));
}

/// People: a round picture with the name under it.
void VideoDelegate::paintPerson(const Card &c) const
{
    const QRect box = c.o.rect.adjusted(4, 6, -4, -4);
    const int d = c.o.rect.width() * 5 / 8;
    c.p->drawPixmap(box.center().x() - d / 2, box.top() + 2, Thumbnails::self().avatar(c.v.image, c.v.title, d, c.dpr));
    paintCenteredWords(c, box, box.top() + d + 8, c.v.title, c.v.views);
}

/// A channel among videos in a grid: its round picture in the thumbnail's place.
void VideoDelegate::paintChannelTile(const Card &c) const
{
    const QRect box = c.o.rect.adjusted(8, 8, -8, -8);
    const QRect th(box.topLeft(), QSize(box.width(), box.width() * 9 / 16));
    const int d = qMin(th.height(), th.width()) - 8;
    c.p->drawPixmap(th.center().x() - d / 2, th.top() + 4, Thumbnails::self().avatar(c.v.image, c.v.title, d, c.dpr));
    paintCenteredWords(c, box, th.bottom() + 8, c.v.title, c.v.views);
}

/// The thumbnail, the title on up to two lines, the channel, and views and age.
void VideoDelegate::paintGridCard(const Card &c) const
{
    const QRect box = c.o.rect.adjusted(8, 8, -8, -8);
    const QRect th(box.topLeft(), QSize(box.width(), box.width() * 9 / 16));
    CardPainting::drawThumb(c.p, th, Thumbnails::self().get(c.v, th.size(), c.dpr), c.hover, c.badge, c.v.live, c.v.watched, c.o.palette, c.o.widget);
    const bool sample = !YouTube::isReal(c.v.id) && c.v.handle.isEmpty(); // made-up channels have no pictures of their own
    const int av = sample ? 32 : 0, x = box.left() + (sample ? av + 10 : 2), y = th.bottom() + 9;
    if (sample)
        c.p->drawPixmap(box.left(), y, Sample::avatar(c.v.channel, av, c.dpr));
    const int w = box.right() - x;
    c.p->setPen(c.o.palette.color(QPalette::Text));
    const int used = CardPainting::drawLines(c.p, QRectF(x, y, w, c.fm.height() * 2), c.v.title, c.bold, 2);
    c.p->setPen(CardPainting::faded(c.o.palette));
    c.p->setFont(c.o.font);
    const int ty = y + c.fm.height() * used + 3;
    c.p->drawText(QRect(x, ty, w, c.fm.height()), Qt::AlignLeft, c.fm.elidedText(c.v.channel, Qt::ElideRight, w));
    const QString meta = c.v.age.isEmpty() ? c.v.views : c.v.views + u" · "_s + c.v.age;
    c.p->drawText(QRect(x, ty + c.fm.height(), w, c.fm.height()), Qt::AlignLeft, c.fm.elidedText(meta, Qt::ElideRight, w));
}

/// Shorts: a tall picture, the title and the views.
void VideoDelegate::paintPortraitCard(const Card &c) const
{
    const QRect box = c.o.rect.adjusted(8, 8, -8, -8);
    const QRect th(box.topLeft(), QSize(box.width(), box.width() * 16 / 9));
    CardPainting::drawThumb(c.p, th, Thumbnails::self().get(c.v, th.size(), c.dpr), c.hover, {}, false, 0, c.o.palette, c.o.widget);
    c.p->setPen(c.o.palette.color(QPalette::Text));
    const int used = CardPainting::drawLines(c.p, QRectF(box.left(), th.bottom() + 8, box.width(), c.fm.height() * 2), c.v.title, c.bold, 2);
    c.p->setPen(CardPainting::faded(c.o.palette));
    c.p->setFont(c.o.font);
    c.p->drawText(QRect(box.left(), th.bottom() + 10 + c.fm.height() * used, box.width(), c.fm.height()), Qt::AlignLeft, c.v.views);
    if (c.i.data(VideoModel::CurrentRole).toBool())
        paintPlayingMark(c, th);
}

/// The Short being watched, in a grid of them: easy to find at a glance while scrolling.
void VideoDelegate::paintPlayingMark(const Card &c, const QRect &thumb) const
{
    const QColor accent = c.o.palette.color(QPalette::Active, QPalette::Highlight); // as strong when the window is not focused
    c.p->setRenderHint(QPainter::Antialiasing);
    c.p->setBrush(Qt::NoBrush);
    c.p->setPen(QPen(accent, 3));
    c.p->drawRoundedRect(QRectF(thumb).adjusted(-1.5, -1.5, 1.5, 1.5), 9, 9);
    const QString words = tr("Playing");
    QFont f = c.bold;
    f.setPointSizeF(f.pointSizeF() * 0.85);
    const QFontMetrics fm(f);
    const QRectF pill(thumb.left() + 8, thumb.top() + 8, fm.horizontalAdvance(words) + fm.height() + 14, fm.height() + 6);
    c.p->setPen(Qt::NoPen);
    c.p->setBrush(accent);
    c.p->drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
    const QColor ink = c.o.palette.color(QPalette::Active, QPalette::HighlightedText);
    const double h = fm.height() * 0.55, x = pill.left() + 8, y = pill.center().y();
    c.p->setBrush(ink);
    c.p->drawPolygon(QPolygonF({QPointF(x, y - h / 2), QPointF(x + h * 0.85, y), QPointF(x, y + h / 2)})); // a play triangle
    c.p->setPen(ink);
    c.p->setFont(f);
    c.p->drawText(pill.adjusted(fm.height() + 4, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, words);
}

/// A row of a side list: the thumbnail at the left, the words beside it, and a cross where it can be removed.
void VideoDelegate::paintRow(const Card &c) const
{
    QRect box = c.o.rect.adjusted(8, 5, -6, -5);
    const bool removable = c.i.data(VideoModel::RemovableRole).toBool();
    if (removable) {
        box.setRight(box.right() - 26);
        if (c.hover || c.o.state & QStyle::State_Selected)
            paintRemoveCross(c);
    }
    const int tw = CardPainting::thumbWidth(c.o.rect.width());
    const QRect th(box.left(), box.top(), tw, tw * 9 / 16);
    if (c.chapter)
        paintChapterRow(c, box, th);
    else
        paintVideoRow(c, box, th);
}

void VideoDelegate::paintRemoveCross(const Card &c) const
{
    const QRectF x = removeRect(c.o.rect).adjusted(8, 8, -8, -8);
    c.p->setRenderHint(QPainter::Antialiasing);
    c.p->setPen(QPen(CardPainting::faded(c.o.palette), 1.6, Qt::SolidLine, Qt::RoundCap));
    c.p->drawLine(x.topLeft(), x.bottomRight());
    c.p->drawLine(x.topRight(), x.bottomLeft());
}

/// A chapter: its own picture if it has one, else the video's at that moment; its name; when it starts and how long it lasts.
void VideoDelegate::paintChapterRow(const Card &c, const QRect &box, const QRect &th) const
{
    const int x = th.right() + 10, w = box.right() - x;
    const double start = c.i.data(VideoModel::StartRole).toDouble();
    const QString picture = c.i.data(Qt::UserRole + 22).toString();
    QPixmap pm = picture.isEmpty() ? QPixmap() : Thumbnails::self().url(picture, th.size(), c.dpr);
    if (pm.isNull())
        pm = Thumbnails::self().get(c.i.data(Qt::UserRole + 20).toString(), th.size(), c.dpr, int(start / 4));
    CardPainting::drawThumb(c.p, th, pm, c.hover, {}, false, 0, c.o.palette, c.o.widget);
    c.p->setPen(c.o.palette.color(QPalette::Text));
    CardPainting::drawLines(c.p, QRectF(x, box.top() + 2, w, c.fm.height() * 2), c.i.data().toString(), c.bold, 2);
    c.p->setFont(c.o.font);
    c.p->setPen(c.o.palette.color(QPalette::Highlight));
    c.p->drawText(QPoint(x, th.bottom() - 4), Duration::clock(start));
    if (const double len = c.i.data(Qt::UserRole + 21).toDouble(); len > 0) {
        c.p->setPen(CardPainting::faded(c.o.palette));
        c.p->drawText(QPoint(x + c.fm.horizontalAdvance(Duration::clock(start)) + 8, th.bottom() - 4), u"· "_s + Duration::clock(len));
    }
}

void VideoDelegate::paintVideoRow(const Card &c, const QRect &box, const QRect &th) const
{
    const int x = th.right() + 10, w = box.right() - x;
    if (c.v.kind == Video::Channel)
        c.p->drawPixmap(th.center().x() - th.height() / 2, th.top(), Thumbnails::self().avatar(c.v.image, c.v.title, th.height(), c.dpr));
    else
        CardPainting::drawThumb(c.p, th, Thumbnails::self().get(c.v, th.size(), c.dpr), c.hover, c.badge, c.v.live, c.v.watched, c.o.palette, c.o.widget);
    c.p->setPen(c.o.palette.color(QPalette::Text));
    const int used = CardPainting::drawLines(c.p, QRectF(x, box.top(), w, c.fm.height() * 2), c.v.title, c.bold, 2);
    c.p->setPen(CardPainting::faded(c.o.palette));
    c.p->setFont(c.o.font);
    const int y = box.top() + c.fm.height() * used + 2;
    c.p->drawText(QRect(x, y, w, c.fm.height()), Qt::AlignLeft, c.fm.elidedText(c.v.channel, Qt::ElideRight, w));
    const QString meta = c.v.age.isEmpty() || w < 260 ? c.v.views : c.v.views + u" · "_s + c.v.age;
    c.p->drawText(QRect(x, y + c.fm.height(), w, c.fm.height()), Qt::AlignLeft, c.fm.elidedText(meta, Qt::ElideRight, w));
}

/// Where the keyboard is, when the keyboard moved it there.
void VideoDelegate::paintFocus(const Card &c) const
{
    c.p->setRenderHint(QPainter::Antialiasing);
    c.p->setPen(QPen(c.o.palette.color(QPalette::Highlight), 2));
    c.p->setBrush(Qt::NoBrush);
    c.p->drawRoundedRect(QRectF(c.o.rect).adjusted(3, 3, -3, -3), 8, 8);
}

QSize VideoDelegate::sizeHint(const QStyleOptionViewItem &o, const QModelIndex &) const
{
    const auto *view = qobject_cast<const VideoView *>(o.widget);
    if (m_layout != VideoView::Compact)
        return view ? view->gridSize() : QSize(250, 240);
    const int w = view ? view->viewport()->width() : 300;
    const int tw = CardPainting::thumbWidth(w);
    return {w, qMax(tw * 9 / 16, QFontMetrics(o.font).height() * 4 + 2) + 10};
}
