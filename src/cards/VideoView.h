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
    void focusInEvent(QFocusEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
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
    // Keyboard. A page is a column of these lists, and the keyboard treats them as one grid: the card it is on
    // rises like the one under the pointer, the arrows move it, Up and Down go on into the list above or below
    // (stopping at a "Show More" between them), Enter plays, and after a second of rest the card's preview plays.
    // Moving the pointer gives the risen card back to the pointer.
    /// Takes the keyboard focus and puts it on this card, scrolling the page to it.
    void takeKeyboard(const QModelIndex &i);
    /// The topmost list of cards shown in `page`: where Tab goes. nullptr if there is none.
    static VideoView *firstIn(QWidget *page);
    QPointF tilt(const QModelIndex &i) const { return i == m_hovered ? QPointF(m_tiltX.value, m_tiltY.value) : QPointF(); }
    double pressed(const QModelIndex &i) const { return i == m_pressed || i == m_hovered ? m_press.value : 0; }
    double appeared(const QModelIndex &i) const;
    class CardMenu *cardMenu() const { return m_menu; }
    void noteWaiting() { m_waiting = true; } // a picture has not arrived: keep the shimmer going

private:
    bool m_keyboard = false; // the risen card is the keyboard's, not the pointer's
    void rise(const QModelIndex &i); // as if the pointer came to rest on it: m_hovered, the lift, the preview timer
    bool arrowKey(QKeyEvent *e); // an arrow, used for the cards
    bool crossTo(int dy); // Up (-1) or Down (1) past this list's edge: on to "Show More" or the next list; false at the page's end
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
