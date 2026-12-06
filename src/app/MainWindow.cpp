// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "app/MainWindow.h"

#include "app/Shell.h"
#include "app/SignInDialog.h"
#include "library/Profiles.h"
#include "app/TabPage.h"
#include "cards/CardSize.h"
#include "cards/VideoView.h"
#include "folders/PlaylistFolder.h"
#include "library/Library.h"
#include "media/Thumbnails.h"
#include "media/VideoSurface.h"
#include "notifications/BellMenu.h"
#include "pages/Page.h"
#include "player/PlayerOverlay.h"
#include "settings/Settings.h"
#include "settings/SettingsDialog.h"
#include "shorts/ShortsPool.h"
#include "shorts/ShortsView.h"
#include "theme/Glass.h"
#include "theme/GlassPane.h"
#include "theme/Glyphs.h"
#include "theme/Hero.h"
#include "theme/Metrics.h"
#include "watch/WatchPage.h"
#include "widgets/Links.h"
#include "widgets/SeeThrough.h"
#include "widgets/SideList.h"
#include "widgets/TabBar.h"
#include "widgets/TabStrip.h"
#include "widgets/Toast.h"
#include "youtube/Engine.h"
#include "youtube/StreamResolver.h"
#include "youtube/YouTube.h"

#include <QAbstractSlider>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCompleter>
#include <QInputDialog>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QOpenGLWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSlider>
#include <QSplitter>
#include <QStringListModel>
#include <QTextEdit>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
using namespace Qt::StringLiterals;

MainWindow::MainWindow(const QString &clip, bool glass)
    : m_clip(clip)
{
    setWindowTitle(u"GlassTube"_s);
    setMinimumSize(360, 300);
    ShortsView::setSampleClip(clip);
    resize(1280, 800);
    m_glass = Glass::install(this, glass);
    m_glass->setAmount(Settings::Look::glass.get());
    m_theater = Settings::Player::theater.get();

    buildToolBars();
    // The first OpenGL widget in a window that is already on screen makes Qt close and
    // reopen it. Having one from the start avoids that.
    auto *primer = new QOpenGLWidget(this);
    primer->setFixedSize(1, 1);
    primer->move(-1, -1);
    m_stack = new QStackedWidget;
    m_stack->setMinimumSize(0, 0);
    m_shell = new Shell(m_sidebar = buildSidebar(), m_stack);
    setCentralWidget(m_shell);
    connect(m_shell, &Shell::sideChanged, this, [this](Shell::Side side) {
        for (int i = 0; i < m_sections->count(); ++i) { // icons only: the words move to the tooltip
            auto *it = m_sections->item(i);
            const QString words = it->data(Qt::UserRole + 1).toString();
            const bool icons = side == Shell::Icons;
            it->setText(icons ? QString() : words);
            it->setToolTip(icons ? words : QString());
        }
    });
    buildActions();
    connectTabs();
    connectLibrary();
    newTab();
    m_stack->setFocus();
    if (Engine::live())
        QTimer::singleShot(300, this, [] { StreamResolver::self().warmUp(); });
}

/// The glass, the tab bar and links opened anywhere in the window.
void MainWindow::connectTabs()
{
    connect(m_glass, &Glass::changed, this, [this] {
        const auto all = findChildren<GlassPane *>();
        for (auto *p : all)
            p->update();
    });
    connect(tabs(), &QTabBar::currentChanged, this, &MainWindow::tabSwitched);
    connect(tabs(), &TabBar::closeRequested, this, &MainWindow::closeTab);
    connect(tabs(), &TabBar::newTabRequested, this, [this] { newTab(); });
    connect(tabs(), &TabBar::contextRequested, this, &MainWindow::tabMenu);
    Thumbnails::self().connectAhead();
    qApp->installEventFilter(this);
    for (int s : {6, 600}) // once the first page is there, and again after a while
        QTimer::singleShot(s * 1000, this, [this] {
            if (isVisible())
                ShortsPool::self().warm();
        });
    setAcceptDrops(true);
    connect(&Links::self(), &Links::opened, this, &MainWindow::follow);
    connect(tabs(), &TabBar::muteRequested, this, [this](int id) {
        if (TabPage *t = m_pages.value(id); t && t->player())
            t->player()->surface()->setMuted(!t->player()->surface()->muted());
    });
}

/// Notices with Undo, cards flying to the queue, and the queue's count in the sidebar.
void MainWindow::connectLibrary()
{
    m_toast = new Toast(this);
    connect(&Library::self(), &Library::notice, m_toast, &Toast::show);
    connect(&Library::self(), &Library::queuedFrom, this, [this](const QPixmap &pm, const QRect &from) {
        for (int i = 0; i < m_sections->count(); ++i)
            if (m_sections->item(i)->data(Qt::UserRole) == u"Queue"_s && m_sidebar->isVisible()) {
                const QRect r = m_sections->visualItemRect(m_sections->item(i));
                Hero::fly(this, pm, from, m_sections->viewport()->mapToGlobal(QPoint(r.left() + 18, r.center().y())));
            }
    });
    const auto queueCount = [this] {
        for (int i = 0; i < m_sections->count(); ++i)
            if (m_sections->item(i)->data(Qt::UserRole) == u"Queue"_s) {
                const qsizetype n = Library::self().queue().size();
                const QString words = n ? tr("Queue  (%1)").arg(n) : tr("Queue");
                m_sections->item(i)->setData(Qt::UserRole + 1, words);
                if (m_shell->side() != Shell::Icons)
                    m_sections->item(i)->setText(words);
            }
    };
    connect(&Library::self(), &Library::queueChanged, this, queueCount);
    queueCount();
}

TabBar *MainWindow::tabs() const
{
    return m_strip->bar();
}

TabPage *MainWindow::pageAt(int index) const
{
    return m_pages.value(tabs()->idAt(index));
}

TabPage *MainWindow::page() const
{
    return pageAt(tabs()->currentIndex());
}

WatchPage *MainWindow::watch() const
{
    TabPage *p = page();
    return p ? p->watch() : nullptr;
}

int MainWindow::idOf(TabPage *p) const
{
    return m_pages.key(p, -1);
}

