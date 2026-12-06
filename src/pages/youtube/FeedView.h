// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "cards/VideoView.h"
#include "model/Video.h"
#include "youtube/Engine.h"

#include <QJsonObject>
#include <QWidget>

#include <functional>

class EmptyState;
class GroupList;
class Page;
class BusyBar;
class QProgressBar;
class QStackedWidget;
class Shelf;

/// Loads a section, shows it as it arrives, continues while scrolling, and handles
/// loading, empty, error and signed-out states.
class FeedView : public QWidget
{
public:
    enum Mode { Flat, Titles, Days, Rows }; // Rows: each group sideways
    FeedView(Page *page, VideoView::Layout layout, Mode mode);

    bool needsAccount = false, removable = false;
    QString emptyTitle = tr("Nothing here"), emptyHint;
    std::function<void(const QList<FeedGroup> &)> onGroups;
    std::function<void(VideoView *, int)> onRemove;

    void load(const QString &method, const QJsonObject &params);

    void reload();

    const QList<Video> &videos() const { return m_videos; }
    /// Shows these instead of asking; more of the last one comes while scrolling.
    void put(const QList<FeedGroup> &groups);
    std::function<void(Video &)> each; // looks at every one before it is shown
    GroupList *list() const { return m_list; }
    /// Called with an emptied list, before anything is asked for.
    std::function<void()> onStart;
    std::function<void()> afterFirst; // once, when the first rows are there
    std::function<void()> afterFailure; // once, when there will be none
    std::function<bool(const FeedGroup &)> onShorts; // true: taken care of
    /// Answers a group's continuation instead of the engine (tests, feeds kept on this machine).
    std::function<QList<FeedGroup>(const QString &handle)> moreOf;

    Shelf *shelf(const QString &title, VideoView::Layout layout);

private:
    void askToSignIn(const QString &title, const QString &hint);

    VideoView *view(const QString &title);

    static QString day(const Video &v);

    void row(const FeedGroup &g);

    void add(QList<FeedGroup> groups);
    void showMoreFor(const FeedGroup &g, VideoView *v);
    void moreGroups(const QString &handle, QObject *owner, std::function<void(QList<FeedGroup>)> got, std::function<void(QString)> done);

    void loadMore();

    Page *m_page;
    VideoView::Layout m_layout;
    Mode m_mode;
    QString m_method, m_tail;
    QJsonObject m_params;
    BusyBar *m_busy;
    QStackedWidget *m_stack;
    GroupList *m_list;
    EmptyState *m_state;
    QHash<QString, VideoView *> m_views;
    QList<Video> m_videos;
    int m_request = 0;
    bool m_loadingMore = false;
};
