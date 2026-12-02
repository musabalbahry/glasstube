// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "pages/youtube/FeedView.h"

#include "app/SignInDialog.h"
#include "cards/Shelf.h"
#include "cards/VideoModel.h"
#include "cards/VideoView.h"
#include "folders/PlaylistFolder.h"
#include "library/Library.h"
#include "pages/ChannelVideos.h"
#include "pages/GroupList.h"
#include "pages/Page.h"
#include "widgets/BusyBar.h"
#include "widgets/ChannelHeader.h"
#include "widgets/EmptyState.h"
#include "widgets/FlatButton.h"
#include "youtube/Engine.h"

#include <QActionGroup>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <memory>

using namespace Qt::StringLiterals;

FeedView::FeedView(Page *page, VideoView::Layout layout, Mode mode)
    : m_page(page)
    , m_layout(layout)
    , m_mode(mode)
{
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(2);
    m_busy = new BusyBar;
    col->addWidget(m_busy);
    m_stack = new QStackedWidget;
    m_list = new GroupList;
    m_state = new EmptyState({}, {}, {});
    m_stack->addWidget(m_list);
    m_stack->addWidget(m_state);
    col->addWidget(m_stack, 1);
    auto *bar = m_list->area()->verticalScrollBar();
    const auto more = [this, bar] {
        if (bar->maximum() - bar->value() < 600)
            loadMore();
    };
    connect(bar, &QScrollBar::valueChanged, this, more);
    connect(bar, &QScrollBar::rangeChanged, this, more);
}

void FeedView::load(const QString &method, const QJsonObject &params)
{
    m_method = method;
    m_params = params;
    reload();
}

void FeedView::reload()
{
    auto &e = Engine::self();
    e.cancel(m_request);
    m_list->clear();
    m_views.clear();
    m_tail.clear();
    m_videos.clear();
    m_loadingMore = false;
    m_stack->setCurrentIndex(0);
    if (onStart)
        onStart();
    m_busy->show();
    if (!e.known()) { // accounts are still being read
        connect(&e, &Engine::accountsChanged, this, [this] { reload(); }, Qt::SingleShotConnection);
        return;
    }
    if (needsAccount && !e.signedIn()) {
        m_busy->hide();
        askToSignIn(tr("Sign in to see this"), tr("This page comes from your YouTube account."));
        return;
    }
    m_request = e.groups(
        m_method, m_params, this, [this](const QList<FeedGroup> &g) { add(g); },
        [this](const QString &error) {
            m_busy->hide();
            if (!m_videos.isEmpty())
                return;
            if (afterFailure) {
                std::exchange(afterFailure, nullptr)();
                afterFirst = nullptr;
                if (!Engine::self().signedIn()) { // a word about signing in, above what there is without it
                    auto *b = flatButton("user-identity", tr("Sign in for YouTube’s own recommendations"));
                    connect(b, &QToolButton::clicked, this, [this] { (new SignInDialog(window()))->open(); });
                    m_list->addWidget(b);
                }
                return;
            }
            if (!error.isEmpty() && error != "Nothing here."_L1) {
                m_state->set(u"dialog-warning"_s, tr("Could not load this"), error);
                m_state->setAction(tr("Try Again"), [this] { reload(); });
            } else {
                m_state->set(u"view-media-playlist"_s, emptyTitle, emptyHint);
                m_state->setAction({}, {});
                if (m_method == "section"_L1 && m_params["name"_L1] == "home"_L1 && !Engine::self().signedIn()) {
                    askToSignIn(tr("No recommendations yet"),
                                tr("YouTube only recommends videos here when you are signed in. Explore and search work without an account."));
                    return;
                }
            }
            m_stack->setCurrentIndex(1);
        });
}

void FeedView::put(const QList<FeedGroup> &groups)
{
    if (std::all_of(groups.begin(), groups.end(), [](const FeedGroup &g) { return g.items.isEmpty(); })) {
        m_state->set(u"view-media-playlist"_s, emptyTitle, emptyHint);
        m_stack->setCurrentIndex(1);
        return;
    }
    add(groups);
}

Shelf *FeedView::shelf(const QString &title, VideoView::Layout layout)
{
    auto *s = new Shelf(title, layout);
    m_page->addVideoView(s->view());
    m_list->addWidget(s);
    return s;
}

void FeedView::askToSignIn(const QString &title, const QString &hint)
{
    m_state->set(u"user-identity"_s, title, hint);
    m_state->setAction(tr("Sign In…"), [this] { (new SignInDialog(window()))->open(); });
    m_stack->setCurrentIndex(1);
}

VideoView *FeedView::view(const QString &title)
{
    if (m_views.contains(title))
        return m_views[title];
    VideoView *v = m_list->add(title, {}, m_layout, removable);
    m_page->addVideoView(v);
    if (removable)
        connect(v, &VideoView::removeRequested, this, [this, v](int row) {
            if (onRemove)
                onRemove(v, row);
        });
    m_views[title] = v;
    return v;
}

QString FeedView::day(const Video &v)
{
    // The engine only gives words ("3 hours ago"); anything unrecognized stays in one group.
    static const QRegularExpression today(u"\\b(second|minute|hour)s?\\b"_s), one(u"\\b1 day\\b"_s), days(u"\\bdays\\b"_s),
        older(u"\\b(week|month|year)s?\\b"_s);
    const QString t = v.age + ' '_L1 + v.views;
    return v.live || v.upcoming || t.contains(today) ? tr("Today")
        : t.contains(one)                            ? tr("Yesterday")
        : t.contains(days)                           ? tr("This week")
        : t.contains(older)                          ? tr("Earlier")
                                                     : QString();
}