TabPage *MainWindow::newTab(bool activate, const QString &section, const Video *asleep)
{
    const int id = m_nextId++;
    auto *p = new TabPage(m_clip);
    m_pages[id] = p;
    m_stack->addWidget(p);
    connect(p, &TabPage::changed, this, [this, p] { syncTab(p); });
    connect(p, &TabPage::openInNewTab, this, [this](const Video &v) { openVideo(v, true, false); });
    connect(p, &TabPage::fullscreenRequested, this, &MainWindow::toggleFullscreen);
    connect(p, &TabPage::theaterRequested, this, &MainWindow::toggleTheater);
    connect(p, &TabPage::playbackChanged, this, [this, p] {
        syncTab(p);
        limitDecoding();
    });
    connect(p, &TabPage::activateRequested, this, [this, p] {
        tabs()->setCurrentIndex(tabs()->indexOfId(idOf(p)));
        setWindowState(windowState() & ~Qt::WindowMinimized);
        show();
        activateWindow();
    });
    asleep ? p->later(*asleep) : p->goSection(section);
    const int i = tabs()->addPage(id, p->title(), p->icon(), tabs()->currentIndex() + 1);
    if (activate)
        tabs()->setCurrentIndex(i);
    tabSwitched();
    return p;
}

void MainWindow::openVideo(const Video &v, bool inNewTab, bool activate)
{
    TabPage *p = inNewTab ? newTab(activate) : page();
    p->goVideo(v);
}

void MainWindow::closeTab(int id)
{
    TabPage *p = m_pages.value(id);
    if (!p || tabs()->closing(id))
        return;
    if (m_pages.size() == 1) {
        close();
        return;
    }
    m_closed << qMakePair(p->place().section, p->place().video);
    m_pages.remove(id);
    // Move to a neighbour first, so the closing tab is never shown empty.
    if (tabs()->currentIndex() == tabs()->indexOfId(id)) {
        int i = tabs()->currentIndex() + 1;
        while (i < tabs()->count() && !pageAt(i))
            ++i;
        if (i >= tabs()->count())
            for (i = tabs()->currentIndex() - 1; i >= 0 && !pageAt(i); --i) { }
        tabs()->setCurrentIndex(i);
    }
    m_stack->removeWidget(p);
    p->deleteLater();
    tabs()->removePage(id);
}

void MainWindow::reopenTab()
{
    if (m_closed.isEmpty())
        return;
    const auto [section, video] = m_closed.takeLast();
    TabPage *p = newTab();
    if (section.isEmpty())
        p->goVideo(video);
    else
        p->goSection(section);
}

void MainWindow::tabSwitched()
{
    TabPage *p = page();
    if (!p)
        return;
    m_stack->setCurrentWidget(p);
    if (!m_restoring)
        p->wake();
    if (WatchPage *w = p->watch()) {
        w->setTheater(m_theater);
        w->overlay()->setFocus();
    }
    syncTab(p);
    syncChrome();
    limitDecoding();
}

void MainWindow::syncTab(TabPage *p)
{
    const int i = tabs()->indexOfId(idOf(p));
    if (i < 0)
        return;
    if (tabs()->tabText(i) != p->title()) {
        tabs()->setTabText(i, QString(p->title()).replace('&'_L1, "&&"_L1));
        tabs()->setTabToolTip(i, p->title());
    }
    tabs()->setTabIcon(i, p->icon());
    tabs()->setSound(idOf(p), p->audible(), p->player() && p->player()->surface()->muted() && p->audible());
    if (p != page())
        return;
    if (p->place().section != m_shownSection && !p->onVideo()) { // the sidebar shows where one is
        m_shownSection = p->place().section;
        const QSignalBlocker b(m_sections);
        QListWidgetItem *here = nullptr;
        const QString s = m_shownSection.startsWith("Short:"_L1) ? u"Shorts"_s : m_shownSection;
        for (int k = 0; k < m_sections->count(); ++k)
            if (m_sections->item(k)->data(Qt::UserRole).toString() == s)
                here = m_sections->item(k);
        m_sections->setCurrentItem(here);
        static_cast<SideList *>(m_sections)->follow();
    } else if (p->onVideo() && !m_shownSection.isEmpty()) { // nothing there is open, so anything can be chosen
        m_shownSection.clear();
        const QSignalBlocker b(m_sections);
        m_sections->setCurrentItem(nullptr);
        static_cast<SideList *>(m_sections)->follow();
    }
    if (WatchPage *w = p->watch(); w && w->theater() != m_theater)
        w->setTheater(m_theater);
    m_back->setEnabled(p->canBack());
    m_forward->setEnabled(p->canForward());
    setWindowTitle(p->title() + u" - GlassTube"_s);
    const QSignalBlocker b(m_sections);
    QListWidgetItem *here = nullptr;
    if (!p->onVideo())
        for (int k = 0; k < m_sections->count(); ++k) {
            const QString s = m_sections->item(k)->data(Qt::UserRole).toString();
            if (!s.isEmpty() && (p->place().section == s || p->place().section.startsWith(s.chopped(1) + ':'_L1)))
                here = m_sections->item(k);
        }
    m_sections->setCurrentItem(here);
    if (!here)
        m_sections->clearSelection();
    syncChrome();
}

void MainWindow::syncChrome()
{
    const bool full = isFullScreen();
    WatchPage *w = watch();
    m_tabRow->setVisible(!full);
    m_bar->setVisible(!full);
    m_shell->setForcedHidden(full || (w && m_theater));
    for (TabPage *p : std::as_const(m_pages))
        if (p->player())
            p->player()->setFullscreen(full && p->watch() == w && w);
    m_escape->setEnabled(full);
}

void MainWindow::toggleTheater()
{
    WatchPage *w = watch();
    if (!w)
        return;
    if (isFullScreen())
        toggleFullscreen();
    m_theater = !m_theater;
    Settings::Player::theater.set(m_theater);
    w->setTheater(m_theater);
    syncChrome();
}

void MainWindow::toggleFullscreen()
{
    // Only this one flag changes: maximized, tiled, position and size are KWin's to keep.
    if (isFullScreen()) {
        setWindowState(windowState() & ~Qt::WindowFullScreen);
    } else if (watch()) {
        watch()->setPip(false);
        setWindowState(windowState() | Qt::WindowFullScreen);
        watch()->overlay()->setFocus();
    }
}

void MainWindow::togglePip()
{
    if (WatchPage *w = watch()) {
        if (isFullScreen())
            toggleFullscreen();
        w->setPip(!w->pip());
    } else if (page() && page()->player() && page()->player()->pip()) { // back to where it was
        page()->goVideo(page()->player()->video());
    }
}

static Link linkIn(const QString &text)
{
    const QString t = text.trimmed();
    static const QRegularExpression address(u"^(https?://|www\\.|youtu\\.be/|(m\\.|music\\.)?youtube\\.com/)\\S+$"_s,
                                            QRegularExpression::CaseInsensitiveOption);
    return address.match(t).hasMatch() ? Link::fromUrl(t) : Link();
}

