// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "widgets/PanelWindow.h"
#include "sample/Sample.h"
#include "shorts/ShortCell.h"
#include "theme/Spring.h"

#include <QPointer>
#include <QImage>
#include <QPixmap>
#include <QWidget>
class ActionButton;
class CommentsPanel;
class Divider;
class QLabel;
class QPushButton;
class QToolButton;
class VideoSurface;

/// Shorts, one at a time: the next one peeks in, everything moves on springs, comments slide in beside.
class ShortsView : public QWidget
{
    Q_OBJECT
public:
    explicit ShortsView(QWidget *parent = nullptr);
    static void setSampleClip(const QString &file);
    static QString sampleClip();
    /// The list to show next, for a page about to be made.
    static void hand(const QList<Video> &list, int at);
    static QPair<QList<Video>, int> take();

    void setList(const QList<Video> &list, int at); // continues with the feed
    void loadFeed();
    int at() const { return m_at; }
    const QList<Video> &items() const { return m_items; }
    ShortCell *current() const;
    bool commentsOpen() const { return m_commentsOpen; }
    /// `remember`: the user chose it, so the next Shorts open the same way.
    void showComments(bool on, bool remember = true);
    /// Every Short in this list, the one being watched marked; a click goes straight to any of them.
    class VideoView *grid() const { return m_grid; }
    void jumpTo(const Video &v);
    /// Wide windows: the Short at the left, comments and what comes next beside it.
    bool sideBySide() const;
    void step(int d);
    /// The comments in a window of their own, and back beside the Short.
    void popOutComments();
    void putBackComments();
    bool commentsPoppedOut() const { return m_window; }
    void togglePlay();

Q_SIGNALS:
    void openVideo(const Video &v, bool newTab);
    void openSection(const QString &section);

protected:
    bool event(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    void paintEvent(QPaintEvent *e) override;

private:
    void createCells();
    void createHeader();
    void createActions();
    void createCommentSheet();
    void createTimers();
    void createGrid();
    void syncGrid();
    void markInGrid(int row);
    void followInGrid();
    void updateMoreButton();
    void placeColumns(const QRectF &video);
    void placeSheet();
    void subscribe(bool on);
    void layoutAll();
    void createArrows();
    void animate();
    void settle(int target);
    void fillCells();
    void arrived(); // at another Short
    void drop(ShortCell *c);
    void more();
    void details();
    void rate(bool up);
    void menu();
    bool signedIn();
    QRectF videoRect() const;
    QList<Video> m_items;
    int m_at = 0;
    static constexpr int Cells = 4; // before, here, next and the one after
    ShortCell *m_cells[Cells];
    class ChipBar *m_sources;
    bool m_isFeed = false, m_subs = false;
    int m_feedRound = 0, m_from = 0;
    void chooseSource(bool subscriptions);
    void got(const QList<Video> &list);
    Spring m_pos {0, 260, 30}, m_panel {0, 260, 30};
    QWidget *m_actions;
    ActionButton *m_like, *m_dislike, *m_talk, *m_save, *m_share, *m_more, *m_subscribe;
    QToolButton *m_channel;
    CommentsPanel *m_comments;
    QWidget *m_sheet;
    QWidget *m_arrows = nullptr; // previous and next, for the mouse
    class ActionButton *m_up = nullptr, *m_down = nullptr;
    Divider *m_talkGrip = nullptr;
    QPointer<PanelWindow> m_window;
    QWidget *m_gridBox;
    VideoView *m_grid;
    class VideoModel *m_gridModel;
    class QToolButton *m_gridMore;
    qint64 m_gridTouched = 0; // when the user last scrolled the grid: it does not move under them for a while
    bool m_gridMoving = false; // the grid is scrolling to the Short being watched
    bool m_wasSideBySide = false;
    void followCommentsChoice();
    QLabel *m_state;
    bool m_commentsOpen = false, m_loading = false, m_drag = false, m_moved = false, m_wasPlaying = true, m_holding = false, m_seekDrag = false;
    QString m_token, m_shownFor, m_detailsFor, m_channelId, m_channelImage;
    bool m_subscribed = false, m_endless = true;
    QPointF m_press;
    double m_pressPos = 0, m_wheel = 0;
    qint64 m_lastStep = 0;
    void release();
    class QTimer *m_release;
    class QTimer *m_rest, *m_hold, *m_snap;
};