void FeedView::row(const FeedGroup &g)
{
    const auto all = [&](auto f) { return std::all_of(g.items.begin(), g.items.end(), f); };
    if (g.title.isEmpty() && std::none_of(g.items.begin(), g.items.end(), [](const Video &v) { return v.kind == Video::Video_; }))
        return; // links to the channel's own pages
    const auto layout = all([](const Video &x) { return x.shorts; })   ? VideoView::Portrait
        : all([](const Video &x) { return x.kind == Video::Channel; }) ? VideoView::People
                                                                       : m_layout;
    auto *s = shelf(g.title, layout);
    s->setVideos(g.items);
    if (!g.more)
        return;
    auto handle = std::make_shared<QString>(g.handle);
    connect(s, &Shelf::nearEnd, s, [this, s, handle] {
        if (handle->isEmpty() || s->count() > 300)
            return;
        const int before = s->count();
        Engine::self().groups(
            u"more"_s, {{u"group"_s, std::exchange(*handle, QString())}}, s,
            [this, s, handle](const QList<FeedGroup> &more) {
                for (const FeedGroup &m : more) {
                    s->append(m.items);
                    m_videos += m.items;
                    *handle = m.more ? m.handle : QString();
                }
            },
            [s, handle, before](const QString &error) {
                if (!error.isEmpty() || s->count() == before)
                    handle->clear();
            });
    });
}

void FeedView::add(QList<FeedGroup> groups)
{
    if (each)
        for (FeedGroup &g : groups)
            for (Video &v : g.items)
                each(v);
    for (const FeedGroup &g : std::as_const(groups)) {
        m_videos += g.items;
        if (m_mode == Rows) {
            if (!g.items.isEmpty())
                row(g);
            continue;
        }
        if (m_mode == Titles) {
            if (g.items.isEmpty())
                continue;
            const auto all = [&](auto f) { return std::all_of(g.items.begin(), g.items.end(), f); };
            if (all([](const Video &x) { return x.shorts; })) {
                if (!onShorts || !onShorts(g))
                    shelf(g.title.isEmpty() ? tr("Shorts") : g.title, VideoView::Portrait)->setVideos(g.items);
                continue;
            }
            const auto layout = all([](const Video &x) { return x.kind == Video::Channel; }) ? VideoView::People : m_layout;
            VideoView *v = m_list->add(g.title, g.items, layout, removable);
            m_page->addVideoView(v);
            if (g.more)
                showMoreFor(g, v);
        } else {
            m_tail = g.more ? g.handle : QString();
            for (const Video &x : g.items)
                static_cast<VideoModel *>(view(m_mode == Days ? day(x) : QString())->model())->append({x});
        }
    }
    if (onGroups)
        onGroups(groups);
    if (afterFirst && !m_videos.isEmpty())
        std::exchange(afterFirst, nullptr)(), afterFailure = nullptr;
}

// A group comes with a handful of videos and a handle for the rest. The button asks for them. So does the grid by
// itself while its rows are not full: a wide window fits more cards side by side than the group brought.
void FeedView::showMoreFor(const FeedGroup &g, VideoView *v)
{
    auto *b = flatButton("arrow-down", tr("Show More"));
    m_list->addWidget(b);
    connect(b, &QToolButton::clicked, this, [this, v, b, handle = std::make_shared<QString>(g.handle)] {
        b->setEnabled(false);
        moreGroups(
            *handle, b,
            [this, v, b, handle](const QList<FeedGroup> &more) {
                for (const FeedGroup &m : more) {
                    static_cast<VideoModel *>(v->model())->append(m.items);
                    m_videos += m.items;
                    *handle = m.handle;
                    b->setVisible(m.more && !m.items.isEmpty());
                }
            },
            [b](const QString &error) {
                b->setEnabled(true);
                if (!error.isEmpty())
                    b->hide();
            });
    });
    auto fills = std::make_shared<int>(0); // asked by itself at this width; a few groups fill any row
    auto fill = [v, b, fills] {
        const int n = v->model()->rowCount(), c = v->columns();
        const bool enough = n >= c && (n % c == 0 || n % c >= c / 2); // the first row full, the last at least half
        if (b->isHidden() || !b->isEnabled() || c < 2 || enough || *fills >= 6)
            return;
        ++*fills;
        b->click();
    };
    connect(v, &VideoView::columnsChanged, b, [fill, fills, b] {
        *fills = 0;
        QTimer::singleShot(0, b, fill);
    });
    connect(v->model(), &QAbstractItemModel::rowsInserted, b, [fill, b] { QTimer::singleShot(0, b, fill); });
    QTimer::singleShot(0, b, fill);
}

void FeedView::moreGroups(const QString &handle, QObject *owner, std::function<void(QList<FeedGroup>)> got, std::function<void(QString)> done)
{
    if (!moreOf) {
        Engine::self().groups(u"more"_s, {{u"group"_s, handle}}, owner, std::move(got), std::move(done));
        return;
    }
    QTimer::singleShot(0, owner, [got, done, groups = moreOf(handle)] {
        got(groups);
        done({});
    });
}

void FeedView::loadMore()
{
    if (m_tail.isEmpty() || m_loadingMore || m_videos.size() > 2000)
        return;
    m_loadingMore = true;
    m_busy->show();
    const QString from = std::exchange(m_tail, QString());
    const qsizetype before = m_videos.size();
    m_request = Engine::self().groups(
        u"more"_s, {{u"group"_s, from}}, this, [this](const QList<FeedGroup> &g) { add(g); },
        [this, before](const QString &error) {
            m_loadingMore = false;
            m_busy->hide();
            if (!error.isEmpty() || m_videos.size() == before)
                m_tail.clear(); // the end
        });
}