bool MainWindow::openLink(const QString &text, bool inNewTab)
{
    const Link l = linkIn(text);
    if (l.kind == Link::None || l.kind == Link::Web) // the search box is not an address bar
        return false;
    if (inNewTab && l.kind == Link::Video) {
        Video v;
        v.id = l.id;
        v.linkSeconds = l.seconds;
        openVideo(v, true);
    } else {
        follow(l, inNewTab);
    }
    return true;
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasText() && linkIn(e->mimeData()->text()).kind > Link::Seek && linkIn(e->mimeData()->text()).kind != Link::Web)
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e)
{
    if (openLink(e->mimeData()->text(), true))
        e->acceptProposedAction();
}

void MainWindow::changeEvent(QEvent *e)
{
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange) // also when KWin changes it
        syncChrome();
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    qApp->removeEventFilter(this);
    Library::self().setSession(session());
    e->accept();
}

QJsonObject MainWindow::session() const
{
    QJsonArray list;
    for (int i = 0; i < tabs()->count(); ++i) {
        TabPage *p = pageAt(i);
        if (!p)
            continue;
        const auto &place = p->place();
        if (p->onVideo() && YouTube::isReal(place.video.id)) {
            const Video &v = place.video;
            list << QJsonObject {{u"id"_s, v.id},
                                 {u"title"_s, v.title},
                                 {u"channel"_s, v.channel},
                                 {u"channelId"_s, v.channelId},
                                 {u"seconds"_s, v.seconds},
                                 {u"list"_s, v.listId},
                                 {u"at"_s, p->player() && !p->asleep() ? p->player()->surface()->position() : double(v.startSeconds)},
                                 {u"current"_s, i == tabs()->currentIndex()}};
        } else if (!p->onVideo() && !place.section.startsWith("List:"_L1) && !place.section.startsWith("Short:"_L1)) { // those name things only this run knows
            list << QJsonObject {{u"section"_s, place.section}, {u"current"_s, i == tabs()->currentIndex()}};
        }
    }
    return {{u"tabs"_s, list}, {u"geometry"_s, QString::fromLatin1(saveGeometry().toBase64())}};
}

/// The tabs of last time. Videos wait until their tab is looked at; only the one in front loads, paused.
void MainWindow::restore(const QJsonObject &o)
{
    if (const QByteArray g = QByteArray::fromBase64(o["geometry"_L1].toString().toLatin1()); !g.isEmpty())
        restoreGeometry(g);
    const auto list = o["tabs"_L1].toArray();
    TabPage *front = nullptr;
    TabPage *const home = page();
    bool homeUsed = false;
    m_restoring = true;
    for (const auto &x : list) {
        const QJsonObject t = x.toObject();
        TabPage *p = nullptr;
        tabs()->setCurrentIndex(tabs()->count() - 1); // in their old order
        if (t.contains("section"_L1)) {
            const QString s = t["section"_L1].toString();
            p = s == "Home"_L1 && !homeUsed && tabs()->count() == 1 ? home : newTab(false, s);
            homeUsed |= p == home;
        } else {
            Video v;
            v.id = t["id"_L1].toString();
            v.title = t["title"_L1].toString();
            v.channel = t["channel"_L1].toString();
            v.channelId = t["channelId"_L1].toString();
            v.seconds = t["seconds"_L1].toInt();
            v.listId = t["list"_L1].toString();
            v.startSeconds = int(t["at"_L1].toDouble());
            if (!YouTube::isReal(v.id))
                continue;
            p = newTab(false, {}, &v);
        }
        if (t["current"_L1].toBool())
            front = p;
    }
    if (front && front != home)
        tabs()->setCurrentIndex(tabs()->indexOfId(idOf(front)));
    // The tab the window began with stays only if it was there, or if it is the only one.
    if (tabs()->count() > 1 && !homeUsed)
        closeTab(idOf(home));
    m_restoring = false;
    tabSwitched();
}

void MainWindow::cycle(int d)
{
    const int n = tabs()->count();
    for (int k = 1; k <= n; ++k) {
        const int i = ((tabs()->currentIndex() + d * k) % n + n) % n;
        if (pageAt(i)) {
            tabs()->setCurrentIndex(i);
            return;
        }
    }
}

void MainWindow::tabMenu(int id, const QPoint &global)
{
    TabPage *p = m_pages.value(id);
    if (!p)
        return;
    auto *m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    connect(m->addAction(Glyphs::theme("tab-new"), tr("New Tab")), &QAction::triggered, this, [this] { newTab(); });
    connect(m->addAction(Glyphs::theme("tab-duplicate", "edit-copy"), tr("Duplicate")), &QAction::triggered, this, [this, id] {
        if (TabPage *from = m_pages.value(id)) {
            const TabPage::Place at = from->place();
            TabPage *to = newTab();
            at.section.isEmpty() ? to->goVideo(at.video) : to->goSection(at.section);
        }
    });
    if (p->player()) {
        const bool muted = p->player()->surface()->muted();
        connect(m->addAction(Glyphs::theme(muted ? "audio-volume-high" : "audio-volume-muted"), muted ? tr("Unmute Tab") : tr("Mute tab")), &QAction::triggered,
                this, [this, id, muted] {
                    if (TabPage *t = m_pages.value(id); t && t->player())
                        t->player()->surface()->setMuted(!muted);
                });
    }
    m->addSeparator();
    connect(m->addAction(Glyphs::theme("tab-close", "window-close"), tr("Close")), &QAction::triggered, this, [this, id] { closeTab(id); });
    const auto closeWhere = [this, id](std::function<bool(int)> f) {
        const int at = tabs()->indexOfId(id);
        QList<int> ids;
        for (int i = 0; i < tabs()->count(); ++i)
            if (i != at && f(i - at))
                ids << tabs()->idAt(i);
        for (int other : std::as_const(ids))
            closeTab(other);
    };
    connect(m->addAction(tr("Close other tabs")), &QAction::triggered, this, [closeWhere] { closeWhere([](int) { return true; }); });
    connect(m->addAction(tr("Close tabs to the right")), &QAction::triggered, this, [closeWhere] { closeWhere([](int d) { return d > 0; }); });
    QAction *re = m->addAction(Glyphs::theme("edit-undo"), tr("Reopen Closed Tab"));
    re->setEnabled(!m_closed.isEmpty());
    connect(re, &QAction::triggered, this, &MainWindow::reopenTab);
    m->popup(global);
}

