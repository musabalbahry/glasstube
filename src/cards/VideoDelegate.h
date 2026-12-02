// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "cards/VideoView.h"

#include <QStyledItemDelegate>

class QModelIndex;
class QObject;
class QPainter;
class QStyleOptionViewItem;

/// Grid cards and compact rows (thumbnail left), as used in Next, Queue and Chapters.
class VideoDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    VideoDelegate(VideoView::Layout layout, QObject *parent);
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override;
    QSize sizeHint(const QStyleOptionViewItem &o, const QModelIndex &i) const override;

    static QRect removeRect(const QRect &item);
    static QRect thumbRect(VideoView::Layout l, const QRect &item);
    /// A card under the pointer, or under the keyboard, rises: it grows by as much as fits into the space around it,
    /// 7 % at most, so that it never lies over its neighbours' pictures and words or sticks out of the view.
    /// `grow` is that share (0.05: 5 % larger); `shift` moves its center, a little up and away from an edge.
    struct Lift
    {
        double grow = 0;
        QPointF shift;
    };
    static Lift lifted(VideoView::Layout l, const QRect &item, const QRect &viewport);
    /// Where the picture of a fully risen card is: the preview that plays there and the card's menu follow it.
    static QRect liftedThumbRect(VideoView::Layout l, const QRect &item, const QRect &viewport);

private:
    struct Card;
    static QString badgeFor(const Video &v, bool chapter);
    void paintMotion(const Card &c) const;
    void paintBackground(const Card &c) const;
    void paintCenteredWords(const Card &c, const QRect &box, int y, const QString &title, const QString &below) const;
    void paintPerson(const Card &c) const;
    void paintChannelTile(const Card &c) const;
    void paintGridCard(const Card &c) const;
    void paintPortraitCard(const Card &c) const;
    void paintPlayingMark(const Card &c, const QRect &thumb) const;
    void paintRow(const Card &c) const;
    void paintRemoveCross(const Card &c) const;
    void paintChapterRow(const Card &c, const QRect &box, const QRect &th) const;
    void paintVideoRow(const Card &c, const QRect &box, const QRect &th) const;
    void paintFocus(const Card &c) const;
    VideoView::Layout m_layout;
};
