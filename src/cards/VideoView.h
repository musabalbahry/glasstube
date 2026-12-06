// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "theme/Spring.h"

#include <QListView>
#include <QPersistentModelIndex>

class CardMenu;
class QAbstractItemModel;
class QContextMenuEvent;
class QEvent;
class QKeyEvent;
class QModelIndex;
class QMouseEvent;
class QResizeEvent;
class QTimer;
class QWheelEvent;
class QWidget;
struct Video;
class VideoModel;

/// A list that shows the glass behind it and reports how a video should open.
class VideoView : public QListView
{
    Q_OBJECT
public:
    enum Layout { Grid, Portrait, Compact, People }; // People: small round pictures
    VideoView(Layout layout, QWidget *parent = nullptr);

    Layout layout() const { return m_layout; }
    class VideoModel *videoModel() const;
    /// Grow to show every item instead of scrolling (inside a scrolling page).
    void setFitContents(bool on);
    void refit();
    /// One row that scrolls sideways.
    void setShelf(bool on);
    bool shelf() const { return m_shelf; }
    void slide(int direction);
    /// A click chooses the card (openVideo) instead of opening it the usual way, such as Shorts in the Shorts player.
    void setChoosing(bool on) { m_choosing = on; }
    void setModel(QAbstractItemModel *m) override;

Q_SIGNALS:
    void openVideo(const Video &v, bool newTab);
    void rowOpened(int row); // just before openVideo
    void removeRequested(int row);
    void openSection(const QString &section);

protected:
    void wheelEvent(QWheelEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void currentChanged(const QModelIndex &now, const QModelIndex &before) override;
    void resizeEvent(QResizeEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    void open(const Video &v, bool newTab);
    void fit();
    void animate();
    void leaveHover();
    void lookAhead();
    class QTimer *m_ahead;
    class CardMenu *m_menu = nullptr;

public:
    /// 0..1 for how far a card has risen, where the pointer is on it (-1..1), and how far it has appeared.
    double lift(const QModelIndex &i) const;
    /// A risen card is larger than its place, so it is left out of the usual pass and painted last, over its
    /// neighbours (paintEvent()); true during that second pass. The delegate asks.
    bool paintingRisen() const { return m_paintingRisen; }

    QPointF tilt(const QModelIndex &i) const { return i == m_hovered ? QPointF(m_tiltX.value, m_tiltY.value) : QPointF(); }
    double pressed(const QModelIndex &i) const { return i == m_pressed || i == m_hovered ? m_press.value : 0; }
    double appeared(const QModelIndex &i) const;
    class CardMenu *cardMenu() const { return m_menu; }
    void noteWaiting() { m_waiting = true; } // a picture has not arrived: keep the shimmer going

private:
    bool m_paintingRisen = false;
    Spring m_lift {0, 300, 24}, m_fall {0, 300, 30}, m_tiltX {0, 160, 20}, m_tiltY {0, 160, 20}, m_press {0, 700, 34};
    QPersistentModelIndex m_fallen;
    QList<QPair<int, double>> m_born; // first row, when
    bool m_waiting = false;
    bool m_choosing = false;
    double m_shimmer = 0;
    Layout m_layout;
    bool m_fit = false, m_shelf = false;
    Spring m_slide {0, 170, 26};
    class QTimer *m_hover, *m_preview;
    QPersistentModelIndex m_hovered;
    QPersistentModelIndex m_pressed;
};