QAction *MainWindow::action(const QString &text, const QList<QKeySequence> &keys, std::function<void()> f, bool repeat)
{
    auto *a = new QAction(text, this);
    a->setShortcuts(keys);
    a->setAutoRepeat(repeat);
    connect(a, &QAction::triggered, this, std::move(f));
    addAction(a);
    return a;
}

WatchPage *MainWindow::activePlayer() const
{
    if (WatchPage *w = watch())
        return w;
    return page() && page()->player() && (page()->player()->pip() || page()->audible()) ? page()->player() : nullptr;
}

/// Hidden players keep their sound without decoding pictures no one can see.
void MainWindow::limitDecoding()
{
    for (int i = 0; i < tabs()->count(); ++i) {
        TabPage *p = pageAt(i);
        if (!p || !p->player())
            continue;
        const bool seen = p == page() || p->player()->pip();
        p->player()->surface()->setVideoDecoding(seen || !p->player()->surface()->playing());
    }
}

void MainWindow::toggleBell()
{
    if (!m_bellMenu) {
        m_bellMenu = new BellMenu(this);
        connect(m_bellMenu, &BellMenu::openVideo, this, [this](const Video &v, bool newTab) { openVideo(v, newTab, false); });
        connect(m_bellMenu, &BellMenu::openSection, this, [this](const QString &s) { page()->goSection(s); });
        connect(m_bellMenu, &BellMenu::signInWanted, this, [this] { (new SignInDialog(this))->open(); });
        connect(m_bellMenu, &QMenu::aboutToHide, this, [this] { m_bellHid.start(); });
    }
    if (m_bellMenu->isVisible() || (m_bellHid.isValid() && m_bellHid.elapsed() < 250)) { // the click on the bell has just closed it
        m_bellMenu->close();
        return;
    }
    if (isFullScreen())
        toggleFullscreen();
    QWidget *under = m_bell->isVisible() ? m_bar->widgetForAction(m_bell) : nullptr;
    m_bellMenu->drop(under, height() - 110);
}

void MainWindow::follow(const Link &l, bool inNewTab)
{
    if (isFullScreen() && l.kind != Link::Video && l.kind != Link::Web)
        toggleFullscreen();
    const auto section = [this, inNewTab](const QString &s) { (inNewTab ? newTab(false) : page())->goSection(s); };
    switch (l.kind) {
    case Link::Video: {
        Video v;
        v.id = l.id;
        v.shorts = l.isShort;
        v.linkSeconds = l.seconds;
        openVideo(v, inNewTab, false);
        break;
    }
    case Link::List:
        if (!inNewTab && !l.id.startsWith("RD"_L1) && page()) {
            Video list;
            list.kind = Video::List;
            list.listId = l.id;
            PlaylistFolder::open(page(), list);
            break;
        }
        section(u"Channel:VL%1|%2"_s.arg(l.id, tr("Playlist")));
        break;
    case Link::Channel:
        section(u"Channel:%1|%2"_s.arg(l.id, tr("Channel")));
        break;
    case Link::Tag:
    case Link::Search:
        section(u"Search:"_s + l.id);
        break;
    case Link::Web:
        QDesktopServices::openUrl(QUrl(l.url));
        break;
    case Link::Handle:
        if (!Engine::live()) {
            section(u"Search:"_s + l.id);
            break;
        }
        // The engine has no lookup by handle; a channel search finds the one that carries it.
        Engine::self().groups(
            u"search"_s, {{u"query"_s, l.id}, {u"options"_s, 1 << 9}}, this,
            [this, l, inNewTab](const QList<FeedGroup> &groups) {
                Video hit;
                for (const FeedGroup &g : groups)
                    for (const Video &v : g.items)
                        if (hit.channelId.isEmpty() && v.kind == Video::Channel && v.handleName.compare(l.id, Qt::CaseInsensitive) == 0)
                            hit = v;
                if (!page())
                    return;
                TabPage *t = inNewTab ? newTab(false) : page();
                if (hit.channelId.isEmpty())
                    t->goSection(u"Search:"_s + l.id);
                else
                    t->goSection(u"Channel:%1|%2"_s.arg(hit.channelId, hit.title));
            },
            [](const QString &error) {
                if (!error.isEmpty())
                    Q_EMIT Library::self().notice(error, {});
            });
        break;
    case Link::Seek:
    case Link::None:
        break;
    }
}

void MainWindow::playerAction(const QString &text, const QList<QKeySequence> &keys, std::function<void(PlayerOverlay *)> f, bool repeat)
{
    action(
        text, keys,
        [this, f] {
            if (WatchPage *w = activePlayer())
                f(w->overlay());
        },
        repeat);
}

void MainWindow::buildActions()
{
    const double jump = 10; // seconds for Left/Right and J/L
    using K = QKeySequence;
    playerAction(tr("Play or Pause"), {K(Qt::Key_K), K(Qt::Key_Space)}, [](auto *o) { o->togglePlay(); });
    playerAction(tr("Back 10 Seconds"), {K(Qt::Key_Left), K(Qt::Key_J)}, [jump](auto *o) { o->skip(-jump); }, true);
    playerAction(tr("Forward 10 Seconds"), {K(Qt::Key_Right), K(Qt::Key_L)}, [jump](auto *o) { o->skip(jump); }, true);
    playerAction(tr("Volume Up"), {K(Qt::Key_Up)}, [](auto *o) { o->changeVolume(5); }, true);
    playerAction(tr("Volume Down"), {K(Qt::Key_Down)}, [](auto *o) { o->changeVolume(-5); }, true);
    playerAction(tr("Mute"), {K(Qt::Key_M)}, [](auto *o) { o->toggleMute(); });
    playerAction(tr("Subtitles"), {K(Qt::Key_C)}, [](auto *o) { o->toggleCaptions(); });
    playerAction(tr("Save a screenshot"), {K(Qt::Key_S)}, [](auto *o) { o->takeScreenshot(); });
    playerAction(tr("SponsorBlock: mark where a part starts or ends"), {K(Qt::Key_Semicolon)}, [](auto *o) { Q_EMIT o->markRequested(); });
    playerAction(tr("Zoom and colors"), {K(Qt::Key_Z)}, [](auto *o) { o->togglePicture(); });
    action(tr("Write a Note"), {K(Qt::Key_N)}, [this] {
        WatchPage *w = activePlayer();
        if (!w)
            return;
        if (!watch() && page()) // playing elsewhere: back to it
            page()->goVideo(w->video());
        w->writeNote();
    });
    playerAction(tr("Larger Captions"), {K(Qt::Key_Plus), K(Qt::Key_Equal)}, [](auto *o) { o->captionSize(1); }, true);
    playerAction(tr("Smaller Captions"), {K(Qt::Key_Minus)}, [](auto *o) { o->captionSize(-1); }, true);
    playerAction(tr("Caption Text Opacity"), {K(Qt::Key_O)}, [](auto *o) { o->captionOpacity(false); });
    playerAction(tr("Caption Window Opacity"), {K(Qt::Key_W)}, [](auto *o) { o->captionOpacity(true); });
    playerAction(tr("Comments Over the Video"), {K(Qt::SHIFT | Qt::Key_C)}, [](auto *o) { o->toggleTimed(); });
    playerAction(tr("Faster"), {K(Qt::Key_Greater), K(Qt::SHIFT | Qt::Key_Greater)}, [](auto *o) { o->changeSpeed(1); });
    playerAction(tr("Slower"), {K(Qt::Key_Less), K(Qt::SHIFT | Qt::Key_Less)}, [](auto *o) { o->changeSpeed(-1); });
    playerAction(tr("Next Frame"), {K(Qt::Key_Period)}, [](auto *o) { o->frame(true); }, true);
    playerAction(tr("Previous Frame"), {K(Qt::Key_Comma)}, [](auto *o) { o->frame(false); }, true);
    playerAction(tr("Start"), {K(Qt::Key_Home)}, [](auto *o) { o->seekFraction(0); });
    playerAction(tr("End"), {K(Qt::Key_End)}, [](auto *o) { o->seekFraction(1); });
    playerAction(tr("Next Chapter"), {K(Qt::CTRL | Qt::Key_Right)}, [](auto *o) { o->jumpChapter(1); });
    playerAction(tr("Previous Chapter"), {K(Qt::CTRL | Qt::Key_Left)}, [](auto *o) { o->jumpChapter(-1); });
    for (int d = 0; d <= 9; ++d)
        playerAction(tr("Jump to %1%").arg(d * 10), {K(Qt::Key_0 + d)}, [d](auto *o) { o->seekFraction(d / 10.0); });
    action(tr("Theater Mode"), {K(Qt::Key_T)}, [this] { toggleTheater(); });
    action(tr("Full Screen"), {K(Qt::Key_F), K(Qt::Key_F11)}, [this] { toggleFullscreen(); });
    m_escape = action(tr("Exit Full Screen"), {K(Qt::Key_Escape)}, [this] { toggleFullscreen(); });
    m_escape->setEnabled(false);
    action(tr("Picture in Picture"), {K(Qt::Key_P), K(Qt::Key_I)}, [this] { togglePip(); });
    playerAction(tr("Skip Segment"), {K(Qt::Key_Return), K(Qt::Key_Enter)}, [](auto *o) { o->takeOffer(); });
    action(tr("Next Video"), {K(Qt::SHIFT | Qt::Key_N)}, [this] {
        if (watch())
            watch()->playNext();
    });
    action(tr("Previous Video"), {K(Qt::SHIFT | Qt::Key_P)}, [this] {
        if (watch())
            page()->back();
    });
    action(tr("Search"), {K(Qt::CTRL | Qt::Key_L), K(Qt::Key_Slash)}, [this] {
        if (isFullScreen())
            toggleFullscreen();
        openSearch(true);
    });
    action(tr("Home"), {K(Qt::ALT | Qt::Key_Home)}, [this] { stopAndGoHome(); });
    action(tr("Side Panel"), {K(Qt::Key_F10)}, [this] {
        if (watch())
            watch()->setPanelShown(!watch()->panelShown());
    });

    action(tr("New Tab"), {K(Qt::CTRL | Qt::Key_T)}, [this] { newTab(); });
    action(tr("Close tab"), {K(Qt::CTRL | Qt::Key_W), K(Qt::CTRL | Qt::Key_F4)}, [this] { closeTab(idOf(page())); });
    action(tr("Reopen Closed Tab"), {K(Qt::CTRL | Qt::SHIFT | Qt::Key_T)}, [this] { reopenTab(); });
    action(tr("Next Tab"), {K(Qt::CTRL | Qt::Key_Tab), K(Qt::CTRL | Qt::Key_PageDown)}, [this] { cycle(1); }, true);
    action(
        tr("Previous Tab"), {K(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab), K(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), K(Qt::CTRL | Qt::Key_PageUp)},
        [this] { cycle(-1); }, true);
    for (int n = 1; n <= 9; ++n)
        action(tr("Tab %1").arg(n), {K(Qt::CTRL | Qt::Key(Qt::Key_0 + n))},
               [this, n] { tabs()->setCurrentIndex(n == 9 ? tabs()->count() - 1 : qMin(n - 1, tabs()->count() - 1)); });
}

/// "I am done with this video": stops what is playing and shows Home in this tab, whatever "When I leave a playing
/// video" says. Paused, the video is neither floated nor kept as sound, and its place is remembered.
void MainWindow::stopAndGoHome()
{
    if (!page())
        return;
    if (isFullScreen())
        toggleFullscreen();
    if (WatchPage *w = activePlayer()) {
        w->setPip(false);
        w->surface()->setPaused(true);
    }
    page()->goSection(u"Home"_s);
}

/// Tab from anywhere but a text field, a list of cards or the watch page goes to the first card of the page. From
/// there the arrows move, Enter plays, and Tab goes on as usual. True when the key was used for that.
bool MainWindow::tabToCards(QObject *o, QKeyEvent *k)
{
    if (k->key() != Qt::Key_Tab || k->modifiers() != Qt::NoModifier || !page() || watch())
        return false;
    auto *w = qobject_cast<QWidget *>(o);
    QWidget *focus = QApplication::focusWidget();
    if (!w || w->window() != this || !(w == focus || (!focus && w == this))) // the widget the key is really for
        return false;
    if (qobject_cast<VideoView *>(w) || qobject_cast<QLineEdit *>(w) || qobject_cast<QTextEdit *>(w) || qobject_cast<QPlainTextEdit *>(w))
        return false;
    VideoView *v = VideoView::firstIn(page());
    if (!v)
        return false;
    v->takeKeyboard(v->currentIndex().isValid() ? v->currentIndex() : v->model()->index(0, 0));
    return true;
}

bool MainWindow::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_search && e->type() == QEvent::FocusOut && m_searchOpen)
        QTimer::singleShot(150, this, [this] { // a suggestion may be what was clicked
            if (!m_search->hasFocus())
                openSearch(false);
        });
    if (e->type() == QEvent::KeyPress && tabToCards(o, static_cast<QKeyEvent *>(e)))
        return true;
    // Single-key shortcuts must not steal from text fields, lists, sliders or tabs.
    if (e->type() == QEvent::ShortcutOverride) {
        auto *w = qobject_cast<QWidget *>(o);
        auto *k = static_cast<QKeyEvent *>(e);
        const bool plain = !(k->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
        const bool function = k->key() >= Qt::Key_F1 && k->key() <= Qt::Key_F35;
        if (w && w->window() == this && plain && !function) {
            const bool text = qobject_cast<QLineEdit *>(w) || qobject_cast<QTextEdit *>(w) || qobject_cast<QPlainTextEdit *>(w);
            const bool navigates
                = qobject_cast<QAbstractItemView *>(w) || qobject_cast<QAbstractSlider *>(w) || qobject_cast<QTabBar *>(w) || qobject_cast<QComboBox *>(w);
            const bool enter = k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter;
            const bool presses = qobject_cast<QAbstractButton *>(w) && k->key() == Qt::Key_Space;
            static const QSet<int> nav {Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down, Qt::Key_Home, Qt::Key_End};
            // A "Show More" reached with the arrows keeps them, and Enter, for itself
            const bool cardStop = w->property("cardKeys").toBool();
            if ((text && k->key() != Qt::Key_Escape) || presses || ((navigates || cardStop) && (enter || nav.contains(k->key())))) {
                e->accept();
                return true;
            }
        }
    } else if (e->type() == QEvent::MouseButtonPress && page()) {
        const auto b = static_cast<QMouseEvent *>(e)->button();
        auto *w = qobject_cast<QWidget *>(o);
        if (w && w->window() == this && (b == Qt::BackButton || b == Qt::ForwardButton)) {
            b == Qt::BackButton ? page()->back() : page()->forward();
            return true;
        }
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::setGlassAmount(int percent)
{
    m_glass->setAmount(percent);
}

void MainWindow::buildToolBars()
{
    setContextMenuPolicy(Qt::PreventContextMenu);
    m_tabRow = addToolBar(tr("Tabs"));
    m_tabRow->setMovable(false);
    m_tabRow->addWidget(m_strip = new TabStrip);
    addToolBarBreak();
    m_bar = addToolBar(tr("Main Toolbar"));
    m_bar->setMovable(false);
    m_bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_back = addBarAction("go-previous", tr("Back"), QKeySequence(Qt::ALT | Qt::Key_Left), [this] { page()->back(); });
    m_forward = addBarAction("go-next", tr("Forward"), QKeySequence(Qt::ALT | Qt::Key_Right), [this] { page()->forward(); });
    m_refresh = addBarAction("view-refresh", tr("Refresh"), QKeySequence(Qt::Key_F5), [this] { page()->reload(); });
    addBarAction("sidebar-show", tr("Sidebar"), QKeySequence(Qt::Key_F9), [this] {
        if (watch() && m_theater && m_shell->size() > Metrics::Compact)
            toggleTheater();
        m_shell->toggle();
    });
    addBarSpacer();
    m_searchAction = m_bar->addWidget(buildSearchField());
    m_search->installEventFilter(this);
    addBarSpacer();
    m_bell = addBarAction("notifications", tr("Notifications"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), [this] { toggleBell(); });
    m_searchButton = new QToolButton;
    m_searchButton->setIcon(Glyphs::theme("search"));
    m_searchButton->setToolTip(tr("Search (Ctrl+L)"));
    connect(m_searchButton, &QToolButton::clicked, this, [this] { openSearch(true); });
    m_bar->addWidget(m_searchButton)->setVisible(false);
    buildAccount();
    buildSuggestions();
    buildMenu();
}

QAction *MainWindow::addBarAction(const char *icon, const QString &text, const QKeySequence &key, std::function<void()> f)
{
    QAction *a = m_bar->addAction(Glyphs::theme(icon), text);
    a->setShortcut(key);
    a->setToolTip(u"%1 (%2)"_s.arg(text, key.toString(QKeySequence::NativeText)));
    connect(a, &QAction::triggered, this, f);
    return a;
}

/// Room that grows, so that the search field sits in the middle.
void MainWindow::addBarSpacer()
{
    auto *w = new QWidget;
    w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_spacers << m_bar->addWidget(w);
}

/// Searching, or opening a pasted link.
QLineEdit *MainWindow::buildSearchField()
{
    m_search = new QLineEdit;
    m_search->setPlaceholderText(tr("Search or paste a link"));
    m_search->setClearButtonEnabled(true);
    m_search->addAction(Glyphs::theme("search"), QLineEdit::LeadingPosition);
    m_search->setMinimumWidth(120);
    m_search->setMaximumWidth(520);
    m_search->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        const QString t = m_search->text().trimmed();
        if (t.isEmpty())
            return;
        if (openLink(t, false))
            m_search->clear();
        else
            page()->goSection(u"Search:"_s + t);
        page()->setFocus();
    });
    return m_search;
}

/// The menu behind the button at the end of the toolbar.
void MainWindow::buildMenu()
{
    auto *menu = m_menu = new QMenu(this);
    addGlassSlider(menu);
    menu->addSeparator();
    auto *cards = menu->addMenu(Glyphs::theme("view-grid-symbolic", "view-grid"), tr("Card Size"));
    cards->addAction(Glyphs::theme("zoom-in"), tr("Larger"), QKeySequence(Qt::CTRL | Qt::Key_Plus), this, [] { CardSize::self().change(1.15); });
    cards->addAction(Glyphs::theme("zoom-out"), tr("Smaller"), QKeySequence(Qt::CTRL | Qt::Key_Minus), this, [] { CardSize::self().change(1 / 1.15); });
    cards->addAction(tr("Normal"), QKeySequence(Qt::CTRL | Qt::Key_0), this, [] { CardSize::self().change(0); });
    for (QAction *x : cards->actions())
        addAction(x);
    menu->addSeparator();
    // What the toolbar has no room for.
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        for (QAction *x : menu->property("extra").value<QList<QAction *>>())
            menu->removeAction(x);
        QList<QAction *> extra;
        for (QAction *x : {m_forward, m_refresh, m_bell})
            if (x && !x->isVisible())
                extra << x;
        for (QAction *x : extra) {
            auto *copy = new QAction(x->icon(), x->text(), menu);
            copy->setEnabled(x->isEnabled());
            connect(copy, &QAction::triggered, x, &QAction::trigger);
            menu->insertAction(menu->actions().value(0), copy);
            extra[extra.indexOf(x)] = copy;
        }
        menu->setProperty("extra", QVariant::fromValue(extra));
    });
    // KDE's "Configure …" is Ctrl+Shift+, ; the Less key is what that comma becomes on most keyboards.
    QAction *settings = menu->addAction(Glyphs::theme("configure"), tr("Configure GlassTube…"), this, [this] { SettingsDialog::openFor(this); });
    settings->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Comma), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Less)});
    addAction(settings);
    menu->addSeparator();
    QAction *quit = menu->addAction(Glyphs::theme("application-exit"), tr("Quit"), QKeySequence(Qt::CTRL | Qt::Key_Q), this, &QWidget::close);
    addAction(quit);
    auto *burger = m_burger = new QToolButton;
    burger->setIcon(Glyphs::theme("application-menu"));
    burger->setToolTip(tr("Menu"));
    burger->setPopupMode(QToolButton::InstantPopup);
    burger->setMenu(menu);
    m_bar->addWidget(burger);
}

/// How much of the desktop shows through the window.
void MainWindow::addGlassSlider(QMenu *menu)
{
    auto *glassBox = new QWidget;
    auto *row = new QHBoxLayout(glassBox);
    row->addWidget(new QLabel(tr("Glass")));
    auto *slider = new QSlider(Qt::Horizontal);
    auto *value = new QLabel(QString::number(m_glass->amount()));
    value->setMinimumWidth(fontMetrics().horizontalAdvance(u"100"_s));
    slider->setRange(0, 100);
    slider->setValue(m_glass->amount());
    slider->setMinimumWidth(140);
    slider->setEnabled(m_glass->active());
    row->addWidget(slider);
    row->addWidget(value);
    connect(slider, &QSlider::valueChanged, this, [this, value](int v) {
        m_glass->setAmount(v);
        Settings::Look::glass.set(v);
        value->setNum(v);
    });
    auto *wa = new QWidgetAction(menu);
    wa->setDefaultWidget(glassBox);
    menu->addAction(wa);
}

void MainWindow::buildAccount()
{
    m_account = new QToolButton;
    m_account->setIcon(Glyphs::theme("user-identity"));
    m_account->setToolTip(tr("Account"));
    m_account->setPopupMode(QToolButton::InstantPopup);
    m_account->setEnabled(Engine::live());
    auto *menu = new QMenu(m_account);
    m_account->setMenu(menu);
    m_bar->addWidget(m_account);
    if (!Engine::live())
        return;
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        auto &e = Engine::self();
        auto *group = new QActionGroup(menu);
        for (const Account &a : e.accounts()) {
            QAction *x = menu->addAction(a.name.isEmpty() ? a.email : a.name);
            x->setCheckable(true);
            x->setChecked(a.selected);
            group->addAction(x);
            connect(x, &QAction::triggered, this, [id = a.id] { Engine::self().select(id); });
        }
        if (!e.accounts().isEmpty()) {
            QAction *none = menu->addAction(tr("Browse Signed Out"));
            none->setCheckable(true);
            none->setChecked(!e.signedIn());
            group->addAction(none);
            connect(none, &QAction::triggered, this, [] { Engine::self().select(-1); });
            menu->addSeparator();
        }
        connect(menu->addAction(Glyphs::theme("list-add-user", "list-add"), e.accounts().isEmpty() ? tr("Sign In…") : tr("Add Account…")), &QAction::triggered,
                this, [this] { (new SignInDialog(this))->open(); });
        if (e.signedIn()) {
            const Account a = e.current();
            connect(menu->addAction(Glyphs::theme("system-log-out"), tr("Sign Out %1").arg(a.name)), &QAction::triggered, this, [this, a] {
                auto *q = new QMessageBox(QMessageBox::Question, tr("Sign Out?"), tr("Remove %1 from this app? You can sign in again at any time.").arg(a.name),
                                          QMessageBox::Cancel, this);
                q->setAttribute(Qt::WA_DeleteOnClose);
                connect(q->addButton(tr("Sign Out"), QMessageBox::AcceptRole), &QPushButton::clicked, this, [a] { Engine::self().remove(a.id); });
                q->open();
            });
        }
        menu->addSeparator();
        addProfiles(menu);
    });
    connect(&Engine::self(), &Engine::accountsChanged, this, &MainWindow::accountChanged);
    connect(&Library::self(), &Library::profileChanged, this, [this] {
        for (TabPage *p : std::as_const(m_pages))
            p->forgetSections(); // what was shown was another profile's
    });
    connect(&Thumbnails::self(), &Thumbnails::arrived, this, [this](const QString &u) {
        if (Engine::self().signedIn() && u == Engine::self().current().image)
            accountChanged();
    });
}

/// Local profiles: their own history, playlists and subscriptions on this computer. Not Google accounts.
void MainWindow::addProfiles(QMenu *menu)
{
    QWidget *parent = this;
    const auto &ps = Profiles::self();
    auto *sub = menu->addMenu(Glyphs::theme("user-identity"), tr("Local Profiles"));
    auto *group = new QActionGroup(sub);
    for (const Profile &p : ps.all()) {
        QAction *x = sub->addAction(p.name);
        x->setCheckable(true);
        x->setChecked(p.id == ps.active().id);
        group->addAction(x);
        QObject::connect(x, &QAction::triggered, parent, [id = p.id] { Library::self().useProfile(id); });
    }
    sub->addSeparator();
    QObject::connect(sub->addAction(tr("New Profile…")), &QAction::triggered, parent, [parent] {
        bool ok = false;
        const QString name = QInputDialog::getText(parent, tr("New Profile"), tr("Name of the profile:"), QLineEdit::Normal, QString(), &ok);
        if (ok && !name.trimmed().isEmpty())
            Library::self().useProfile(Profiles::self().create(name));
    });
    QObject::connect(sub->addAction(tr("Rename Profile…")), &QAction::triggered, parent, [parent] {
        const Profile now = Profiles::self().active();
        bool ok = false;
        const QString name = QInputDialog::getText(parent, tr("Rename Profile"), tr("Name of the profile:"), QLineEdit::Normal, now.name, &ok);
        if (ok)
            Profiles::self().rename(now.id, name);
    });
    QAction *del = sub->addAction(tr("Delete Profile…"));
    bool any = false;
    for (const Profile &p : ps.all())
        any = any || ps.canRemove(p.id);
    del->setEnabled(any);
    QObject::connect(del, &QAction::triggered, parent, [parent] {
        QStringList names;
        QList<Profile> removable;
        for (const Profile &p : Profiles::self().all())
            if (Profiles::self().canRemove(p.id)) {
                removable << p;
                names << p.name;
            }
        bool ok = false;
        const QString pick = QInputDialog::getItem(parent, tr("Delete Profile"), tr("Profile to delete:"), names, 0, false, &ok);
        const int at = names.indexOf(pick);
        if (!ok || at < 0)
            return;
        const Profile victim = removable[at];
        if (QMessageBox::question(parent, tr("Delete %1?").arg(victim.name),
                                  tr("Its history, playlists and subscriptions are deleted from this computer. Downloaded videos stay where they are. "
                                     "This cannot be undone."),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            == QMessageBox::Yes)
            Profiles::self().remove(victim.id);
    });
}

void MainWindow::accountChanged()
{
    const Account a = Engine::self().current();
    const bool in = Engine::self().signedIn();
    m_account->setIcon(in ? QIcon(Thumbnails::self().avatar(a.image, a.name, 22, devicePixelRatioF())) : Glyphs::theme("user-identity"));
    m_account->setToolTip(in ? a.name : tr("Sign In"));
    const QString key = in ? QString::number(a.id) : QString();
    const bool first = m_accountKey == u"?"_s;
    if (key == m_accountKey)
        return;
    m_accountKey = key;
    if (!first) // at start the pages are waiting for this anyway
        for (TabPage *p : std::as_const(m_pages))
            p->forgetSections();
    else if (in) // pages that differ by account were created before it was known
        for (TabPage *p : std::as_const(m_pages))
            if (!p->onVideo() && (p->place().section == u"Playlists"_s || p->place().section == u"History"_s))
                p->forgetSections();
}

void MainWindow::buildSuggestions()
{
    if (!Engine::live())
        return;
    auto *model = new QStringListModel(this);
    auto *c = new QCompleter(model, this);
    c->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    c->setMaxVisibleItems(12);
    m_search->setCompleter(c);
    auto *wait = new QTimer(this);
    wait->setSingleShot(true);
    wait->setInterval(180);
    connect(m_search, &QLineEdit::textEdited, wait, qOverload<>(&QTimer::start));
    connect(wait, &QTimer::timeout, this, [this, model, c] {
        const QString q = m_search->text().trimmed();
        if (q.size() < 2 || linkIn(q).kind != Link::None)
            return;
        Engine::self().cancel(m_suggestRequest);
        m_suggestRequest = Engine::self().call(u"searchTags"_s, {{u"query"_s, q}}, this, [this, model, c, q](const QJsonObject &o, const QString &) {
            if (m_search->text().trimmed() != q || !m_search->hasFocus())
                return;
            QStringList l;
            const auto list = o["list"_L1].toArray();
            for (const auto &v : list)
                l << v.toString();
            model->setStringList(l);
            if (!l.isEmpty())
                c->complete();
        });
    });
    connect(c, qOverload<const QString &>(&QCompleter::activated), this, [this](const QString &t) {
        QTimer::singleShot(0, this, [this, t] { // after the field has taken the text
            page()->goSection(u"Search:"_s + t);
            page()->setFocus();
        });
    });
}

/// Shows what fits, in order of importance; the rest is in the menu.
void MainWindow::fitToolBar()
{
    if (!m_burger)
        return;
    const int w = width();
    const bool narrow = w < Metrics::px(560);
    m_searchOpen = m_searchOpen && narrow;
    const bool only = m_searchOpen; // the search field has the bar to itself
    m_back->setVisible(!only);
    m_forward->setVisible(!only && w >= Metrics::px(520));
    m_refresh->setVisible(!only && w >= Metrics::px(720));
    if (m_bell)
        m_bell->setVisible(!only && w >= Metrics::px(600));
    m_searchAction->setVisible(!narrow || only);
    for (QAction *a : m_bar->actions())
        if (m_bar->widgetForAction(a) == m_searchButton)
            a->setVisible(narrow && !only);
    for (QAction *a : std::as_const(m_spacers))
        a->setVisible(!only);
    m_search->setMaximumWidth(only ? QWIDGETSIZE_MAX : Metrics::px(w >= 1800 ? 680 : 520));
    // On low windows tabs and tools share a row.
    const bool one = height() < Metrics::px(520) && w >= Metrics::px(840);
    if (one == toolBarBreak(m_bar))
        one ? removeToolBarBreak(m_bar) : insertToolBarBreak(m_bar);
}

void MainWindow::openSearch(bool on)
{
    m_searchOpen = on;
    fitToolBar();
    if (on) {
        m_search->setFocus(Qt::ShortcutFocusReason);
        m_search->selectAll();
    }
}

void MainWindow::resizeEvent(QResizeEvent *e)
{
    QMainWindow::resizeEvent(e);
    fitToolBar();
    if (m_toast && m_toast->isVisible())
        m_toast->settle();
}

QWidget *MainWindow::buildSidebar()
{
    // Kvantum already paints the window; the sidebar adds nothing, so it is the clearest layer.
    auto *pane = new GlassPane(QPalette::Window, m_glass->stylePaintsWindow() ? 0.0 : 0.10);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(6, 6, 4, 6);
    m_sections = new SideList;
    seeThrough(m_sections);
    m_sections->setIconSize({22, 22});
    m_sections->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    const struct
    {
        const char *ic;
        const char *text;
    } rows[] = {
        {"go-home", "Home"},
        {"rss", "Subscriptions"},
        {"media-playback-start", "Shorts"},
        {"compass", "Explore"},
        {nullptr, "You"},
        {"im-user", "Channels"},
        {"view-media-playlist", "Playlists"},
        {"document-open-recent", "History"}, // Fluent's view-history is a magnifier
        {"media-playlist-append", "Queue"},
        {"folder-download", "Downloads"},
        {"view-list-text", "Transcripts"},
        {"dialog-messages", "Comments"},
        {"document-edit", "Notes"},
    };
    for (const auto &r : rows) {
        auto *it = new QListWidgetItem(tr(r.text), m_sections);
        it->setSizeHint({0, 34});
        if (r.ic)
            it->setData(Qt::UserRole, QString::fromLatin1(r.text));
        it->setData(Qt::UserRole + 1, tr(r.text));
        if (r.ic) {
            it->setIcon(Glyphs::theme(r.ic));
        } else {
            it->setFlags(Qt::NoItemFlags);
            it->setTextAlignment(Qt::AlignLeft | Qt::AlignBottom);
        }
    }
    connect(m_sections, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *it) {
        if (it && page())
            page()->goSection(it->data(Qt::UserRole).toString());
        if (it)
            m_shell->closeDrawer();
    });
    lay->addWidget(m_sections);
    pane->setMinimumWidth(0);
    return pane;
}
