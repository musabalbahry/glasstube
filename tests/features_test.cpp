// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

// Shorts, what follows a video, previews, sessions, notifications, picks, transcripts, downloads, chat, comments.
#include "app/MainWindow.h"
#include "app/TabPage.h"
#include "cards/CardMenu.h"
#include "cards/CardPainting.h"
#include "cards/CardPreview.h"
#include "cards/Shelf.h"
#include "cards/VideoDelegate.h"
#include "cards/VideoModel.h"
#include "cards/VideoView.h"
#include "comments/CommentArchive.h"
#include "comments/CommentItem.h"
#include "comments/CommentsPanel.h"
#include "comments/Composer.h"
#include "comments/ReplyTree.h"
#include "desktop/Desktop.h"
#include "folders/PictureFolder.h"
#include "folders/PlaylistFolder.h"
#include "folders/VideoFolder.h"
#include "library/Library.h"
#include "media/MediaCache.h"
#include "media/VideoSurface.h"
#include "model/Duration.h"
#include "notes/NoteEditor.h"
#include "notes/NoteRow.h"
#include "notes/Notes.h"
#include "notes/NotesPage.h"
#include "notes/NotesPanel.h"
#include "notes/Swatch.h"
#include "notifications/BellMenu.h"
#include "notifications/Notifier.h"
#include "player/EndScreen.h"
#include "player/PlayerOverlay.h"
#include "settings/Settings.h"
#include "settings/SettingsDialog.h"
#include "library/Profiles.h"
#include "shorts/ShortCell.h"
#include "shorts/ShortsPool.h"
#include "shorts/ShortsView.h"
#include "sponsorblock/SegmentPanel.h"
#include "sponsorblock/SponsorBlock.h"
#include "sponsorblock/SponsorContrib.h"
#include "sponsorblock/SponsorSkipper.h"
#include "theme/FrameClock.h"
#include "theme/Metrics.h"
#include "theme/Spring.h"
#include "transcripts/TranscriptPanel.h"
#include "transcripts/Transcripts.h"
#include "watch/ChatPanel.h"
#include "watch/WatchPage.h"
#include "widgets/RichText.h"
#include "widgets/TabBar.h"
#include "widgets/TabStrip.h"
#include "youtube/ChannelIndex.h"
#include "youtube/Engine.h"
#include "youtube/Recommender.h"
#include "youtube/StreamResolver.h"
#include "youtube/Subscribed.h"

#include <thread>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDBusConnection>
#include <QEnterEvent>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QVBoxLayout>
#include <QTreeWidget>
#include <QUrlQuery>
#include <QWheelEvent>

#include <clocale>
#include <memory>
using namespace Qt::StringLiterals;

#include "support/FakeDesktop.h"
#include "support/FakeMediaServer.h"
#include "support/FakeSponsorBlock.h"

class FeaturesTest : public QObject
{
    Q_OBJECT
    MainWindow *w = nullptr;
    QString shots = qEnvironmentVariable("GLASSTUBE_SHOTS");
    void shot(const QString &n)
    {
        if (!shots.isEmpty())
            w->grab().save(shots + u"/f_"_s + n + u".png"_s);
    }
    static Video vid(const QString &id, const QString &channel, const QString &age = {}, bool live = false)
    {
        Video v;
        v.id = id;
        v.title = u"Title "_s + id;
        v.channel = channel;
        v.age = age;
        v.live = live;
        return v;
    }
    ShortsView *shorts() { return w->page()->currentWidget()->findChild<ShortsView *>(); }

private Q_SLOTS:
    void initTestCase()
    {
        std::setlocale(LC_NUMERIC, "C");
        w = new MainWindow(qEnvironmentVariable("GLASSTUBE_CLIP"), true);
        w->resize(1500, 920);
        w->show();
        QVERIFY(QTest::qWaitForWindowActive(w));
    }
    void cleanupTestCase() { delete w; }

    // ------------------------------------------------ logic
    void recommender()
    {
        const qint64 now = 1800000000;
        QList<Library::Seen> seen {{vid(u"a1"_s, u"Liked"_s), 0.95, now - 3600},
                                   {vid(u"a2"_s, u"Liked"_s), 0.9, now - 7200},
                                   {vid(u"b1"_s, u"Left"_s), 0.02, now - 3600},
                                   {vid(u"c1"_s, u"Old"_s), 1, now - 200 * 86400}};
        const auto like = Recommender::affinity(seen, now);
        QVERIFY(like[u"Liked"_s] > 1 && like[u"Left"_s] < 0 && like[u"Old"_s] < 0.01);
        QCOMPARE(Recommender::ageDays(u"3 weeks ago"_s), 21.0);
        QVERIFY(Recommender::ageDays(u"soon"_s) < 0);
        QList<Video> c {vid(u"x1"_s, u"Nobody"_s, u"2 years ago"_s),
                        vid(u"x2"_s, u"Liked"_s, u"1 day ago"_s),
                        vid(u"x3"_s, u"Liked"_s, u"2 days ago"_s),
                        vid(u"x4"_s, u"Nobody"_s, u"1 hour ago"_s),
                        vid(u"a1"_s, u"Liked"_s, u"1 hour ago"_s),
                        vid(u"x5"_s, u"Left"_s, u"1 hour ago"_s),
                        vid(u"x2"_s, u"Liked"_s)};
        const auto r = Recommender::rank(c, seen, now);
        QCOMPARE(r.first().id, u"x2"_s); // liked and new
        QVERIFY(r[1].channel != u"Liked"_s); // not the same channel twice in a row
        QVERIFY(std::none_of(r.begin(), r.end(), [](const Video &v) { return v.id == u"a1"_s; })); // seen already
        QCOMPARE(std::count_if(r.begin(), r.end(), [](const Video &v) { return v.id == u"x2"_s; }), 1);
        const auto d = Recommender::different(c, seen);
        QVERIFY(std::all_of(d.begin(), d.end(), [](const Video &v) { return v.channel == u"Nobody"_s; }));
        QCOMPARE(d.size(), 1);
    }
    void premiumIsLeftOut()
    {
        const auto item = [](const char *title, const char *author, const char *video) {
            return QJsonObject {{u"h"_s, u"h1"_s},
                                {u"title"_s, QString::fromLatin1(title)},
                                {u"author"_s, QString::fromLatin1(author)},
                                {u"videoId"_s, QString::fromLatin1(video)},
                                {u"info"_s, u"0:17"_s}};
        };
        const QJsonArray groups {
            QJsonObject {{u"title"_s, u"Watch Always Lalisa, only with YouTube Premium"_s},
                         {u"items"_s, QJsonArray {item("Watch Always Lalisa with Premium", "YouTube Presents", "aaaaaaaaaaa"), item("Get it now", "", "")}}},
            QJsonObject {{u"title"_s, u"Top news"_s},
                         {u"items"_s,
                          QJsonArray {item("Premium petrol prices", "News", "bbbbbbbbbbb"), item("Get it now", "", ""),
                                      item("Get YouTube Premium", "YouTube", "ccccccccccc")}}}};
        const auto g = Engine::parseGroups(groups);
        QCOMPARE(g.size(), 1);
        QCOMPARE(g[0].items.size(), 1);
        QCOMPARE(g[0].items[0].id, u"bbbbbbbbbbb"_s); // the word alone is not enough
    }
    void mixesAndPlaylists()
    {
        const Video mix = Engine::parseVideo(
            {{u"title"_s, u"Mix"_s}, {u"videoId"_s, u"gYrjTLVfJyM"_s}, {u"playlistId"_s, u"RDgYrjTLVfJyM"_s}, {u"durationMs"_s, -1}, {u"badge"_s, u"Mix"_s}});
        QCOMPARE(mix.kind, Video::List);
        QCOMPARE(mix.listId, u"RDgYrjTLVfJyM"_s);
        const Video one
            = Engine::parseVideo({{u"title"_s, u"Song"_s}, {u"videoId"_s, u"gYrjTLVfJyM"_s}, {u"playlistId"_s, u"RDgYrjTLVfJyM"_s}, {u"durationMs"_s, 240000}});
        QCOMPARE(one.kind, Video::Video_);
        QVERIFY(one.listId.isEmpty());
        const Video list = Engine::parseVideo({{u"title"_s, u"List"_s}, {u"channelId"_s, u"VLPLabc"_s}, {u"badge"_s, u"38 videos"_s}});
        QCOMPARE(list.kind, Video::List);
        QCOMPARE(list.listId, u"PLabc"_s);
        // clicking a mix plays its first video, with the list to follow
        VideoView v(VideoView::Grid);
        auto *m = new VideoModel(&v);
        m->setVideos({mix});
        v.setModel(m);
        v.resize(500, 400);
        v.show();
        QSignalSpy opened(&v, &VideoView::openVideo);
        QTest::mouseClick(v.viewport(), Qt::LeftButton, {}, v.visualRect(m->index(0, 0)).center());
        QTRY_COMPARE(opened.size(), 1);
        const Video o = opened[0][0].value<Video>();
        QCOMPARE(o.kind, Video::Video_);
        QCOMPARE(o.listId, u"RDgYrjTLVfJyM"_s);
        // and the list becomes the queue
        auto &lib = Library::self();
        const auto was = lib.queue();
        const int at = lib.queueAt();
        FeedGroup g;
        for (int i = 0; i < 20; ++i)
            g.items << vid(u"v%1"_s.arg(i), u"c"_s);
        lib.playList(u"My mix"_s, u"RDx"_s, g, u"v3"_s);
        QCOMPARE(lib.queue().size(), 20);
        QCOMPARE(lib.queueAt(), 3);
        lib.playList(u"My mix"_s, u"RDx"_s, g, u"v7"_s); // moving along inside it keeps the queue
        QCOMPARE(lib.queueAt(), 7);
        QCOMPARE(lib.listTitle(), u"My mix"_s);
        lib.playAll(was, false);
        lib.setQueueAt(at);
        QVERIFY(lib.listTitle().isEmpty());
    }
    void notifierNews()
    {
        QSet<QString> seen;
        NotifyOptions o;
        o.muted = {u"Muted"_s};
        const QList<Video> start {vid(u"n1"_s, u"A"_s, u"1 hour ago"_s), vid(u"n2"_s, u"B"_s, u"2 hours ago"_s)};
        QVERIFY(Notifier::news(start, {}, seen, o, true).isEmpty()); // the first look only learns
        QVERIFY(Notifier::news(start, {}, seen, o, false).isEmpty());
        QList<Video> feed = start;
        feed.prepend(vid(u"n3"_s, u"A"_s, u"5 minutes ago"_s));
        feed << vid(u"n4"_s, u"Muted"_s, u"1 minute ago"_s) << vid(u"n5"_s, u"A"_s, u"2 years ago"_s) << vid(u"n6"_s, u"C"_s, {}, true);
        Video soon = vid(u"n7"_s, u"D"_s);
        soon.upcoming = true;
        Video shrt = vid(u"n8"_s, u"D"_s, u"1 hour ago"_s);
        shrt.shorts = true;
        feed << soon << shrt;
        auto n = Notifier::news(feed, {}, seen, o, false);
        QCOMPARE(n.size(), 2); // the new one and the stream
        QCOMPARE(n[0].video.id, u"n3"_s);
        QCOMPARE(n[1].kind, Notifier::News::Live);
        QVERIFY(Notifier::headline(n[1]).contains(u"live"_s));
        // the premiere that was announced is told about when it starts
        soon.upcoming = false;
        soon.live = true;
        n = Notifier::news({soon}, {}, seen, o, false);
        QCOMPARE(n.size(), 1);
        // a stream's recording is not another new video
        n = Notifier::news({vid(u"n6"_s, u"C"_s, u"1 hour ago"_s)}, {}, seen, o, false);
        QVERIFY(n.isEmpty());
        Video reply = vid(u"n9"_s, {});
        reply.title = u"Someone replied to your comment"_s;
        QCOMPARE(Notifier::news({}, {reply}, seen, o, false).size(), 1);
        QVERIFY(Notifier::news({}, {reply}, seen, o, false).isEmpty());
        o.quiet = true;
        QVERIFY(o.quietAt(QTime(23, 30)) && o.quietAt(QTime(3, 0)) && !o.quietAt(QTime(12, 0)));
    }
    void notifierService()
    {
        QTemporaryDir dir;
        const QByteArray cfg = qgetenv("XDG_CONFIG_HOME"), data = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
        qputenv("XDG_DATA_HOME", dir.path().toUtf8());
        QList<QStringList> calls;
        bool works = true;
        const auto real = Notifier::systemctl;
        Notifier::systemctl = [&](const QStringList &a) {
            calls << a;
            return works;
        };
        QVERIFY(Notifier::setEnabled(true).isEmpty());
        QVERIFY(QFile::exists(Notifier::unitPath()));
        QFile f(Notifier::unitPath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(f.readAll());
        QVERIFY(text.contains(u"--background"_s) && text.contains(u"WantedBy=graphical-session.target"_s));
        QVERIFY(calls.contains(QStringList {u"enable"_s, u"--now"_s, u"glasstube-notify.service"_s}));
        QVERIFY(QFile::exists(Desktop::entryPath()));
        QVERIFY(Notifier::setEnabled(false).isEmpty());
        QVERIFY(!QFile::exists(Notifier::unitPath())); // nothing is left behind
        QVERIFY(calls.contains(QStringList {u"disable"_s, u"--now"_s, u"glasstube-notify.service"_s}));
        works = false;
        QVERIFY(!Notifier::setEnabled(true).isEmpty()); // says so when systemd refuses
        QVERIFY(!QFile::exists(Notifier::unitPath()));
        Notifier::systemctl = real;
        cfg.isEmpty() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", cfg);
        data.isEmpty() ? qunsetenv("XDG_DATA_HOME") : qputenv("XDG_DATA_HOME", data);
    }
    void localProfiles()
    {
        auto &ps = Profiles::self();
        QCOMPARE(ps.active().id, u"default"_s);
        QVERIFY(!ps.canRemove(u"default"_s)); // the first one always stays
        QVERIFY(ps.filePath(u"default"_s).endsWith(u"/glasstube/library.json"_s)); // what was collected before profiles existed
        const QString a = ps.create(u"Work"_s), b = ps.create(u"Work"_s);
        QCOMPARE(ps.all().last().name, u"Work 2"_s); // names are told apart
        QVERIFY(ps.rename(a, u"Office"_s));
        QVERIFY(!ps.rename(a, u"  "_s)); // an empty name is refused
        QVERIFY(!ps.rename(u"nope"_s, u"x"_s));
        QVERIFY(ps.filePath(a).endsWith(u"/library-"_s + a + u".json"_s));
        ps.setActive(a);
        QCOMPARE(ps.active().id, a);
        QVERIFY(!ps.canRemove(a)); // the one in use stays until another is chosen
        QVERIFY(!ps.remove(a));
        ps.setActive(u"default"_s);
        QVERIFY(ps.remove(a));
        QVERIFY(!ps.exists(a));
        QVERIFY(ps.remove(b));
        QVERIFY(!ps.remove(b));
        QCOMPARE(ps.all().size(), 1);
    }
    void notificationReachesTheDesktop()
    {
        FakeDesktop d;
        auto bus = QDBusConnection::sessionBus();
        if (!bus.registerService(u"org.freedesktop.Notifications"_s))
            QSKIP("a notification service is running here");
        QVERIFY(bus.registerObject(u"/org/freedesktop/Notifications"_s, &d, QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportScriptableSignals));
        Video v = vid(u"n-news"_s, u"Some Channel"_s);
        v.title = u"A <new> video"_s;
        v.seconds = 75;
        Notifier::self().tell({Notifier::News::NewVideo, v});
        QTRY_COMPARE(d.summary, u"Some Channel"_s);
        QCOMPARE(d.body, u"A &lt;new&gt; video · 1:15"_s); // markup from a title is shown, not obeyed
        QVERIFY(d.actions.contains(u"default"_s));
        QCOMPARE(d.hints[u"desktop-entry"_s].toString(), u"glasstube"_s);
        Video real = v;
        real.id = u"jNQXAC9IVRw"_s;
        real.image = u"http://127.0.0.1:1/none.jpg"_s; // no network here: told without a picture
        const auto later = Library::self().playlists().first().name;
        Notifier::self().tell({Notifier::News::Live, real});
        QTRY_VERIFY_WITH_TIMEOUT(d.summary.contains(u"is live"_s), 12000);
        QVERIFY(d.actions.contains(u"later"_s));
        QTest::qWait(200);
        Q_EMIT d.ActionInvoked(41, u"later"_s);
        QTRY_VERIFY(Library::self().inPlaylist(later, real));
        Library::self().setInPlaylist(later, real, false);
        bus.unregisterObject(u"/org/freedesktop/Notifications"_s);
        bus.unregisterService(u"org.freedesktop.Notifications"_s);
    }
    void transcripts()
    {
        auto &t = Transcripts::self();
        const QList<Cue> cues {{0, 2, u"hello there"_s}, {2, 4, u"general words"_s}, {65, 70, u"a lighthouse at night"_s}};
        t.save(vid(u"tttttttttt1"_s, u"Keeper"_s), u"en"_s, u"English"_s, cues, true);
        QVERIFY(t.has(u"tttttttttt1"_s, u"en"_s));
        auto hits = t.search(u"lighthouse"_s);
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits[0].line, 2);
        QCOMPARE(t.search(u"there general"_s).size(), 1); // runs over two lines
        QVERIFY(t.search(u"nowhere"_s).isEmpty());
        t.setNote(hits[0].key, u"remember this"_s);
        t.setTags(hits[0].key, {u"sea"_s});
        t.save(vid(u"tttttttttt1"_s, u"Keeper"_s), u"en"_s, u"English"_s, cues, true); // again keeps the notes
        QCOMPARE(t.find(hits[0].key)->note, u"remember this"_s);
        const QString md = Transcripts::markdown(*t.find(hits[0].key));
        QVERIFY(md.contains(u"t=65"_s) && md.contains(u"> remember this"_s));
        w->page()->goSection(u"Transcripts"_s);
        QTest::qWait(200);
        shot(u"transcripts"_s);
        t.remove(hits[0].key);
        QVERIFY(!t.has(u"tttttttttt1"_s, u"en"_s));
    }
    void playlistOpensLikeAFolder()
    {
        auto &lib = Library::self();
        const QString name = lib.playlists().first().name;
        const auto videos = lib.playlists().first().videos;
        QVERIFY(videos.size() > 2);
        w->page()->goSection(u"Playlists"_s);
        QTest::qWait(300);
        auto *page = w->page()->currentWidget();
        auto *list = page->findChild<QListWidget *>();
        QVERIFY(list);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(0)).center());
        QTRY_VERIFY(PlaylistFolder::in(w->page()));
        auto *f = PlaylistFolder::in(w->page());
        QCOMPARE(w->page()->currentWidget(), page); // the page stays where it was
        QCOMPARE(w->page()->place().section, u"Playlists"_s);
        QCOMPARE(f->model()->rowCount(), int(videos.size()));
        QTRY_VERIFY(f->view()->isVisible() && !FrameClock::self().running(f));
        shot(u"folder"_s);
        QTest::keyClick(f->view(), Qt::Key_Escape);
        QTRY_VERIFY(!PlaylistFolder::in(w->page()));
        // back closes it too, and stays on the page
        PlaylistFolder::openLocal(page, name);
        QVERIFY(w->page()->canBack());
        w->page()->back();
        QVERIFY(!PlaylistFolder::in(w->page()));
        QCOMPARE(w->page()->currentWidget(), page);
        // a click beside it
        QTest::qWait(500);
        f = PlaylistFolder::openLocal(page, name);
        QTRY_VERIFY(f->view()->isVisible());
        QTest::mouseClick(f, Qt::LeftButton, {}, QPoint(4, 4));
        QVERIFY(!PlaylistFolder::in(w->page()));
        QTest::qWait(500);
        // every size
        for (const QSize &z : {QSize(380, 420), QSize(640, 600), QSize(1580, 960)}) {
            w->resize(z);
            QTest::qWait(300);
            f = PlaylistFolder::openLocal(page, name);
            QTRY_VERIFY(f->view()->isVisible() && !FrameClock::self().running(f));
            QVERIFY(f->rect().contains(QRect(f->view()->mapTo(f, QPoint()), f->view()->size())));
            QVERIFY(f->view()->height() > 80);
            shot(u"folder%1"_s.arg(z.width()));
            f->close(false);
        }
        w->resize(1500, 920);
        QTest::qWait(300);
        // a video: the list becomes the queue, from there
        f = PlaylistFolder::openLocal(page, name);
        Q_EMIT f->view()->openVideo(videos[1], false);
        QTRY_VERIFY(w->watch() && w->watch()->video().id == videos[1].id);
        QCOMPARE(lib.queue().size(), videos.size());
        QCOMPARE(lib.queueAt(), 1);
        w->watch()->playNext();
        QTRY_COMPARE(w->watch()->video().id, videos[2].id);
        lib.clearQueue();
        while (w->page()->onVideo())
            w->page()->back();
        QCOMPARE(w->page()->place().section, u"Playlists"_s);
        // a card of a list, anywhere
        Video card;
        card.kind = Video::List;
        card.listId = u"PLsample"_s;
        card.title = u"Some playlist"_s;
        f = PlaylistFolder::open(page, card);
        QTRY_COMPARE(f->model()->rowCount(), 14);
        f->close(false);
    }
    void tabsClosedUnderTheMouse() // the pressed one, or one before it, goes away while the button is down
    {
        auto *bar = w->findChild<TabBar *>();
        QVERIFY(bar);
        const auto move = [&](const QPoint &p) {
            QMouseEvent e(QEvent::MouseMove, p, bar->mapToGlobal(QPointF(p)), Qt::NoButton, Qt::LeftButton, {});
            QCoreApplication::sendEvent(bar, &e);
        };
        for (int which : {2, 0, 1}) {
            while (bar->count() < 3)
                w->newTab();
            QTest::qWait(400);
            QCOMPARE(bar->count(), 3);
            const QPoint at = bar->tabRect(2).center();
            QTest::mousePress(bar, Qt::LeftButton, {}, at);
            w->closeTab(bar->idAt(which));
            QTest::qWait(500);
            QCOMPARE(bar->count(), 2);
            for (int d = 10; d < 120; d += 10)
                move(at - QPoint(d, 0));
            QTest::mouseRelease(bar, Qt::LeftButton, {}, at - QPoint(120, 0));
            QTest::qWait(300);
        }
        // in the middle of a drag
        while (bar->count() < 4)
            w->newTab();
        QTest::qWait(400);
        const QPoint at = bar->tabRect(3).center();
        QTest::mousePress(bar, Qt::LeftButton, {}, at);
        for (int d = 10; d < 100; d += 10)
            move(at - QPoint(d, 0));
        w->closeTab(bar->idAt(3));
        for (int d = 100; d < 200; d += 10) {
            move(at - QPoint(d, 0));
            QTest::qWait(30);
        }
        w->newTab();
        move(at);
        QTest::mouseRelease(bar, Qt::LeftButton, {}, at);
        QTest::qWait(500);
        // an ordinary drag still reorders
        const int first = bar->idAt(0);
        const QPoint from = bar->tabRect(0).center();
        QTest::mousePress(bar, Qt::LeftButton, {}, from);
        for (int d = 10; d <= bar->tabRect(0).width() + 30; d += 10)
            move(from + QPoint(d, 0));
        QTest::mouseRelease(bar, Qt::LeftButton, {}, from + QPoint(bar->tabRect(0).width() + 30, 0));
        QTest::qWait(500);
        QCOMPARE(bar->idAt(1), first);
        while (bar->count() > 1) {
            w->closeTab(bar->idAt(bar->count() - 1));
            QTest::qWait(300);
        }
    }
    void channelSortsAndFilters()
    {
        using I = ChannelIndex;
        I::Entry e;
        QVERIFY(I::parse(u"aaaaaaaaaa1\tA title\t1681\t327000\t1794441600\tNA"_s, &e));
        QVERIFY(e.video.seconds == 1681 && e.views == 327000 && e.when == 1794441600 && e.video.views.startsWith(u"327K"_s) && !e.video.age.isEmpty());
        QVERIFY(!I::parse(u"bad\tx\t1\t1\t1"_s, &e));
        QVERIFY(!I::parse(u"aaaaaaaaaa1\t[Private video]\tNA\tNA\tNA\tNA"_s, &e));
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const auto make = [&](const char *id, const char *title, int seconds, qint64 views, int days) {
            I::Entry x;
            x.video = vid(QString::fromLatin1(id), u"C"_s);
            x.video.title = QString::fromLatin1(title);
            x.video.seconds = seconds;
            x.views = views;
            x.when = days < 0 ? 0 : now - days * 86400ll;
            return x;
        };
        const QList<I::Entry> all {make("cccccccccc1", "Beta", 100, 5000, 1), make("cccccccccc2", "alpha", 4000, 2000000, 40),
                                   make("cccccccccc3", "Gamma one", 700, -1, 400), make("cccccccccc4", "Delta", 0, 90000, -1),
                                   make("cccccccccc5", "Gamma two", 1500, 300, 3000)};
        const auto order = [&](I::Sort s, I::Filter f = {}) {
            QString o;
            for (const Video &v : I::arrange(all, s, f))
                o += v.id.right(1);
            return o;
        };
        QCOMPARE(order(I::Latest), u"12345"_s);
        QCOMPARE(order(I::Popular), u"24153"_s); // unknown last
        QCOMPARE(order(I::Oldest), u"53214"_s);
        QCOMPARE(order(I::Longest), u"25314"_s);
        QCOMPARE(order(I::Shortest), u"13524"_s);
        QCOMPARE(order(I::Title), u"21435"_s);
        I::Filter f;
        f.shortest = 240;
        f.longest = 1600;
        QCOMPARE(order(I::Latest, f), u"35"_s);
        f = {};
        f.oldest = 50;
        QCOMPARE(order(I::Latest, f), u"12"_s);
        f = {};
        f.youngest = 365;
        QCOMPARE(order(I::Latest, f), u"35"_s);
        f = {};
        f.views = 10000;
        QCOMPARE(order(I::Popular, f), u"24"_s);
        f = {};
        f.words = u"gamma two"_s;
        QCOMPARE(order(I::Latest, f), u"5"_s);
        auto &lib = Library::self();
        lib.setProgress(all[0].video, 50, 100);
        f = {};
        f.watched = I::Filter::Started;
        QCOMPARE(order(I::Latest, f), u"1"_s);
        f.watched = I::Filter::Not;
        QCOMPARE(order(I::Latest, f), u"2345"_s);
        lib.forgetProgress(all[0].video.id);
        const Video found = Engine::parseVideo({{u"title"_s, u"T"_s},
                                                {u"videoId"_s, u"aaaaaaaaaa1"_s},
                                                {u"info"_s, u"3Blue1Brown • 12m views • 9 years ago"_s},
                                                {u"author"_s, u"Subtitles"_s},
                                                {u"durationMs"_s, 1000}});
        QCOMPARE(found.channel, u"3Blue1Brown"_s);
        QCOMPARE(I::from(found).views, 12000000);
        QVERIFY(now - I::from(found).when > 8 * 365 * 86400ll);
    }
    void cardDropsDown()
    {
        w->resize(1500, 920);
        w->page()->goSection(u"Home"_s);
        QTest::qWait(500);
        auto *page = w->page()->currentWidget();
        VideoView *view = nullptr;
        for (auto *x : page->findChildren<VideoView *>())
            if (x->isVisible() && x->layout() == VideoView::Grid && x->model() && x->model()->rowCount() > 4)
                view = x;
        QVERIFY(view);
        int row = 0; // not a stream, not waiting to start
        Video v;
        for (; row < view->model()->rowCount(); ++row) {
            v = view->model()->index(row, 0).data(VideoModel::VideoRole).value<Video>();
            if (!v.live && !v.upcoming)
                break;
        }
        const QRect card = view->visualRect(view->model()->index(row, 0));
        const auto over = [&](const QPoint &at) {
            QMouseEvent e(QEvent::MouseMove, at, view->viewport()->mapToGlobal(QPointF(at)), Qt::NoButton, Qt::NoButton, {});
            QCoreApplication::sendEvent(view->viewport(), &e);
        };
        over(card.center());
        auto *arrow = view->cardMenu();
        QVERIFY(arrow && arrow->isVisible() && card.contains(arrow->geometry()));
        QVERIFY(!arrow->dropped());
        shot(u"card-arrow"_s);
        // resting on it drops the menu down; going away closes it
        QEnterEvent in(QPointF(15, 15), QPointF(15, 15), arrow->mapToGlobal(QPointF(15, 15)));
        QCoreApplication::sendEvent(arrow, &in);
        QTRY_VERIFY(arrow->dropped());
        QStringList names;
        for (auto *b : arrow->panel()->entries())
            names << b->text();
        QCOMPARE(names, (QStringList {u"Check transcript"_s, u"View comments"_s, u"Download video…"_s}));
        QTest::qWait(300);
        shot(u"card-menu"_s);
        QVERIFY(w->rect().contains(arrow->panel()->geometry()));
        QEvent out(QEvent::Leave);
        QCoreApplication::sendEvent(arrow, &out); // from the arrow onto the panel: it stays
        QEnterEvent onto(QPointF(9, 9), QPointF(9, 9), arrow->panel()->mapToGlobal(QPointF(9, 9)));
        QCoreApplication::sendEvent(arrow->panel(), &onto);
        QTest::qWait(600);
        QVERIFY(arrow->dropped());
        QCoreApplication::sendEvent(arrow->panel(), &out);
        QTRY_VERIFY(!arrow->dropped() && !arrow->isVisible());
        QCOMPARE(w->page()->currentWidget(), page); // nothing was opened
        // only passing over it does nothing
        over(QPoint(card.right() + 400, card.center().y()));
        over(card.center());
        QVERIFY(arrow->isVisible());
        QCoreApplication::sendEvent(arrow, &in);
        QEvent off(QEvent::Leave);
        QCoreApplication::sendEvent(arrow, &off);
        QTest::qWait(300);
        QVERIFY(!arrow->dropped());
        // a click elsewhere closes it, and so does Escape
        QTest::mouseClick(arrow, Qt::LeftButton);
        QTRY_VERIFY(arrow->dropped());
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(!arrow->dropped());
        over(QPoint(2, 2));
        over(card.center());
        QTest::mouseClick(arrow, Qt::LeftButton);
        QTRY_VERIFY(arrow->dropped());
        QTest::mousePress(page, Qt::LeftButton, {}, QPoint(3, 3));
        QTest::mouseRelease(page, Qt::LeftButton, {}, QPoint(3, 3));
        QTRY_VERIFY(!arrow->dropped());
        over(QPoint(2, 2));
        over(card.center());
        // the transcript, over the page
        QTest::mouseClick(arrow, Qt::LeftButton);
        QTRY_VERIFY(arrow->dropped());
        QTest::mouseClick(arrow->panel()->entries().first(), Qt::LeftButton);
        auto *f = VideoFolder::in(w->page());
        QVERIFY(f && f->part() == VideoFolder::Transcript);
        QCOMPARE(w->page()->currentWidget(), page);
        QTRY_COMPARE(f->transcript()->list()->count(), 24);
        QTRY_VERIFY(!FrameClock::self().running(f) && f->transcript()->isVisible());
        QVERIFY(!CardPreview::self().showing()); // nothing plays behind it
        QTest::qWait(700);
        QVERIFY(!CardPreview::self().showing());
        shot(u"video-transcript"_s);
        QToolButton *copy = nullptr;
        for (auto *b : f->transcript()->findChildren<QToolButton *>())
            if (b->text() == u"Copy"_s)
                copy = b;
        QVERIFY(copy && copy->isEnabled());
        copy->click();
        QCOMPARE(QGuiApplication::clipboard()->text().count('\n'_L1) >= 23, true);
        f->transcript()->list()->item(1)->setSelected(true);
        f->transcript()->list()->item(2)->setSelected(true);
        copy->click();
        const QString some = QGuiApplication::clipboard()->text().trimmed();
        QCOMPARE(some.split('\n'_L1).size(), 2);
        QTest::mouseClick(f->transcript()->list()->viewport(), Qt::LeftButton, {},
                          f->transcript()->list()->visualItemRect(f->transcript()->list()->item(3)).center());
        QVERIFY(!w->page()->onVideo()); // a click only marks
        // and the comments, in the same window
        f->show(VideoFolder::Comments);
        QTRY_VERIFY(f->comments()->isVisible() && !f->comments()->items().isEmpty());
        QCOMPARE(f->comments()->video().id, v.id);
        shot(u"video-comments"_s);
        w->page()->back(); // out of the window, not of the page
        QTRY_VERIFY(!Folder::in(w->page()));
        QCOMPARE(w->page()->currentWidget(), page);
        // a double-click plays from there
        f = VideoFolder::open(view, v, VideoFolder::Transcript);
        QTRY_COMPARE(f->transcript()->list()->count(), 24);
        Q_EMIT f->transcript()->list()->itemActivated(f->transcript()->list()->item(4));
        QTRY_VERIFY(w->watch() && w->watch()->video().id == v.id);
        QTRY_VERIFY_WITH_TIMEOUT(w->watch()->surface()->position() >= 19.5, 6000);
        w->page()->back();
        // one that has none says so
        Video live = v;
        live.id = u"no-words"_s;
        live.live = true;
        f = VideoFolder::open(view, live, VideoFolder::Transcript);
        bool said = false;
        for (auto *l : f->transcript()->findChildren<QLabel *>())
            said |= l->text().contains(u"no transcript"_s);
        QVERIFY(said);
        // on top of a playlist: closing it goes back to the list
        f->close(false);
        auto *list = PlaylistFolder::openLocal(page, Library::self().playlists().first().name);
        QVERIFY(list);
        auto *top = VideoFolder::open(list->view(), v, VideoFolder::Comments);
        QCOMPARE(Folder::in(w->page()), static_cast<Folder *>(top));
        QTest::qWait(600);
        QCOMPARE(Folder::in(w->page()), static_cast<Folder *>(top));
        QTest::keyClick(top, Qt::Key_Escape);
        QTRY_COMPARE(Folder::in(w->page()), static_cast<Folder *>(list));
        // every size
        list->close(false);
        for (const QSize &z : {QSize(380, 420), QSize(640, 600), QSize(1580, 960)}) {
            w->resize(z);
            QTest::qWait(300);
            for (auto part : {VideoFolder::Transcript, VideoFolder::Comments}) {
                f = VideoFolder::open(page, v, part);
                QTRY_VERIFY(!FrameClock::self().running(f));
                QTest::qWait(60);
                QWidget *body = part == VideoFolder::Comments ? static_cast<QWidget *>(f->comments()) : f->transcript();
                QVERIFY(f->rect().contains(QRect(body->mapTo(f, QPoint()), body->size())));
                QVERIFY2(body->height() > 120, qPrintable(QString::number(body->height())));
                shot(u"video-folder%1-%2"_s.arg(z.width()).arg(int(part)));
                f->close(false);
            }
        }
        w->resize(1500, 920);
        // the right-click menu has them too, and the arrow can be turned off
        CardMenu::setWanted(false);
        over(QPoint(2, 2));
        over(card.center());
        QVERIFY(!arrow->isVisible());
        CardMenu::setWanted(true);
    }
    void subscribedChannelsFromEverySource()
    {
        const auto ch = [](const char *name, const char *id) {
            Video v;
            v.title = QString::fromLatin1(name);
            v.channelId = QString::fromLatin1(id);
            return v;
        };
        const auto up = [](const char *name, const char *id) {
            Video v;
            v.id = u"aaaaaaaaaaa"_s;
            v.channel = QString::fromLatin1(name);
            v.channelId = QString::fromLatin1(id);
            return v;
        };
        // as it came: names, but no ids at all
        auto l = Subscribed::merge({ch("One", ""), ch("Two", "")}, {up("one", "UC1")}, {{u"two"_s, u"UC2"_s}});
        QCOMPARE(l.size(), 2);
        QVERIFY(l[0].channelId == "UC1"_L1 && l[1].channelId == "UC2"_L1 && l[0].kind == Video::Channel);
        // nothing listed: those in the feed
        l = Subscribed::merge({}, {up("A", "UCa"), up("B", "UCb"), up("A", "UCa"), up("C", "")}, {{u"c"_s, u"UCc"_s}});
        QCOMPARE(l.size(), 3);
        QCOMPARE(l[2].channelId, u"UCc"_s);
        // one whose id nobody knows stays, to be opened by its handle
        l = Subscribed::merge({ch("Odd", "")}, {}, {});
        QCOMPARE(l.size(), 1);
        QCOMPARE(l[0].kind, Video::List);
        QVERIFY(Subscribed::merge({}, {}, {}).isEmpty());
    }
    void replyThreads()
    {
        const auto say = [](const char *who, const char *text) {
            Comment c;
            c.author = QString::fromLatin1(who);
            c.text = QString::fromUtf8(text);
            c.id = c.author + c.text;
            return c;
        };
        QCOMPARE(ReplyTree::named(u"\u200b@Ann-x.1 hello"_s), u"ann-x.1"_s);
        QCOMPARE(ReplyTree::named(u"mail me@ann"_s), QString());
        // 0 ann answers the comment; 1 the author answers ann; 2 ann goes on: two people, one level
        QList<Comment> l {say("@ann", "first"), say("@top", "@ann thanks"), say("@ann", "@top welcome")};
        ReplyTree t = ReplyTree::build(u"@top"_s, l);
        QCOMPARE(t.root, (QList<int> {0, 1, 2}));
        QVERIFY(t.under.isEmpty());
        // 3 bob joins in by answering ann: a thread under what he answers; 4 ann answers bob: still theirs; 5 bob again
        l << say("@bob", "@ann really?") << say("@ann", "@bob yes") << say("@bob", "@ann ok");
        t = ReplyTree::build(u"@top"_s, l);
        QCOMPARE(t.root, (QList<int> {0, 1, 2}));
        QCOMPARE(t.under.value(2), (QList<int> {3, 4, 5}));
        QCOMPARE(t.inside(2), 3);
        QCOMPARE(t.people(2, l), QStringList {u"@bob"_s});
        // 6 cat answers bob, inside that thread: one more level; 7 dan to the comment: the first level
        l << say("@cat", "@bob me too") << say("@dan", "nice video");
        t = ReplyTree::build(u"@top"_s, l);
        QCOMPARE(t.root, (QList<int> {0, 1, 2, 7}));
        QCOMPARE(t.under.value(5), QList<int> {6});
        QCOMPARE(t.inside(2), 4);
        QCOMPARE(t.people(2, l), (QStringList {u"@bob"_s, u"@cat"_s}));
        // everyone is shown exactly once, whatever they say
        QRandomGenerator r(7);
        QList<Comment> many;
        for (int i = 0; i < 300; ++i)
            many << say(qPrintable(u"@p%1"_s.arg(r.bounded(12))), r.bounded(4) ? qPrintable(u"@p%1 hm"_s.arg(r.bounded(14))) : "plain");
        t = ReplyTree::build(u"@p0"_s, many);
        QList<int> seen;
        const std::function<void(const QList<int> &)> walk = [&](const QList<int> &at) {
            for (int i : at) {
                seen << i;
                walk(t.under.value(i));
            }
        };
        walk(t.root);
        std::sort(seen.begin(), seen.end());
        QCOMPARE(seen.size(), 300);
        for (int i = 0; i < 300; ++i)
            QCOMPARE(seen[i], i);
    }
    void notesAndLengths()
    {
        for (const Note &x : QList<Note>(Notes::self().all())) // a clean start
            Notes::self().remove(x.id);
        QCOMPARE(Duration::words(45 * 60), u"45 min"_s);
        QCOMPARE(Duration::words(8 * 3600 + 12 * 60 + 10), u"8 h 12 min"_s);
        QCOMPARE(Duration::words(3600), u"1 h"_s);
        // the thumbnail as its own picture
        DownloadOptions o;
        QVERIFY(!o.arguments(u"dQw4w9WgXcQ"_s).contains(u"--write-thumbnail"_s));
        o.thumbnailFile = true;
        QVERIFY(o.arguments(u"dQw4w9WgXcQ"_s).contains(u"--write-thumbnail"_s));
        QVERIFY(o.arguments(u"dQw4w9WgXcQ"_s).contains(u"--embed-thumbnail"_s)); // and still inside
        QVERIFY(DownloadOptions::fromJson(o.toJson()).thumbnailFile);
        QVERIFY(!DownloadOptions::fromJson({}).thumbnailFile);
        // a playlist's length, and what is left of it
        auto &lib = Library::self();
        const Playlist pl = lib.playlists().first();
        qint64 total = 0;
        for (const Video &v : pl.videos)
            total += v.seconds;
        w->resize(1500, 920);
        w->page()->goSection(u"Playlists"_s);
        QTest::qWait(300);
        auto *f = PlaylistFolder::openLocal(w->page()->currentWidget(), pl.name);
        QTRY_VERIFY(f->view()->isVisible());
        QVERIFY2(f->lengthText().startsWith(tr("%1 in all").arg(Duration::words(double(total)))), qPrintable(f->lengthText()));
        lib.setProgress(pl.videos[0], pl.videos[0].seconds * 0.5, pl.videos[0].seconds);
        f->close(false);
        QTest::qWait(400);
        f = PlaylistFolder::openLocal(w->page()->currentWidget(), pl.name);
        QVERIFY2(f->lengthText().contains(u"left to watch"_s), qPrintable(f->lengthText()));
        QTRY_VERIFY(f->view()->isVisible() && !FrameClock::self().running(f));
        shot(u"length"_s);
        lib.forgetProgress(pl.videos[0].id);
        f->close(false);
        QTest::qWait(400);

        // notes: N writes one at this moment, and the video waits
        const Video v = Sample::section(u"Home"_s)[5];
        w->openVideo(v, false);
        QTRY_VERIFY(w->watch() && w->watch()->video().id == v.id);
        auto *s = w->watch()->surface();
        s->setPaused(false);
        QTRY_VERIFY(s->position() > 1.0);
        auto *notes = w->watch()->notes();
        QVERIFY(!notes->isVisibleTo(w->watch())); // no tab while there are none
        w->activateWindow();
        w->watch()->setFocus();
        QTest::keyClick(w->watch(), Qt::Key_N);
        QTRY_VERIFY(notes->isVisible() && notes->writing());
        QVERIFY(s->paused());
        const double at = notes->editor()->note().time;
        QVERIFY(at > 0.9);
        QVERIFY(notes->editor()->edit()->hasFocus());
        QTest::keyClicks(notes->editor()->edit(), u"the trick starts here #idea"_s);
        notes->editor()->findChildren<Swatch *>()[5]->click();
        notes->editor()->tagsEdit()->setText(u"keyboards, #Repair"_s);
        QTest::qWait(100);
        shot(u"notes_writing"_s);
        QTest::keyClick(notes->editor()->edit(), Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE(Notes::self().of(v.id).size(), 1);
        const Note n = Notes::self().of(v.id).first();
        QCOMPARE(n.color, 5);
        QCOMPARE(n.tags, QStringList({u"keyboards"_s, u"Repair"_s, u"idea"_s}));
        QCOMPARE(n.time, at);
        QVERIFY(!notes->writing());
        QVERIFY(!s->paused()); // goes on
        QTRY_COMPARE(w->watch()->overlay()->marks().size(), 1);
        QCOMPARE(w->watch()->overlay()->marks().first().color, Notes::color(5));
        QTRY_COMPARE(notes->rows().size(), 1);
        shot(u"notes_panel"_s);
        // a second, earlier one comes first
        s->seek(0.2);
        notes->write(0.2);
        QCOMPARE(notes->editor()->note().color, 5); // as the last one
        notes->editor()->findChildren<Swatch *>()[0]->click();
        QTest::keyClicks(notes->editor()->edit(), u"opening"_s);
        notes->editor()->save();
        QTRY_COMPARE(notes->rows().size(), 2);
        QCOMPARE(notes->rows().first()->note().text, u"opening"_s);
        QTest::qWait(200);
        for (auto *r : notes->rows()) // nothing pushed out of sight
            QVERIFY(r->mapTo(notes, QPoint()).x() >= 0 && r->mapTo(notes, QPoint(r->width(), 0)).x() <= notes->width());
        shot(u"notes_two"_s);
        for (auto *r : notes->rows()) // no gaps in it
            QVERIFY2(r->height() <= r->sizeHint().height() + 2 && r->height() < 100, qPrintable(QString::number(r->height())));
        // playing from one
        Q_EMIT notes->rows().last()->seek(n.time);
        QTRY_VERIFY(qAbs(s->position() - n.time) < 1.5);
        // found by its tag
        notes->filter()->setText(u"#repair"_s);
        QVERIFY(!notes->rows().first()->isVisibleTo(notes) && notes->rows().last()->isVisibleTo(notes));
        notes->filter()->clear();
        // changed in place
        notes->rows().last()->startEditing();
        auto *ed = notes->rows().last()->findChild<NoteEditor *>();
        ed->edit()->setPlainText(u"the trick really starts here #idea"_s);
        ed->save();
        QTRY_COMPARE(Notes::self().find(n.id)->text, u"the trick really starts here #idea"_s);
        QCOMPARE(Notes::self().find(n.id)->made, n.made);
        // all of them, in one place
        w->page()->goSection(u"Notes"_s);
        QTest::qWait(300);
        auto *page = w->page()->currentWidget()->findChild<QLineEdit *>(u"search"_s);
        QVERIFY(page);
        auto *np = static_cast<NotesPage *>(w->page()->currentWidget());
        QCOMPARE(np->shown().size(), 2);
        np->findChildren<Swatch *>()[5]->click(); // only that color
        QCOMPARE(np->shown().size(), 1);
        shot(u"notes_page"_s);
        np->findChildren<Swatch *>()[5]->click();
        page->setText(u"opening"_s);
        QCOMPARE(np->shown().size(), 1);
        page->clear();
        QVERIFY(Notes::markdown(np->shown()).contains(u"#keyboards"_s));
        QVERIFY(Notes::plain(np->shown()).contains(v.title));
        // a moment of a note opens the video there
        auto *row = np->findChildren<NoteRow *>().value(1);
        QVERIFY(row);
        Q_EMIT row->seek(row->note().time);
        QTRY_VERIFY(w->watch() && w->watch()->video().id == v.id);
        QTRY_VERIFY(qAbs(w->watch()->surface()->position() - row->note().time) < 1.5);
        // kept
        QTRY_VERIFY(QFile(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/glasstube/notes.json"_s).size() > 50);
        // deleted, and back with Undo
        const Note gone = *Notes::self().find(n.id);
        removeNote(gone);
        QCOMPARE(Notes::self().of(v.id).size(), 1);
        Notes::self().restore(gone);
        QCOMPARE(Notes::self().of(v.id).size(), 2);
        QCOMPARE(Notes::tagsIn(u"#a b #c-d e#f #1x"_s), QStringList({u"a"_s, u"c-d"_s}));
        for (const Note &x : Notes::self().of(v.id))
            Notes::self().remove(x.id);
        QTRY_VERIFY(!w->watch()->notes()->isVisibleTo(w->watch()));
    }
    /// YouTube sometimes refuses a fresh stream address with 403 and serves it a second later: that must not
    /// end playback ("unrecognized file format").
    void mediaCacheWaitsOutRefusals()
    {
        QByteArray data(int(MediaCache::chunk * 2 + 1234), Qt::Uninitialized);
        for (qsizetype i = 0; i < data.size(); ++i)
            data[i] = char(i * 7 + i / 251);
        FakeMediaServer fake(data, 2);
        const QString address = MediaCache::self().add(u"refusedtest/251"_s, fake.url(), {}, data.size());
        QVERIFY(address.startsWith("gt://"_L1));
        auto reader = std::make_shared<MediaCache::Reader>();
        reader->key = u"refusedtest/251"_s;
        auto got = std::make_shared<QByteArray>();
        auto done = std::make_shared<std::atomic<int>>(0); // 1 all read, -1 failed
        std::thread t([reader, got, done, size = data.size()] {
            char buf[65536];
            while (got->size() < size) {
                const qint64 n = MediaCache::self().read(reader.get(), buf, sizeof buf);
                if (n <= 0) {
                    *done = -1;
                    return;
                }
                got->append(buf, n);
            }
            *done = 1;
        });
        QTRY_VERIFY_WITH_TIMEOUT(*done != 0, 20000);
        t.join();
        QCOMPARE(int(*done), 1);
        QVERIFY(*got == data);
        QVERIFY(fake.requests > 2);
        MediaCache::self().forget(u"refusedtest"_s);
    }

    /// Too many requests a second and YouTube answers 401 for a while, longer if it is asked again meanwhile
    /// (issue #3). The cache must slow down and wait it out, not mark the stream dead (picture froze, sound went on).
    void mediaCacheWaitsOutRateLimit()
    {
        QByteArray data(int(MediaCache::chunk * 160), Qt::Uninitialized);
        for (qsizetype i = 0; i < data.size(); ++i)
            data[i] = char(i * 13 + i / 509);
        FakeMediaServer fake(data, 0);
        fake.perSecond = 50;
        fake.rest = 1000;
        MediaCache::self().add(u"ratetest/401"_s, fake.url(), {}, data.size());
        auto reader = std::make_shared<MediaCache::Reader>();
        reader->key = u"ratetest/401"_s;
        auto got = std::make_shared<QByteArray>();
        auto done = std::make_shared<std::atomic<int>>(0);
        std::thread t([reader, got, done, size = data.size()] {
            char buf[1 << 18];
            while (got->size() < size) {
                const qint64 n = MediaCache::self().read(reader.get(), buf, sizeof buf);
                if (n <= 0) {
                    *done = -1;
                    return;
                }
                got->append(buf, n);
            }
            *done = 1;
        });
        QTRY_VERIFY_WITH_TIMEOUT(*done != 0, 60000);
        t.join();
        QCOMPARE(int(*done), 1);
        QVERIFY(*got == data);
        MediaCache::self().forget(u"ratetest"_s);
    }

    /// With the cache full, the stream being watched must keep the piece it is reading. It once gave up its
    /// highest piece, which after a seek forward is the one just fetched: asked for again without end (issue #4).
    void fullCacheKeepsWhatIsBeingRead()
    {
        QByteArray video(int(MediaCache::chunk * 60), Qt::Uninitialized), audio(int(MediaCache::chunk * 2), 'a');
        for (qsizetype i = 0; i < video.size(); ++i)
            video[i] = char(i * 3 + i / 1021);
        FakeMediaServer v(video, 0), a(audio, 0);
        MediaCache &cache = MediaCache::self();
        cache.setHeldLimit(MediaCache::chunk * 8);
        cache.add(u"trimtest/399"_s, v.url(), {}, video.size());
        cache.add(u"trimtest/251"_s, a.url(), {}, audio.size());
        std::atomic<bool> stop {false};
        std::thread sound([&] { // the audio stream is always the one read last, as when mpv reads both
            MediaCache::Reader r;
            r.key = u"trimtest/251"_s;
            char b[16];
            while (!stop) {
                cache.seekTo(&r, 0);
                cache.read(&r, b, sizeof b);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        auto reader = std::make_shared<MediaCache::Reader>();
        reader->key = u"trimtest/399"_s;
        auto ok = std::make_shared<std::atomic<int>>(0);
        std::thread picture([reader, ok, &cache, &video] {
            char buf[1 << 16];
            for (const qint64 from : {qint64(0), qint64(40), qint64(20), qint64(50)}) { // seeks back and forth
                cache.seekTo(reader.get(), from * MediaCache::chunk);
                for (qint64 left = 4 * MediaCache::chunk; left > 0;) {
                    const qint64 pos = reader->pos, n = cache.read(reader.get(), buf, qMin<qint64>(sizeof buf, left));
                    if (n <= 0 || memcmp(buf, video.constData() + pos, size_t(n)) != 0) {
                        *ok = -1;
                        return;
                    }
                    left -= n;
                }
            }
            *ok = 1;
        });
        QTRY_VERIFY_WITH_TIMEOUT(*ok != 0, 30000);
        picture.join();
        stop = true;
        sound.join();
        cache.setHeldLimit(512LL * 1024 * 1024);
        QCOMPARE(int(*ok), 1);
        int most = 0;
        for (int n : std::as_const(v.asked))
            most = qMax(most, n);
        QVERIFY2(most <= 3, qPrintable(u"a piece was fetched %1 times"_s.arg(most)));
        cache.forget(u"trimtest"_s);
    }

    /// A format YouTube keeps refusing is given up on, remembered, and the next choice takes another one.
    void refusedFormatIsSkipped()
    {
        QByteArray data(int(MediaCache::chunk + 99), 'x');
        FakeMediaServer never(data, 1000), fine(data, 0);
        MediaCache::self().add(u"skiptest/251"_s, never.url(), {}, data.size());
        MediaCache::Reader reader;
        reader.key = u"skiptest/251"_s;
        std::atomic<qint64> result {1};
        std::thread t([&] {
            char buf[4096];
            result = MediaCache::self().read(&reader, buf, sizeof buf);
        });
        QTRY_VERIFY_WITH_TIMEOUT(result <= 0, 15000);
        t.join();
        QVERIFY(MediaCache::self().refused(u"skiptest/251"_s));
        QVERIFY(never.requests > 1); // asked again before giving up
        const auto format = [](const char *id, const QString &url, bool video, double score) {
            QJsonObject f {{u"format_id"_s, QString::fromLatin1(id)}, {u"url"_s, url}, {u"protocol"_s, u"https"_s}};
            f[u"vcodec"_s] = video ? u"avc1"_s : u"none"_s;
            f[u"acodec"_s] = video ? u"none"_s : u"opus"_s;
            f[video ? u"height"_s : u"abr"_s] = score;
            return f;
        };
        const QString https = u"https://example.invalid/videoplayback?"_s;
        const QJsonObject info {{u"id"_s, u"skiptest"_s},
                                {u"formats"_s,
                                 QJsonArray {format("137", https + u"v"_s, true, 1080), format("251", https + u"a"_s, false, 160),
                                             format("140", https + u"b"_s, false, 128)}}};
        const auto s = StreamResolver::streams(info, 0);
        QCOMPARE(s.audio, u"skiptest/140"_s);
        QCOMPARE(s.video, u"skiptest/137"_s);
    }

    /// mpv's own yt-dlp (the last resort when a stream fails) gets the same cookies; libmpv once refused the option.
    void mpvGetsYouTubeCookies()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath(u"my, cookies.txt"_s); // a comma must survive mpv's option list
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("# Netscape HTTP Cookie File\n");
        f.close();
        Settings::Access::cookies.set(u"file:"_s + file);
        auto surface = std::make_unique<VideoSurface>();
        surface->resize(320, 180);
        surface->show();
        QTRY_VERIFY(!surface->property("ytdl-raw-options").isEmpty());
        const QString raw = surface->property("ytdl-raw-options");
        QVERIFY2(raw.contains(u"cookies="_s + file), qPrintable(raw));
        QVERIFY2(raw.contains(u"player_js_variant=tv"_s), qPrintable(raw));
        Settings::Access::cookies.set(QString());
    }

    void sponsorBlockContributing()
    {
        // pure parts
        QCOMPARE(SegmentPanel::timeText(83.44), u"1:23.4"_s);
        QCOMPARE(SegmentPanel::parseTime(u"1:23.4"_s), 83.4);
        QCOMPARE(SegmentPanel::parseTime(u"1:02:03"_s), 3723.0);
        QCOMPARE(SegmentPanel::parseTime(u"45,5"_s), 45.5);
        QVERIFY(SegmentPanel::parseTime(u"soon"_s) < 0);
        QCOMPARE(SponsorContrib::publicId(u"abcdefghijklmnopqrstuvwxyz0123456789ABCD"_s),
                 u"80facfb4ea919f4f035f5297d15524b2611a7b8c88568ead148733b796b56570"_s);
        QVERIFY(SponsorContrib::privateId().size() >= 32);
        QCOMPARE(SponsorContrib::privateId(), SponsorContrib::privateId()); // made once
        QVERIFY(!SponsorContrib::setPrivateId(u"short"_s));
        SponsorContrib::Draft d;
        d.start = 10;
        QVERIFY(!SponsorContrib::problem(d, 100).isEmpty()); // no end yet
        d.end = 9;
        QVERIFY(!SponsorContrib::problem(d, 100).isEmpty());
        d.end = 20;
        QVERIFY(SponsorContrib::problem(d, 100).isEmpty());
        d.category = u"poi_highlight"_s;
        QVERIFY(!SponsorContrib::problem(d, 100).isEmpty()); // a highlight is a point
        d.action = u"poi"_s;
        QVERIFY(SponsorContrib::problem(d, 100).isEmpty());
        QCOMPARE(SponsorContrib::body(u"v"_s, 100, {d})["segments"_L1].toArray().first().toObject()["segment"_L1].toArray().at(1).toDouble(), 10.0);
        QVERIFY(SponsorContrib::explain(409, {}).contains(u"already"_s));
        QVERIFY(SponsorContrib::explain(403, "locked").contains(u"locked"_s));

        FakeSponsorBlock fake;
        qputenv("GLASSTUBE_SPONSORBLOCK", fake.address().toUtf8());
        Settings::SponsorBlock::understood.set(true);
        Settings::SponsorBlock::lastCategory.reset();
        w->resize(1500, 920);
        const Video v = Sample::section(u"Home"_s)[7];
        w->openVideo(v, false);
        QTRY_VERIFY(w->watch() && w->watch()->video().id == v.id);
        auto *s = w->watch()->surface();
        s->setPaused(false);
        QTRY_VERIFY(s->position() > 2.0);
        auto *p = w->watch()->segmentPanel();
        // ; where it starts, ; where it ends
        w->watch()->setFocus();
        QTest::keyClick(w->watch(), Qt::Key_Semicolon);
        QTRY_COMPARE(p->drafts().size(), 1);
        const double from = p->drafts().first().start;
        QVERIFY(!p->isVisible());
        QVERIFY(w->watch()->overlay()->offerText().contains(u";"_s));
        QTRY_VERIFY(s->position() > from + 1.5);
        QTest::keyClick(w->watch(), Qt::Key_Semicolon);
        QTRY_VERIFY(p->isVisible());
        const double to = p->drafts().first().end;
        QVERIFY(to > from + 1.4);
        QVERIFY(QRect(QPoint(), w->watch()->overlay()->size()).contains(p->geometry()));
        QVERIFY(p->submitButton()->isEnabled());
        QTest::qWait(200);
        QVERIFY(p->findChild<QComboBox *>(u"kind"_s) && p->findChild<QComboBox *>(u"kind"_s)->isVisible());
        shot(u"sponsor_mark"_s);
        // an impossible one holds everything back until it is fixed
        auto list = p->drafts();
        SponsorContrib::Draft bad;
        bad.start = 50;
        bad.end = 40;
        list << bad;
        p->setDrafts(list);
        QVERIFY(!p->submitButton()->isEnabled());
        QVERIFY(p->findChild<QLabel *>(u"problem"_s));
        list.removeLast();
        p->setDrafts(list);
        QVERIFY(p->submitButton()->isEnabled());
        // sent
        p->submitButton()->click();
        QTRY_VERIFY_WITH_TIMEOUT(p->drafts().isEmpty(), 5000);
        const auto *sent = fake.last(u"/api/skipSegments"_s);
        QVERIFY(sent && sent->method == "POST");
        QCOMPARE(sent->body["videoID"_L1].toString(), v.id);
        QCOMPARE(sent->body["userID"_L1].toString(), SponsorContrib::privateId());
        QVERIFY(sent->body["userAgent"_L1].toString().startsWith(u"GlassTube/"_s));
        const QJsonObject seg = sent->body["segments"_L1].toArray().first().toObject();
        QCOMPARE(seg["category"_L1].toString(), u"sponsor"_s);
        QCOMPARE(seg["actionType"_L1].toString(), u"skip"_s);
        QVERIFY(qAbs(seg["segment"_L1].toArray().at(0).toDouble() - from) < 0.01);
        QVERIFY(qAbs(seg["segment"_L1].toArray().at(1).toDouble() - to) < 0.01);
        QVERIFY(p->status().contains(u"Thank you"_s));
        const auto have = w->watch()->sponsors()->segments();
        const auto made = std::find_if(have.begin(), have.end(), [](const Segment &x) { return x.id.startsWith(u"made-uuid"_s); });
        QVERIFY(made != have.end()); // in effect at once
        QVERIFY(SponsorContrib::isMine(made->id));
        // refused: the reason is shown, and the part is kept to change
        SponsorContrib::Draft early;
        early.start = 0.2;
        early.end = 5;
        early.category = u"intro"_s;
        p->setDrafts({early});
        p->submit(true);
        QTRY_VERIFY_WITH_TIMEOUT(p->status().contains(u"locked"_s), 5000);
        QCOMPARE(p->drafts().size(), 1);
        QCOMPARE(fake.last(u"/api/skipSegments"_s)->body["segments"_L1].toArray().first().toObject()["category"_L1].toString(), u"intro"_s);
        p->setDrafts({});
        // voting on someone else's
        const QString uuid = u"0f1e2d3c4b5a69788796a5b4c3d2e1f0aa"_s;
        w->watch()->sponsors()->setSegments({{uuid, u"selfpromo"_s, u"skip"_s, 40, 55}});
        QTRY_VERIFY(p->findChild<QWidget *>(uuid));
        auto *row = p->findChild<QWidget *>(uuid);
        auto *up = row->findChild<QToolButton *>(u"up"_s);
        QVERIFY(up->isEnabled() && !up->isChecked());
        up->click();
        QTRY_VERIFY(fake.last(u"/api/voteOnSponsorTime"_s));
        QUrlQuery q(fake.last(u"/api/voteOnSponsorTime"_s)->url);
        QCOMPARE(q.queryItemValue(u"UUID"_s), uuid);
        QCOMPARE(q.queryItemValue(u"type"_s), u"1"_s);
        QCOMPARE(q.queryItemValue(u"userID"_s), SponsorContrib::privateId());
        QTRY_COMPARE(SponsorContrib::myVote(uuid), 1);
        QTRY_VERIFY(p->findChild<QWidget *>(uuid) && p->findChild<QWidget *>(uuid)->findChild<QToolButton *>(u"up"_s)->isChecked());
        shot(u"sponsor_vote"_s);
        p->findChild<QWidget *>(uuid)->findChild<QToolButton *>(u"up"_s)->click(); // taken back
        QTRY_COMPARE(QUrlQuery(fake.last(u"/api/voteOnSponsorTime"_s)->url).queryItemValue(u"type"_s), u"20"_s);
        QTRY_COMPARE(SponsorContrib::myVote(uuid), 0);
        // another kind
        bool changed = false;
        SponsorContrib::changeCategory(uuid, u"sponsor"_s, this, [&](const QString &e) { changed = e.isEmpty(); });
        QTRY_VERIFY(changed);
        QCOMPARE(QUrlQuery(fake.last(u"/api/voteOnSponsorTime"_s)->url).queryItemValue(u"category"_s), u"sponsor"_s);
        // a name, and what was given
        bool named = false;
        SponsorContrib::setUsername(u" Musab "_s, this, [&](const QString &e) { named = e.isEmpty(); });
        QTRY_VERIFY(named);
        QCOMPARE(QUrlQuery(fake.last(u"/api/setUsername"_s)->url).queryItemValue(u"username"_s), u"Musab"_s);
        QJsonObject info;
        SponsorContrib::stats(this, [&](const QJsonObject &o, const QString &) { info = o; });
        QTRY_COMPARE(info["segmentCount"_L1].toInt(), 3);
        QCOMPARE(QUrlQuery(fake.last(u"/api/userInfo"_s)->url).queryItemValue(u"publicUserID"_s), SponsorContrib::publicId(SponsorContrib::privateId()));
        QVERIFY(!fake.last(u"/api/userInfo"_s)->url.toString().contains(SponsorContrib::privateId())); // the secret one stays here
        // made-up videos never reach the real server
        qunsetenv("GLASSTUBE_SPONSORBLOCK");
        QString refused;
        SponsorContrib::submit(v.id, 120, {d}, this, [&](const QList<Segment> &, const QString &e) { refused = e; });
        QVERIFY(!refused.isEmpty());
        p->hide();
    }
    void commentsSearchSortAndPictures()
    {
        const QString key
            = u"Eg0SC2RRdzR3OVdnWGNRGAYyWCIxIgtkUXc0dzlXZ1hjUTAAeAKqAhpVZ3pLWWtzcWVRNWdBM3QwZzBGNEFhQUJBZ_ADATABQiFlbmdhZ2VtZW50LXBhbmVsLWNvbW1lbnRzLXNlY3Rpb24%3D"_s;
        const QString newest = CommentsPanel::sortedKey(key, u"dQw4w9WgXcQ"_s, true);
        QVERIFY(!newest.isEmpty() && newest != key && newest.size() >= key.size() - 3);
        QCOMPARE(CommentsPanel::sortedKey(newest, u"dQw4w9WgXcQ"_s, false), CommentsPanel::sortedKey(key, u"dQw4w9WgXcQ"_s, false));
        QVERIFY(CommentsPanel::sortedKey(u"nonsense"_s, u"dQw4w9WgXcQ"_s, true).isEmpty());
        w->resize(1580, 920);
        const Video v = Sample::section(u"Home"_s)[3];
        auto &list = Library::self().comments(v);
        Comment c; // a lively one
        c.author = u"@starter"_s;
        c.text = u"a very particular sentence about lighthouses"_s;
        c.age = u"2 days ago"_s;
        c.likes = 99999;
        for (const auto &[who, text] : std::initializer_list<std::pair<const char *, const char *>> {{"@ann", "I agree"},
                                                                                                     {"@starter", "@ann thank you"},
                                                                                                     {"@bob", "@ann why though? zebra"},
                                                                                                     {"@ann", "@bob because"},
                                                                                                     {"@cat", "@bob same question"}}) {
            Comment r;
            r.author = QString::fromLatin1(who);
            r.text = QString::fromLatin1(text);
            r.id = r.author + r.text;
            r.age = u"1 day ago"_s;
            c.replies << r;
        }
        list.prepend(c);
        w->openVideo(v, false);
        QTest::qWait(300);
        auto *p = w->watch()->comments();
        w->watch()->showComments(true);
        const auto shown = [&] {
            QList<CommentItem *> out;
            for (auto *i : p->items())
                if (i->isVisibleTo(i->parentWidget()))
                    out << i;
            return out;
        };
        const auto all = shown().size();
        QVERIFY(all > 5);
        p->search(u"particular lighthouses"_s);
        QTRY_COMPARE(shown().size(), 1);
        p->search(u"zebra"_s); // only in a reply: it opens there
        QTRY_VERIFY(shown().size() == 1 && shown().first()->repliesToggle());
        QVERIFY(shown().first()->author() == "@starter"_L1);
        shot(u"comments-search"_s);
        p->search(u"@nobody-of-that-name"_s);
        QTRY_VERIFY(shown().isEmpty());
        p->search({});
        QTRY_COMPARE(shown().size(), all);
        p->setSort(CommentsPanel::Liked);
        QTRY_COMPARE(p->items().size(), all);
        for (qsizetype i = 1; i < all; ++i)
            QVERIFY(p->items()[i - 1]->thread()->likes >= p->items()[i]->thread()->likes);
        p->setSort(CommentsPanel::Replied);
        for (qsizetype i = 1; i < all; ++i)
            QVERIFY(p->items()[i - 1]->thread()->replies.size() >= p->items()[i]->thread()->replies.size());
        p->setSort(CommentsPanel::Liked);
        auto *item = p->items().first();
        QCOMPARE(item->author(), u"@starter"_s);
        item->expandReplies(true);
        auto *thread = item->findChild<QToolButton *>(u"thread"_s);
        QVERIFY(thread && thread->text().contains(u"@bob"_s) && thread->text().contains(u"3 replies"_s));
        shot(u"comments-threads-closed"_s);
        QTest::mouseClick(thread, Qt::LeftButton);
        QTest::qWait(100);
        for (auto *b : item->findChildren<QToolButton *>(u"thread"_s))
            if (b->isVisible() && b != thread)
                QTest::mouseClick(b, Qt::LeftButton);
        QTest::qWait(150);
        shot(u"comments-threads"_s);
        // someone's picture, large
        auto *pic = item->findChild<QLabel *>();
        QVERIFY(pic);
        QTest::mouseClick(pic, Qt::LeftButton);
        auto *f = qobject_cast<PictureFolder *>(Folder::in(w->page()));
        QVERIFY(f);
        QTRY_VERIFY(!FrameClock::self().running(f));
        QTest::qWait(100);
        shot(u"picture"_s);
        QCOMPARE(PictureFolder::sized(u"https://yt3.ggpht.com/x=s88-c-k-no"_s, 900), u"https://yt3.ggpht.com/x=s900-c-k-no"_s);
        QTest::keyClick(f, Qt::Key_Escape);
        QTRY_VERIFY(!Folder::in(w->page()));
        w->resize(380, 600);
        QTest::qWait(300);
        f = PictureFolder::open(w->watch(), {}, u"Someone"_s, {});
        QVERIFY(f->rect().contains(f->box()->geometry()));
        f->close(false);
        w->resize(1500, 920);
        Library::self().comments(v).removeFirst();
        w->watch()->showComments(false);
        w->page()->back();
    }
    void bellDropsDown()
    {
        w->page()->goSection(u"Home"_s);
        QTest::qWait(200);
        const QString before = w->page()->place().section;
        w->bell()->trigger();
        BellMenu *m = nullptr;
        QTRY_VERIFY((m = w->findChild<BellMenu *>()) && m->isVisible());
        QCOMPARE(w->page()->place().section, before); // the page stays
        QVERIFY(m->model()->rowCount() > 5 && m->view()->isVisible());
        QTest::qWait(1200);
        if (qEnvironmentVariableIsSet("GLASSTUBE_SHOTS"))
            m->grab().save(qEnvironmentVariable("GLASSTUBE_SHOTS") + u"/f_bell.png"_s);
        QTest::keyClick(m, Qt::Key_Escape);
        QTRY_VERIFY(!m->isVisible());
        QTest::qWait(300);
        w->bell()->trigger();
        QTRY_VERIFY(m->isVisible());
        w->bell()->trigger(); // the bell closes it as well
        QTRY_VERIFY(!m->isVisible());
        QTest::qWait(300);
        w->bell()->trigger();
        QTRY_VERIFY(m->isVisible());
        const Video v = m->model()->videos()[1];
        Q_EMIT m->view()->openVideo(v, false);
        QTRY_VERIFY(!m->isVisible() && w->watch() && w->watch()->video().id == v.id);
        w->page()->back();
    }
    void savedComments()
    {
        auto &a = CommentArchive::self();
        QCOMPARE(CommentArchive::number(u"1.2K"_s), 1200);
        QCOMPARE(CommentArchive::number(u"1,234"_s), 1234);
        QCOMPARE(CommentArchive::number(u"3M"_s), 3000000);
        QVERIFY(CommentArchive::ageSeconds(u"2 years ago"_s) > CommentArchive::ageSeconds(u"11 months ago (edited)"_s));
        const Video v = Sample::section(u"cc"_s, 1).first();
        const auto real = Sample::comments(v);
        QVERIFY(real.size() > 6);
        CommentArchive::Options o;
        o.from = 2;
        o.to = 5;
        QTemporaryDir dir;
        o.file = dir.filePath(u"c.csv"_s);
        a.fetch(v, o);
        QVERIFY(a.fetching(v.id));
        QTRY_VERIFY(!a.fetching(v.id));
        const auto *c = a.find(v.id);
        QVERIFY(c && !c->whole);
        QCOMPARE(c->list.size(), 4); // two to five
        QCOMPARE(c->list[0].text, real[1].text);
        QVERIFY(QFileInfo(o.file).size() > 100);
        a.fetch(v, {});
        QTRY_VERIFY(!a.fetching(v.id));
        c = a.find(v.id);
        QVERIFY(c->whole);
        QCOMPARE(c->list.size(), real.size());
        QCOMPARE(std::count_if(a.all().begin(), a.all().end(), [&](const auto &x) { return x.video.id == v.id; }), 1);
        // what is written can be read, and cannot run in a spreadsheet
        SavedComments nasty = *c;
        nasty.list[0].text = u"=cmd|' /C calc'!A0, \"quoted\"\nsecond"_s;
        const QByteArray csv = CommentArchive::render(u"csv"_s, nasty);
        QVERIFY(csv.contains("\"'=cmd|' /C calc'!A0, \"\"quoted\"\"\nsecond\""));
        const auto json = QJsonDocument::fromJson(CommentArchive::render(u"json"_s, *c)).object();
        QCOMPARE(json["comments"_L1].toArray().size(), real.size());
        const QString txt = QString::fromUtf8(CommentArchive::render(u"txt"_s, *c));
        QVERIFY(txt.contains(real[0].author) && txt.contains(u"1. "_s));
        // the page
        w->page()->goSection(u"Comments"_s);
        QTest::qWait(300);
        auto *tree = w->page()->currentWidget()->findChild<QTreeWidget *>();
        QVERIFY(tree && tree->isVisible());
        QCOMPARE(tree->topLevelItemCount(), int(real.size()));
        shot(u"comments-saved"_s);
        QLineEdit *search = nullptr;
        for (auto *e : w->page()->currentWidget()->findChildren<QLineEdit *>())
            if (e->isVisible())
                search = e;
        QVERIFY(search);
        search->setText(u"no such words at all"_s);
        QTRY_VERIFY(tree->topLevelItem(0)->isHidden());
        search->clear();
        QTRY_VERIFY(!tree->topLevelItem(0)->isHidden());
        Q_EMIT tree->header()->sectionClicked(1); // by author
        QVERIFY(tree->topLevelItem(0)->text(1).compare(tree->topLevelItem(1)->text(1), Qt::CaseInsensitive) <= 0);
        a.remove(v.id);
        QVERIFY(!a.find(v.id));
    }
    void transcriptGroups()
    {
        auto &t = Transcripts::self();
        const QList<Cue> cues {{0, 2, u"first line"_s}, {65, 70, u"second line"_s}};
        QStringList keys;
        for (const char *id : {"ggggggggg_1", "ggggggggg_2", "ggggggggg_3"}) {
            Video v = vid(QString::fromLatin1(id), u"Keeper"_s);
            v.title = u"Talk "_s + QLatin1Char(id[10]);
            t.save(v, u"en"_s, u"English"_s, cues, true);
            keys << t.anyKey(v.id);
        }
        const QString g = t.createGroup(u"Course"_s);
        QCOMPARE(t.createGroup(u"course"_s), g); // one of that name
        t.addToGroup(g, keys);
        t.addToGroup(g, keys); // once
        QCOMPARE(t.group(g)->keys, keys);
        t.moveInGroup(g, keys[2], -1);
        QCOMPARE(t.group(g)->keys, (QStringList {keys[0], keys[2], keys[1]}));
        t.moveInGroup(g, keys[2], 1);
        t.moveInGroup(g, keys[0], -1); // already first
        QCOMPARE(t.group(g)->keys, keys);
        const QString one = Transcripts::together(u"Course"_s, t.inGroup(g), Transcripts::Plain);
        QVERIFY(one.startsWith(u"Course\n"_s) && one.indexOf(u"1. Talk 1"_s) < one.indexOf(u"2. Talk 2"_s)
                && one.indexOf(u"2. Talk 2"_s) < one.indexOf(u"3. Talk 3"_s));
        QCOMPARE(one.count(u"first line"_s), 3);
        QVERIFY(!one.contains(u"1:05"_s));
        QVERIFY(Transcripts::together(u"C"_s, t.inGroup(g), Transcripts::Times).contains(u"1:05"_s));
        QVERIFY(Transcripts::together(u"C"_s, t.inGroup(g), Transcripts::Markdown).contains(u"t=65"_s));
        // the page
        w->page()->goSection(u"Transcripts"_s);
        QTest::qWait(300);
        QListWidget *folders = nullptr, *list = nullptr;
        for (auto *l : w->page()->currentWidget()->findChildren<QListWidget *>()) {
            for (int i = 0; i < l->count(); ++i)
                if (l->item(i)->data(Qt::UserRole).toString() == g)
                    folders = l;
            if (l->iconSize() == QSize(96, 54))
                list = l;
        }
        QVERIFY(folders && list);
        for (int i = 0; i < folders->count(); ++i)
            if (folders->item(i)->data(Qt::UserRole).toString() == g) {
                QVERIFY(folders->item(i)->text().contains(u"(3)"_s));
                folders->setCurrentRow(i);
            }
        QTRY_COMPARE(list->count(), 3);
        QCOMPARE(list->item(0)->data(Qt::UserRole).toString(), keys[0]); // in the group's order
        shot(u"transcript-groups"_s);
        t.remove(keys[1]);
        QTRY_COMPARE(list->count(), 2);
        t.save(vid(u"ggggggggg_2"_s, u"Keeper"_s), u"en"_s, u"English"_s, cues, true); // again: back in its place
        QTRY_COMPARE(list->count(), 3);
        // a batch into a group keeps the order it was given in
        const QString h = t.createGroup(u"Batch"_s);
        const auto batch = Sample::section(u"batch"_s, 4);
        t.fetch(batch, {}, h);
        QTRY_COMPARE_WITH_TIMEOUT(t.work().left, 0, 6000);
        QCOMPARE(t.inGroup(h).size(), 4);
        for (int i = 0; i < 4; ++i)
            QCOMPARE(t.inGroup(h)[i]->video.id, batch[i].id);
        t.fetch({batch[0]}, {}, g); // kept already: only added
        QTRY_COMPARE_WITH_TIMEOUT(t.work().left, 0, 3000);
        QCOMPARE(t.inGroup(g).size(), 4);
        t.removeGroup(h);
        QCOMPARE(t.groups().size(), 1);
        QVERIFY(!t.anyKey(batch[3].id).isEmpty()); // the transcripts stay
        for (const Video &v : batch)
            t.remove(t.anyKey(v.id));
        for (const QString &k : keys)
            t.remove(k);
        t.removeGroup(g);
        QVERIFY(t.groups().isEmpty());
    }
    void transcriptsOfVideosNotOpened()
    {
        auto &t = Transcripts::self();
        QMap<QString, QString> subs {{u"de"_s, u"German"_s}, {u"en·auto"_s, u"English (automatic)"_s}, {u"fr-orig·auto"_s, u"French (automatic)"_s}};
        QString name;
        QCOMPARE(YouTube::bestTranscript(subs), u"de"_s);
        QCOMPARE(YouTube::bestTranscript(subs, u"en"_s), u"en·auto"_s);
        QCOMPARE(YouTube::bestTranscript(subs, u"ar"_s, &name), u"de>ar"_s);
        QVERIFY(name.contains(u"German"_s));
        QVERIFY(YouTube::bestTranscript({}, u"en"_s).isEmpty());
        w->page()->goSection(u"Transcripts"_s);
        auto list = Sample::section(u"fetch"_s, 3);
        const auto n = t.all().size();
        const bool playing = w->page()->onVideo();
        t.fetch(list);
        t.fetch({list[0]}); // asked twice, fetched once
        QCOMPARE(t.work().left, 3);
        QVERIFY(t.fetching(list[2].id));
        QTest::qWait(60);
        shot(u"transcripts-work"_s);
        QTRY_COMPARE_WITH_TIMEOUT(t.work().left, 0, 5000);
        QCOMPARE(t.all().size(), n + 3);
        QCOMPARE(w->page()->onVideo(), playing); // nothing was opened
        QCOMPARE(t.find(t.anyKey(list[1].id))->video.title, list[1].title);
        t.fetch(list); // kept already
        QTRY_COMPARE_WITH_TIMEOUT(t.work().left, 0, 5000);
        QCOMPARE(t.all().size(), n + 3);
        for (const Video &v : list)
            t.remove(t.anyKey(v.id));
        t.fetch(list);
        t.stopFetching();
        QTest::qWait(800);
        QCOMPARE(t.work().left, 0);
        QCOMPARE(t.all().size(), n);
        QCOMPARE(t.fetchLinks(u"nothing here https://example.com/x"_s), 0);
        // the card's menu
        w->page()->goSection(u"Home"_s);
        QTest::qWait(400);
        VideoView *view = nullptr;
        for (auto *x : w->page()->currentWidget()->findChildren<VideoView *>())
            if (x->isVisible() && x->model() && x->model()->rowCount() && x->layout() == VideoView::Grid && x->visualRect(x->model()->index(0, 0)).isValid()) {
                view = x;
                break;
            }
        QVERIFY(view);
        const auto entry = [&]() -> QAction * {
            const QPoint at = view->visualRect(view->model()->index(0, 0)).center();
            QContextMenuEvent e(QContextMenuEvent::Mouse, at, view->viewport()->mapToGlobal(at));
            QCoreApplication::sendEvent(view->viewport(), &e);
            const auto menus = view->findChildren<QMenu *>(Qt::FindDirectChildrenOnly);
            for (auto *m : menus)
                if (m == menus.last())
                    for (auto *a : m->actions())
                        if (a->text().endsWith(u"transcript"_s) && !a->text().startsWith(u"Check"_s))
                            return a;
            return nullptr;
        };
        const Video first = view->model()->index(0, 0).data(VideoModel::VideoRole).value<Video>();
        QAction *a = entry();
        QVERIFY(a);
        QCOMPARE(a->text(), u"Save transcript"_s);
        a->trigger();
        qobject_cast<QMenu *>(a->parent())->close();
        QTRY_VERIFY(!t.anyKey(first.id).isEmpty());
        QTest::qWait(300);
        a = entry();
        QVERIFY(a);
        QCOMPARE(a->text(), u"Show saved transcript"_s);
        qobject_cast<QMenu *>(a->parent())->close();
        t.remove(t.anyKey(first.id));
    }
    void progress()
    {
        auto &lib = Library::self();
        Video v = vid(u"ppppppppppp"_s, u"C"_s);
        lib.setProgress(v, 300, 600);
        QCOMPARE(lib.fraction(v.id), 0.5);
        QCOMPARE(lib.position(v.id), 300.0);
        {
            const auto list = lib.continueWatching();
            QVERIFY(std::any_of(list.begin(), list.end(), [&](const Video &x) { return x.id == v.id; }));
        }
        lib.setProgress(v, 598, 600);
        {
            const auto left = lib.continueWatching();
            QVERIFY(std::none_of(left.begin(), left.end(), [&](const Video &x) { return x.id == v.id; })); // finished
        }
        QCOMPARE(lib.position(v.id), 0.0); // starts over
        lib.forgetProgress(v.id);
        QCOMPARE(lib.fraction(v.id), 0.0);
        v.live = true;
        lib.setProgress(v, 300, 600);
        QCOMPARE(lib.fraction(v.id), 0.0); // streams have no place to go back to
    }
    void downloadsTakeTurns()
    {
        auto &lib = Library::self();
        const int was = Download::atOnce();
        lib.pauseDownloads();
        Download::setAtOnce(2);
        QList<Download *> mine;
        for (int i = 0; i < 4; ++i)
            mine << lib.download(vid(u"d%1"_s.arg(i), u"C"_s), {});
        const auto in = [&](Download::State s) { return std::count_if(mine.begin(), mine.end(), [s](Download *d) { return d->state() == s; }); };
        QCOMPARE(in(Download::Active), 2);
        QCOMPARE(in(Download::Queued), 2);
        QCOMPARE(mine[0]->state(), Download::Active); // in the order they were asked for
        mine[0]->pause();
        QTRY_COMPARE(mine[2]->state(), Download::Active);
        lib.pauseDownloads();
        QCOMPARE(in(Download::Active) + in(Download::Queued), 0);
        lib.resumeDownloads();
        QCOMPARE(std::count_if(lib.downloads().begin(), lib.downloads().end(), [](Download *d) { return d->state() == Download::Active; }), 2);

        // what is stored comes back
        std::unique_ptr<Download> copy(Download::fromJson(mine[1]->toJson(), nullptr));
        QVERIFY(copy);
        QCOMPARE(copy->video().title, mine[1]->video().title);
        QCOMPARE(copy->state(), Download::Queued); // its turn still comes
        mine[1]->start();
        copy.reset(Download::fromJson(mine[1]->toJson(), nullptr));
        QCOMPARE(copy->state(), Download::Paused); // what ran waits to be resumed
        w->page()->goSection(u"Downloads"_s);
        QTest::qWait(400);
        shot(u"downloads"_s);
        for (Download *d : std::as_const(mine))
            lib.removeDownload(d);
        Download::setAtOnce(was);
    }
    void commentWriting()
    {
        Composer c(u"Say"_s, u"Post"_s, true);
        c.show();
        c.begin();
        auto *e = c.edit();
        e->setPlainText(u"hello world"_s);
        e->selectAll();
        c.wrap('*'_L1);
        QCOMPARE(e->toPlainText(), u"*hello world*"_s);
        e->selectAll();
        c.wrap('*'_L1);
        QCOMPARE(e->toPlainText(), u"hello world"_s);
        const QString html = RichText::html(u"*bold* and _slanted_ and -gone- but 2*3*4, snake_case_name, well-known-thing"_s, Qt::red, 0, true);
        QVERIFY(html.contains(u"<b>bold</b>"_s) && html.contains(u"<i>slanted</i>"_s) && html.contains(u"<s>gone</s>"_s));
        QVERIFY(html.contains(u"2*3*4"_s) && html.contains(u"snake_case_name"_s) && html.contains(u"well-known-thing"_s));
        QVERIFY(!RichText::html(u"*<script>*"_s, Qt::red, 0, true).contains(u"<script>"_s));
        // drafts
        c.setDraftKey(u"draft-test"_s);
        e->setPlainText(u"not sent yet"_s);
        Composer d(u"Say"_s, u"Post"_s, true);
        d.setDraftKey(u"draft-test"_s);
        QCOMPARE(d.edit()->toPlainText(), u"not sent yet"_s);
        d.setDraftKey(u"another"_s); // another video: its own words, and the first ones stay
        QVERIFY(d.edit()->toPlainText().isEmpty());
        QCOMPARE(Library::self().draft(u"draft-test"_s), u"not sent yet"_s);
        c.done();
        QVERIFY(Library::self().draft(u"draft-test"_s).isEmpty());
        // letters typed here are words, not player commands
        QKeyEvent k(QEvent::ShortcutOverride, Qt::Key_K, {});
        QCoreApplication::sendEvent(e, &k);
        QVERIFY(k.isAccepted());
        // answering an answer names its author once
        w->openVideo(Sample::section(u"Home"_s)[2], false);
        auto *panel = w->watch()->findChild<CommentsPanel *>();
        CommentItem *thread = nullptr;
        for (auto *i : panel->items())
            if (i->repliesToggle() && i->repliesToggle()->isVisibleTo(i) && !thread)
                thread = i;
        QVERIFY(thread);
        Q_EMIT thread->findChild<CommentItem *>()->replyTo(u"@somebody"_s);
        QCOMPARE(thread->composer()->edit()->toPlainText(), u"@somebody "_s);
        thread->composer()->edit()->setPlainText(u"@somebody I agree"_s);
        QTest::keyClick(thread->composer()->edit(), Qt::Key_Return, Qt::ControlModifier);
        bool there = false;
        for (auto *r : thread->findChildren<CommentItem *>())
            there |= r->text()->plain() == u"@somebody I agree"_s;
        QVERIFY(there);
    }
    void chatPictures()
    {
        ChatPanel p;
        p.resize(340, 420);
        p.show();
        p.setKey(u"k"_s);
        for (int i = 0; i < 4; ++i)
            p.add({{u"id"_s, QString::number(i)},
                   {u"author"_s, u"@viewer%1"_s.arg(i)},
                   {u"text"_s, u"message number %1 with enough words to go on over a second line"_s.arg(i)},
                   {u"role"_s,
                    i == 1       ? u"moderator"_s
                        : i == 2 ? u"member"_s
                                 : QString()}});
        p.add({{u"id"_s, u"s"_s},
               {u"author"_s, u"@giver"_s},
               {u"text"_s, u"thank you"_s},
               {u"amount"_s, u"$5.00"_s},
               {u"color"_s, 4294953512.0},
               {u"ink"_s, 3741319168.0}});
        QCOMPARE(p.count(), 5);
        QTest::qWait(200);
        const QImage i = p.grabRows();
        // a picture at the start of every row: the column there is not empty
        QSet<QRgb> colors;
        for (int y = 0; y < i.height(); ++y)
            colors.insert(i.pixel(5 + 14, y));
        QVERIFY(colors.size() > 8);
        if (!shots.isEmpty())
            i.save(shots + u"/f_chat.png"_s);
        p.add({{u"removed"_s, u"0"_s}});
        QCOMPARE(p.count(), 5);
        for (int k = 0; k < 600; ++k) // never grows without end
            p.add({{u"id"_s, u"m%1"_s.arg(k)}, {u"author"_s, u"a"_s}, {u"text"_s, u"t"_s}});
        QVERIFY(p.count() <= 500);
    }

    // ------------------------------------------------ the window
    void twoColumns()
    {
        w->resize(1580, 920);
        QTRY_VERIFY(w->width() > 1300); // the compositor answers a resize in its own time (and fits it to the screen)
        w->openVideo(Sample::section(u"Home"_s)[0], false);
        QTest::qWait(300);
        auto *p = w->watch();
        if (p->theater()) // whatever the tests before left: two columns are for the default view with its panel
            w->toggleTheater();
        p->setPanelShown(true);
        p->showComments(true);
        QTest::qWait(300);
        QTabWidget *talk = nullptr, *next = p->panel();
        for (auto *t : p->findChildren<QTabWidget *>(Qt::FindDirectChildrenOnly))
            if (t != next && t->isVisible())
                talk = t;
        QVERIFY2(talk,
                 qPrintable(u"page %1x%2, two columns from %3, window %4x%5, panel %6"_s.arg(p->width())
                                .arg(p->height())
                                .arg(Metrics::px(1280))
                                .arg(w->width())
                                .arg(w->height())
                                .arg(p->panelShown())));
        QVERIFY(talk->x() >= p->surface()->geometry().right()); // both right of the video
        QVERIFY(next->x() >= talk->geometry().right()); // comments left, next right
        QVERIFY(talk->indexOf(p->comments()) >= 0);
        QCOMPARE(next->indexOf(p->comments()), -1);
        shot(u"columns"_s);
    }
    void onlyTabsWithSomethingInThem()
    {
        auto &lib = Library::self();
        lib.clearQueue();
        w->resize(1580, 920);
        auto list = Sample::section(u"Home"_s);
        Video plain;
        for (const Video &v : list)
            if (!v.live && plain.id.isEmpty())
                plain = v;
        w->openVideo(plain, false);
        QTest::qWait(300);
        auto *p = w->watch();
        const auto names = [&] {
            QStringList l;
            for (int i = 0; i < p->panel()->count(); ++i)
                l << p->panel()->tabToolTip(i) + p->panel()->tabText(i);
            return l;
        };
        QCOMPARE(names(), (QStringList {u"Next"_s, u"Chapters"_s, u"Transcript"_s})); // no queue
        lib.enqueue(list[3]);
        QCOMPARE(names(), (QStringList {u"Next"_s, u"Queue"_s, u"Chapters"_s, u"Transcript"_s}));
        // the chosen tab stays while others come and go, and comes back to the front itself
        p->panel()->setCurrentWidget(p->transcript());
        Q_EMIT p->panel()->tabBarClicked(p->panel()->indexOf(p->transcript()));
        lib.clearQueue();
        QCOMPARE(names(), (QStringList {u"Next"_s, u"Chapters"_s, u"Transcript"_s}));
        QCOMPARE(p->panel()->currentWidget(), static_cast<QWidget *>(p->transcript()));
        Video live = plain; // no chapters
        live.id = u"live-one"_s;
        live.live = true;
        w->openVideo(live, false);
        QTest::qWait(300);
        QCOMPARE(names(), (QStringList {u"Next"_s, u"Transcript"_s}));
        w->page()->back();
        QTest::qWait(300);
        QCOMPARE(names(), (QStringList {u"Next"_s, u"Chapters"_s, u"Transcript"_s}));
        QCOMPARE(p->panel()->currentWidget(), static_cast<QWidget *>(p->transcript()));
        // comments: closed until asked for, then beside the others; the video gets the room back
        p->showComments(false);
        QTest::qWait(100);
        QVERIFY(!p->comments()->isVisible() && !p->commentsShown());
        const int wide = p->surface()->width();
        shot(u"comments-closed"_s);
        QVERIFY(p->commentsButton()->isVisible());
        QTest::mouseClick(p->commentsButton(), Qt::LeftButton);
        QVERIFY(p->commentsShown() && p->comments()->isVisible());
        QVERIFY(p->surface()->width() < wide);
        QVERIFY(p->comments()->mapTo(p, QPoint()).x() < p->panel()->x());
        QCOMPARE(p->panel()->currentWidget(), static_cast<QWidget *>(p->transcript())); // what was there stays
        shot(u"comments-open"_s);
        QTest::mouseClick(p->commentsButton(), Qt::LeftButton);
        QVERIFY(!p->commentsShown());
        QCOMPARE(p->surface()->width(), wide);
        // narrower: a tab of the one panel; the button brings it to the front
        w->resize(1000, 800);
        QTest::qWait(200);
        QTest::mouseClick(p->commentsButton(), Qt::LeftButton);
        QCOMPARE(p->panel()->currentWidget(), static_cast<QWidget *>(p->comments()));
        p->panel()->setCurrentIndex(p->panel()->indexOf(p->transcript()));
        QTest::mouseClick(p->commentsButton(), Qt::LeftButton);
        QVERIFY(p->commentsShown());
        QTest::mouseClick(p->commentsButton(), Qt::LeftButton);
        QCOMPARE(p->panel()->indexOf(p->comments()), -1);
        // remembered for the next video, and across sizes
        QTest::mouseClick(p->commentsButton(), Qt::LeftButton);
        w->resize(1580, 920);
        QTest::qWait(200);
        QVERIFY(p->commentsShown());
        w->openVideo(list[5], false);
        QTest::qWait(200);
        QVERIFY(w->watch()->commentsShown());
        w->watch()->showComments(false);
    }
    void endOfVideo()
    {
        auto *p = w->watch();
        Library::self().clearQueue();
        p->overlay()->setAutoplay(true);
        p->surface()->setPaused(false);
        QTRY_VERIFY_WITH_TIMEOUT(p->surface()->duration() > 10, 5000);
        p->surface()->seek(p->surface()->duration() - 0.4);
        QTRY_VERIFY_WITH_TIMEOUT(p->endScreen()->isVisible(), 6000);
        QVERIFY(p->endScreen()->counting());
        QTest::qWait(700);
        shot(u"end"_s);
        const QString before = p->video().id;
        QTRY_VERIFY_WITH_TIMEOUT(w->watch() && w->watch()->video().id != before, 9000); // and goes on by itself
        QVERIFY(!w->watch()->endScreen()->isVisible());
        // seeking back takes it away
        p = w->watch();
        QTRY_VERIFY_WITH_TIMEOUT(p->surface()->position() > 0.2, 6000);
        p->surface()->seek(p->surface()->duration() - 0.4);
        QTRY_VERIFY_WITH_TIMEOUT(p->endScreen()->isVisible(), 6000);
        p->surface()->seek(5);
        QTRY_VERIFY(!p->endScreen()->isVisible());
        // without autoplay: a choice, and nothing starts
        p->overlay()->setAutoplay(false);
        p->surface()->seek(p->surface()->duration() - 0.4);
        QTRY_VERIFY_WITH_TIMEOUT(p->endScreen()->isVisible(), 6000);
        QVERIFY(!p->endScreen()->counting());
        shot(u"grid"_s);
        p->overlay()->setAutoplay(true);
        p->surface()->seek(1);
    }
    void queueFollowsAtOnce()
    {
        auto *p = w->watch();
        const auto list = Sample::section(u"queue-test"_s, 3);
        Library::self().playAll(list, false);
        w->openVideo(list[0], false);
        p = w->watch();
        QTRY_VERIFY_WITH_TIMEOUT(!p->surface()->loading() && p->surface()->duration() > 10 && p->surface()->position() > 0.3, 6000);
        p->surface()->seek(p->surface()->duration() - 0.4);
        QTRY_VERIFY_WITH_TIMEOUT(w->watch()->video().id == list[1].id, 4000);
        QVERIFY(!p->endScreen()->isVisible());
        Library::self().clearQueue();
    }
    // The keyboard on a page of cards: Tab enters, the card it is on rises, the arrows move it and go on from one
    // list into the next, Enter plays, and Alt+Home comes back with the keyboard on the card it left from.
    void keyboardOnCards()
    {
        w->page()->goSection(u"Subscriptions"_s); // several lists under each other
        QTest::qWait(1200);
        const auto onList = [] { return qobject_cast<VideoView *>(QApplication::focusWidget()); };
        const auto press = [](Qt::Key k) { QTest::keyClick(QApplication::focusWidget(), k); };
        if (QWidget *f = QApplication::focusWidget()) // the page may have handed the focus to a list already
            f->clearFocus();
        QVERIFY(!onList());
        QTest::keyClick(w, Qt::Key_Tab);
        VideoView *first = onList();
        QVERIFY(first);
        QCOMPARE(first->currentIndex().row(), 0);
        QTRY_VERIFY(first->lift(first->currentIndex()) > 0.9); // it rises like the card under the pointer
        press(Qt::Key_Right);
        QCOMPARE(first->currentIndex().row(), 1);
        QTRY_VERIFY(first->lift(first->model()->index(1, 0)) > 0.9);
        QTRY_VERIFY(first->lift(first->model()->index(0, 0)) < 0.05);
        // Down goes on into the next list (past a "Show More", if there is one), to the card below
        const int x = first->viewport()->mapToGlobal(first->visualRect(first->currentIndex()).center()).x();
        for (int k = 0; k < 30 && (!onList() || onList() == first); ++k)
            press(Qt::Key_Down);
        VideoView *second = onList();
        QVERIFY2(second && second != first, "Down never reached another list of cards");
        QTRY_VERIFY(second->lift(second->currentIndex()) > 0.9);
        QTRY_VERIFY(first->lift(first->currentIndex()) < 0.05);
        const QRect under = second->visualRect(second->currentIndex());
        QVERIFY(qAbs(second->viewport()->mapToGlobal(under.center()).x() - x) <= under.width() / 2 + 1);
        // and Up comes back
        for (int k = 0; k < 30 && onList() != first; ++k)
            press(Qt::Key_Up);
        QCOMPARE(onList(), first);
        QTRY_VERIFY(first->lift(first->currentIndex()) > 0.9);
        // the pointer takes the risen card back
        const QModelIndex other = first->model()->index(0, 0);
        const QPointF at = QRectF(first->visualRect(other)).center();
        QMouseEvent move(QEvent::MouseMove, at, first->viewport()->mapToGlobal(at), Qt::NoButton, Qt::NoButton, {});
        QCoreApplication::sendEvent(first->viewport(), &move);
        QTRY_VERIFY(first->lift(other) > 0.9);
        QTRY_VERIFY(first->lift(first->currentIndex()) < 0.05 || first->currentIndex() == other);
        // Escape lets go
        press(Qt::Key_Left);
        press(Qt::Key_Escape);
        QVERIFY(!onList());
        // Enter plays the card; Alt+Home stops it and comes back, the keyboard on that card
        w->page()->goSection(u"Home"_s);
        QTest::qWait(1200);
        if (QWidget *f = QApplication::focusWidget())
            f->clearFocus();
        QTest::keyClick(w, Qt::Key_Tab);
        first = onList();
        QVERIFY(first);
        press(Qt::Key_Right);
        const int row = first->currentIndex().row();
        press(Qt::Key_Return);
        QTRY_VERIFY(w->watch());
        QTest::keyClick(w, Qt::Key_Home, Qt::AltModifier);
        QTRY_VERIFY(!w->watch());
        QTRY_VERIFY(!w->page()->player() || !w->page()->player()->surface()->playing());
        QTRY_VERIFY(onList());
        QCOMPARE(onList()->currentIndex().row(), row);
        press(Qt::Key_Escape);
    }

    // A button with words between two lists ("Show More") is a stop of its own for Up and Down, and Enter on it
    // puts the keyboard on the first card it brought.
    void keyboardStopsAtShowMore()
    {
        QScrollArea page;
        auto *box = new QWidget;
        auto *column = new QVBoxLayout(box);
        const auto list = [&](const QString &name) {
            auto *v = new VideoView(VideoView::Grid);
            auto *m = new VideoModel(v);
            m->setVideos({vid(name + u"1"_s, u"C"_s), vid(name + u"2"_s, u"C"_s), vid(name + u"3"_s, u"C"_s)});
            v->setModel(m);
            v->setFitContents(true);
            column->addWidget(v);
            return v;
        };
        VideoView *above = list(u"a"_s);
        auto *more = new QToolButton;
        more->setText(u"Show More"_s);
        column->addWidget(more);
        VideoView *below = list(u"b"_s);
        connect(more, &QToolButton::clicked, above,
                [above] { static_cast<VideoModel *>(above->model())->append({vid(u"a4"_s, u"C"_s), vid(u"a5"_s, u"C"_s)}); });
        page.setWidget(box);
        page.setWidgetResizable(true);
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowActive(&page));
        above->takeKeyboard(above->model()->index(1, 0));
        QVERIFY(above->hasFocus());
        QTest::keyClick(above, Qt::Key_Down);
        QCOMPARE(QApplication::focusWidget(), more);
        QTest::keyClick(more, Qt::Key_Up);
        QVERIFY(above->hasFocus());
        QCOMPARE(above->currentIndex().row(), 1); // the column it came from
        QTest::keyClick(above, Qt::Key_Down);
        QTest::keyClick(more, Qt::Key_Down);
        QVERIFY(below->hasFocus());
        QCOMPARE(below->currentIndex().row(), 1);
        QTest::keyClick(below, Qt::Key_Up);
        QCOMPARE(QApplication::focusWidget(), more);
        QTest::keyClick(more, Qt::Key_Return);
        QTRY_VERIFY(above->hasFocus());
        QCOMPARE(above->model()->rowCount(), 5);
        QCOMPARE(above->currentIndex().row(), 3); // the first new card
        // at the end of the page the keyboard stays where it is
        below->takeKeyboard(below->model()->index(2, 0));
        QTest::keyClick(below, Qt::Key_Down);
        QVERIFY(below->hasFocus());
        QCOMPARE(below->currentIndex().row(), 2);
    }

    void preview()
    {
        if (CardPreview::wanted() && !CardPreview::enabled())
            QSKIP("the network is metered (a phone's connection, say): previews stay off on it");
        w->page()->goSection(u"Home"_s);
        QTest::qWait(1200);
        VideoView *v = nullptr;
        for (auto *x : w->page()->currentWidget()->findChildren<VideoView *>())
            if (x->isVisible() && x->model()->rowCount() > 4)
                v = x;
        QVERIFY(v);
        int row = 0; // streams have no preview
        while (v->model()->index(row, 0).data(VideoModel::VideoRole).value<Video>().live
               || v->model()->index(row + 1, 0).data(VideoModel::VideoRole).value<Video>().live)
            ++row;
        const QModelIndex i = v->model()->index(row, 0);
        const auto move = [v](const QPointF &at) {
            QMouseEvent e(QEvent::MouseMove, at, v->viewport()->mapToGlobal(at), Qt::NoButton, Qt::NoButton, {});
            QCoreApplication::sendEvent(v->viewport(), &e);
        };
        QWindow *win = w->windowHandle();
        move(QRectF(v->visualRect(i)).center());
        qInfo("previews allowed: %d, card live %d", CardPreview::enabled(), i.data(VideoModel::VideoRole).value<Video>().live);
        QTRY_VERIFY_WITH_TIMEOUT(CardPreview::self().showing(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(CardPreview::self().surface()->position() > 0.5, 6000);
        QVERIFY(CardPreview::self().surface()->muted()); // silent until asked
        QCOMPARE(w->windowHandle(), win);
        QCOMPARE(CardPreview::self().surface()->geometry(), VideoDelegate::thumbRect(v->layout(), v->visualRect(i)));
        shot(u"preview"_s);
        const QRect g = CardPreview::self().surface()->geometry();
        QVERIFY(CardPreview::self().click(QPoint(g.right() - 18, g.top() + 18))); // the speaker
        QVERIFY(!CardPreview::self().surface()->muted());
        CardPreview::self().click(QPoint(g.right() - 18, g.top() + 18));
        move(QRectF(v->visualRect(v->model()->index(row + 1, 0))).center());
        QTRY_VERIFY(CardPreview::self().showing() && CardPreview::self().surface()->x() != g.x()); // one at a time, under the pointer
        v->verticalScrollBar()->setValue(v->verticalScrollBar()->value() + 40);
        QTRY_VERIFY(!CardPreview::self().showing());
        CardPreview::setWanted(false);
        move(QRectF(v->visualRect(i)).center() + QPointF(3, 3));
        QTest::qWait(800);
        QVERIFY(!CardPreview::self().showing());
        CardPreview::setWanted(true);
    }
    void shortsFlow()
    {
        w->page()->goSection(u"Shorts"_s);
        QTRY_VERIFY(shorts());
        auto *s = shorts();
        QTRY_VERIFY_WITH_TIMEOUT(s->current() && s->current()->ready(), 8000);
        QTRY_VERIFY_WITH_TIMEOUT(s->current()->surface()->position() > 0.4, 5000);
        shot(u"shorts"_s);
        // the next one is ready before it is asked for
        ShortCell *next = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                for (auto *c : s->findChildren<ShortCell *>())
                    if (c->index() == 1)
                        next = c;
                return next && next->ready();
            }(),
            8000);
        QVERIFY(next->surface()->paused());
        QElapsedTimer t;
        t.start();
        QTest::keyClick(s, Qt::Key_Down);
        QCOMPARE(s->at(), 1);
        QTRY_VERIFY(s->current() == next && !next->surface()->paused());
        const double from = next->surface()->position();
        QTRY_VERIFY(next->surface()->position() > from + 0.02);
        qInfo("flick to a moving picture: %lld ms", t.elapsed());
        QTRY_VERIFY(!FrameClock::self().running(s));
        // one notch, one Short; back as well
        const QPointF over = s->current()->geometry().center(); // over the Short: over the comments, the wheel reads them
        QWheelEvent down(over, s->mapToGlobal(over), {}, {0, -120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(s, &down);
        QCOMPARE(s->at(), 2);
        QTest::qWait(400);
        QTest::keyClick(s, Qt::Key_Up);
        QCOMPARE(s->at(), 1);
        // dragging follows the pointer and snaps
        QTRY_VERIFY(s->current() && s->current()->ready());
        QTest::qWait(500);
        const QPoint c = s->current()->geometry().center();
        QTest::mousePress(s, Qt::LeftButton, {}, c);
        for (int k = 1; k <= 10; ++k) {
            QMouseEvent e(QEvent::MouseMove, c - QPointF(0, k * 25), s->mapToGlobal(c - QPointF(0, k * 25)), Qt::NoButton, Qt::LeftButton, {});
            QCoreApplication::sendEvent(s, &e);
        }
        QTest::mouseRelease(s, Qt::LeftButton, {}, c - QPoint(0, 250));
        QCOMPARE(s->at(), 2);
        // a click pauses
        QTest::qWait(700);
        QVERIFY(!s->current()->surface()->paused());
        QTest::mouseClick(s, Qt::LeftButton, {}, s->current()->geometry().center());
        QVERIFY(s->current()->surface()->paused());
        QTest::keyClick(s, Qt::Key_Space);
        QVERIFY(!s->current()->surface()->paused());
        // a medium window: comments slide in beside, and the video makes room (wide ones show them from the start)
        w->resize(1000, 800);
        if (s->commentsOpen())
            s->showComments(false, false);
        QTRY_VERIFY(!FrameClock::self().running(s));
        const int x = s->current()->x();
        QTest::keyClick(s, Qt::Key_C);
        QTRY_VERIFY(!FrameClock::self().running(s));
        QVERIFY(s->commentsOpen());
        QVERIFY(s->current()->x() < x);
        shot(u"shorts-comments"_s);
        QTest::keyClick(s, Qt::Key_C);
        QTRY_VERIFY(!FrameClock::self().running(s));
        // thirty flicks: never more than four players, always the right one playing
        QList<double> gaps;
        for (int k = 0; k < 30; ++k) {
            QTest::keyClick(s, Qt::Key_Down);
            QTest::qWait(60);
        }
        QCOMPARE(s->at(), 32);
        QCOMPARE(s->findChildren<VideoSurface *>().size(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(s->current() && s->current()->ready() && s->current()->surface()->position() > 0.2, 8000);
        int playing = 0;
        for (auto *v : s->findChildren<VideoSurface *>())
            playing += v->playing();
        QCOMPARE(playing, 1);
        QVERIFY(s->items().size() > 37); // more came by itself
        // leaving stops it, coming back goes on
        w->page()->goSection(u"Home"_s);
        for (auto *v : s->findChildren<VideoSurface *>())
            QVERIFY(v->paused());
        w->page()->back();
        QTRY_VERIFY(!s->current()->surface()->paused());
    }
    void shortsCommentsBelongToTheShort()
    {
        auto *s = shorts();
        QVERIFY(s);
        QTRY_VERIFY(s->current() && s->current()->ready());
        auto *p = s->findChild<CommentsPanel *>();
        QTest::qWait(600);
        QCOMPARE(p->video().id, s->current()->video().id);
        s->step(1); // there and straight back
        s->step(-1);
        QTRY_VERIFY(s->current());
        QTest::qWait(600);
        QCOMPARE(p->video().id, s->current()->video().id);
    }
    void shortOpenedFromARow()
    {
        auto list = Sample::section(u"row"_s, 6);
        for (Video &v : list)
            v.shorts = true;
        auto *before = shorts();
        ShortsView::hand(list, 2);
        w->page()->goSection(u"Short:"_s + list[2].id);
        QTRY_VERIFY(shorts() && shorts() != before && shorts()->current());
        QTRY_COMPARE(shorts()->findChild<CommentsPanel *>()->video().id, shorts()->current()->video().id);
        w->page()->back();
        QTRY_VERIFY(shorts() == before);
    }
    void shortsSources()
    {
        const auto list = ShortsPool::parseFeed(QByteArray(
            "<feed xmlns:yt='http:/"
            "/www.youtube.com/xml/schemas/2015' xmlns:media='http:/"
            "/search.yahoo.com/mrss/'><title>Uploads</title> <entry><yt:videoId>MxRpi8BEN4Q</yt:videoId><yt:channelId>UCabc</yt:channelId><title>One &amp; "
            "only</title><author><name>Someone</name></author> "
            "<published>2026-11-24T17:00:10+00:00</published><media:group><media:title>x</media:title><media:community><media:statistics "
            "views='41291485'/></media:community></media:group></entry> "
            "<entry><yt:videoId>bad</yt:videoId><title>No</title><published>2026-11-24T17:00:10+00:00</published></entry></feed>"));
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].second.title, u"One & only"_s);
        QVERIFY(list[0].second.shorts && list[0].second.channel == "Someone"_L1 && list[0].second.views.startsWith(u"41M"_s));
        // the quality follows the size it is shown at
        const auto f = [](const char *id, int w, int h, const char *v, const char *a, double tbr) {
            return QJsonObject {{u"format_id"_s, QLatin1String(id)},
                                {u"protocol"_s, u"https"_s},
                                {u"url"_s, u"https://x.googlevideo.com/"_s + QLatin1String(id)},
                                {u"width"_s, w},
                                {u"height"_s, h},
                                {u"vcodec"_s, QLatin1String(v)},
                                {u"acodec"_s, QLatin1String(a)},
                                {u"tbr"_s, tbr},
                                {u"filesize"_s, 1000000}};
        };
        QJsonObject o {{u"id"_s, u"aaaaaaaaaa1"_s},
                       {u"formats"_s,
                        QJsonArray {f("399", 1080, 1920, "av01", "none", 2500), f("398", 720, 1280, "av01", "none", 1700),
                                    f("788", 608, 1080, "av01", "none", 780), f("140", 0, 0, "none", "mp4a", 128)}}};
        QVERIFY(StreamResolver::streams(o, -480).video.endsWith(u"788"_s));
        QVERIFY(StreamResolver::streams(o, -700).video.endsWith(u"398"_s));
        QVERIFY(StreamResolver::streams(o, -1080).video.endsWith(u"399"_s));
        // the same size in several codecs: the codec setting decides, never over a larger picture
        o[u"formats"_s] = QJsonArray {f("137", 1080, 1920, "avc1", "none", 4000), f("248", 1080, 1920, "vp9", "none", 2600),
                                      f("399", 1080, 1920, "av01", "none", 2500), f("160", 144, 256, "avc1", "none", 100),
                                      f("140", 0, 0, "none", "mp4a", 128)};
        Settings::Player::codec.set(u"h264"_s);
        QVERIFY(StreamResolver::streams(o, 1080).video.endsWith(u"137"_s));
        Settings::Player::codec.set(u"vp9"_s);
        QVERIFY(StreamResolver::streams(o, 1080).video.endsWith(u"248"_s));
        Settings::Player::codec.set(u"av1"_s);
        QVERIFY(StreamResolver::streams(o, 1080).video.endsWith(u"399"_s));
        Settings::Player::codec.set(u"h264"_s);
        QVERIFY(StreamResolver::streams(o, 144).video.endsWith(u"160"_s)); // only one codec at that size
        o[u"formats"_s] = QJsonArray {f("137", 1080, 1920, "avc1", "none", 4000), f("400", 1440, 2560, "av01", "none", 6000),
                                      f("140", 0, 0, "none", "mp4a", 128)};
        QVERIFY(StreamResolver::streams(o, 0).video.endsWith(u"400"_s)); // a larger picture wins over the preferred codec
        Settings::Player::codec.reset();
        // one without any sound plays too
        o[u"formats"_s] = QJsonArray {f("399", 1080, 1080, "av01", "none", 700)};
        const auto s = StreamResolver::streams(o, -480);
        QVERIFY(!s.address.isEmpty() && s.sound.isEmpty());
        // switching in the player
        auto *v = shorts();
        QVERIFY(v);
        const auto was = v->items().size();
        QVERIFY(was > 0);
        ShortsPool::setSource(ShortsPool::Recommended);
    }
    void shortsThatCannotPlay()
    {
        auto *s = shorts();
        QVERIFY(s);
        QTRY_VERIFY(s->current() && s->current()->ready());
        const QString next = s->items()[s->at() + 1].id, after = s->items()[s->at() + 2].id;
        const auto n = s->items().size();
        ShortCell *c = nullptr;
        for (auto *x : s->findChildren<ShortCell *>())
            if (x->index() == s->at() + 1)
                c = x;
        QVERIFY(c);
        Q_EMIT c->unplayable(); // the one ahead: never seen
        QTRY_COMPARE(s->items().size(), n - 1);
        QCOMPARE(s->items()[s->at() + 1].id, after);
        Q_EMIT s->current()->unplayable(); // the one on screen: the next takes its place
        QTRY_COMPARE(s->current()->video().id, after);
        QTRY_VERIFY_WITH_TIMEOUT(s->current()->ready() && !s->current()->surface()->paused(), 6000);
        QVERIFY(next != after);
    }
    void shortsEverySize()
    {
        auto *s = shorts();
        QVERIFY(s);
        for (const QSize &z : {QSize(380, 720), QSize(640, 600), QSize(1000, 700), QSize(1580, 960), QSize(900, 340)}) {
            w->resize(z);
            QTest::qWait(900);
            QVERIFY(s->rect().adjusted(-1, -1, 1, 1).contains(s->current()->geometry()));
            const double ratio = double(s->current()->height()) / s->current()->width();
            QVERIFY2(qAbs(ratio - 16.0 / 9) < 0.05 || z.width() < 560, qPrintable(QString::number(ratio)));
            for (auto *b : s->findChildren<QToolButton *>(Qt::FindDirectChildrenOnly))
                QVERIFY(!b->isVisible() || s->rect().contains(b->geometry()));
            shot(u"shorts%1"_s.arg(z.width()));
        }
        w->resize(1500, 920);
    }
    void longWordsStayInTheirCard()
    {
        // a title that is one long word ("SymphonySketchpad...") is broken inside it, not drawn over the next card
        QImage img(400, 120, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setPen(Qt::white);
        QFont f = w->font();
        f.setBold(true);
        const QRectF card(10, 10, 120, QFontMetrics(f).height() * 2);
        const int used = CardPainting::drawLines(&p, card, u"SymphonySketchpadDrawingOfSceneryForKids 4"_s, f, 2);
        p.end();
        QCOMPARE(used, 2);
        int inked = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                if (qAlpha(img.pixel(x, y)) > 40) {
                    QVERIFY2(x <= card.right() + 1, qPrintable(u"ink at %1,%2"_s.arg(x).arg(y)));
                    ++inked;
                }
        QVERIFY(inked > 200); // and it was drawn
    }
    void cardsThatCameWithTheirRow()
    {
        // Explore and Home build rows whose videos are there before the view: they must appear without any input
        auto *v = new VideoView(VideoView::Grid);
        auto *m = new VideoModel(v);
        m->setVideos(Sample::section(u"home"_s, 6));
        v->setModel(m);
        v->resize(900, 400);
        v->show();
        QTRY_COMPARE_WITH_TIMEOUT(v->appeared(m->index(0)), 1.0, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(v->appeared(m->index(5)), 1.0, 2000);
        delete v;
    }
    void shortsSideBySide()
    {
        Settings::Shorts::comments.reset();
        w->resize(1580, 960);
        w->newTab(); // a Shorts page of its own, whatever the tests before did with theirs
        w->page()->goSection(u"Shorts"_s);
        QTRY_VERIFY(shorts());
        auto *s = shorts();
        QTRY_VERIFY_WITH_TIMEOUT(s->current() && s->current()->ready(), 8000);
        QTRY_VERIFY(s->sideBySide()); // the compositor answers a resize in its own time (and fits it to the screen)
        QTest::qWait(600);
        const QRect video = s->current()->geometry(), grid = s->grid()->parentWidget()->geometry();
        QVERIFY2(video.left() < 60, qPrintable(QString::number(video.left()))); // the Short at the left
        // comments beside it (open by default), the grid at the right, nothing over anything
        auto *comments = s->findChild<CommentsPanel *>();
        QTRY_VERIFY(comments->isVisible());
        const QRect talk = comments->parentWidget()->geometry();
        QVERIFY(talk.left() > video.right() && grid.left() >= talk.right());
        QVERIFY(grid.right() <= s->width() && grid.width() > 200);
        // the grid holds the whole list, the Short being watched marked
        auto *g = s->grid();
        auto *model = g->videoModel();
        QCOMPARE(model->rowCount(), s->items().size());
        const auto marked = [&] {
            for (int r = 0; r < model->rowCount(); ++r)
                if (model->index(r).data(VideoModel::CurrentRole).toBool())
                    return r;
            return -1;
        };
        QCOMPARE(marked(), s->at());
        { // marked by its outline and pill alone: no list row's bar down the side of its words
            const QRect card = g->visualRect(model->index(s->at()));
            const QImage img = g->viewport()->grab().toImage();
            const qreal dpr = img.devicePixelRatio();
            const int y = card.bottom() - 20; // beside the title and views, under the outlined picture
            const QColor edge = img.pixelColor(QPoint(card.left() + 3, y) * dpr), inside = img.pixelColor(QPoint(card.left() + 6, y) * dpr);
            QVERIFY2(qAbs(edge.lightness() - inside.lightness()) < 12 && qAbs(edge.hue() - inside.hue()) < 20,
                     qPrintable(edge.name() + u" beside "_s + inside.name()));
        }
        shot(u"shorts_side"_s);
        // a left click on a card further on: straight there, nothing leaves the grid, the mark moves
        const int from = s->at(), rows = model->rowCount();
        const auto click = [&](int row) {
            g->scrollTo(model->index(row));
            QTest::qWait(100);
            const QPoint at = g->visualRect(model->index(row)).center();
            QTest::mousePress(g->viewport(), Qt::LeftButton, {}, at);
            QTest::mouseRelease(g->viewport(), Qt::LeftButton, {}, at);
        };
        click(from + 3);
        QCOMPARE(s->at(), from + 3);
        QCOMPARE(model->rowCount(), rows);
        QCOMPARE(marked(), from + 3);
        QVERIFY(w->page()->currentWidget()->findChild<ShortsView *>() == s); // no new page
        // and back to one already seen
        click(from + 1);
        QCOMPARE(s->at(), from + 1);
        s->step(1);
        QTRY_COMPARE(marked(), s->at());
        // ten Shorts on, the grid has kept the one being watched in sight
        QTest::qWait(5200); // the clicks above count as looking around in the grid
        for (int k = 0; k < 10; ++k) {
            s->step(1);
            QTest::qWait(120);
        }
        QTest::qWait(500);
        QVERIFY(g->viewport()->rect().contains(g->visualRect(model->index(s->at())).center()));
        shot(u"shorts_side_followed"_s);
        // more from the bottom: the button, and scrolling to the end
        const qsizetype had = s->items().size();
        auto *button = s->findChild<QToolButton *>();
        for (auto *b : s->grid()->parentWidget()->findChildren<QToolButton *>())
            button = b;
        QVERIFY(button && button->isVisible());
        button->click();
        QTRY_VERIFY(s->items().size() > had);
        QTRY_COMPARE(model->rowCount(), s->items().size());
        const qsizetype then = s->items().size();
        g->verticalScrollBar()->setValue(g->verticalScrollBar()->maximum());
        QTRY_VERIFY(s->items().size() > then);
        // closed comments give their room to the grid, and stay closed next time
        s->showComments(false);
        QTRY_VERIFY(!comments->isVisible());
        QTRY_VERIFY(s->grid()->parentWidget()->geometry().left() < grid.left() - 100);
        QVERIFY(!Settings::Shorts::comments.get());
        shot(u"shorts_side_closed"_s);
        // a medium window: no grid, the Short in the middle as before
        w->resize(1000, 800);
        QTest::qWait(600);
        QVERIFY(!s->grid()->parentWidget()->isVisible());
        QVERIFY(s->current()->geometry().left() > 100);
        Settings::Shorts::comments.reset();
        w->resize(1500, 920);
    }
    void shelfScrolls()
    {
        Shelf s(u"Row"_s, VideoView::Grid);
        s.resize(700, 300);
        QList<Video> list;
        for (int i = 0; i < 20; ++i)
            list << Sample::section(u"shelf"_s, 20)[i];
        s.setVideos(list);
        s.show();
        QTRY_VERIFY(s.view()->horizontalScrollBar()->maximum() > 500);
        QCOMPARE(s.view()->verticalScrollBar()->maximum(), 0);
        s.view()->slide(1);
        QTRY_VERIFY(s.view()->horizontalScrollBar()->value() > 300);
        QTRY_VERIFY(!FrameClock::self().running(s.view()->horizontalScrollBar()));
        // up and down goes to the page, not into the row
        QWheelEvent e(QPointF(100, 100), s.view()->viewport()->mapToGlobal(QPointF(100, 100)), {}, {0, -120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                      false);
        QCoreApplication::sendEvent(s.view()->viewport(), &e);
        QVERIFY(!e.isAccepted());
    }
    void peopleAreCompact()
    {
        VideoView v(VideoView::People);
        auto *m = new VideoModel(&v);
        QList<Video> list;
        for (int i = 0; i < 8; ++i) {
            Video c;
            c.kind = Video::Channel;
            c.title = u"Channel %1"_s.arg(i);
            c.channelId = u"UC%1"_s.arg(i);
            list << c;
        }
        m->setVideos(list);
        v.setModel(m);
        v.resize(1400, 400);
        v.setFitContents(true);
        v.show();
        QTest::qWait(60);
        QVERIFY2(v.gridSize().width() < 190, qPrintable(QString::number(v.gridSize().width()))); // was 285
        QVERIFY(v.gridSize().height() < 200);
        QCOMPARE(v.visualRect(m->index(7, 0)).top(), v.visualRect(m->index(0, 0)).top()); // all in one row
    }
    void session()
    {
        Video v = vid(u"dQw4w9WgXcQ"_s, u"Someone"_s);
        const QJsonObject o {{u"tabs"_s,
                              QJsonArray {QJsonObject {{u"section"_s, u"Explore"_s}}, QJsonObject {{u"id"_s, v.id}, {u"title"_s, v.title}, {u"at"_s, 42}},
                                          QJsonObject {{u"section"_s, u"History"_s}, {u"current"_s, true}}}}};
        MainWindow x(qEnvironmentVariable("GLASSTUBE_CLIP"), true);
        x.show();
        QVERIFY(QTest::qWaitForWindowExposed(&x));
        x.restore(o);
        QTRY_COMPARE(x.tabs()->count(), 3); // without the Home tab it began with
        QCOMPARE(x.page()->place().section, u"History"_s);
        QVERIFY(x.pageAt(1)->asleep()); // nothing loads until it is looked at
        QCOMPARE(x.pageAt(1)->title(), v.title);
        const QJsonObject again = x.session();
        QCOMPARE(again["tabs"_L1].toArray().size(), 3);
        QCOMPARE(again["tabs"_L1].toArray()[1].toObject()["at"_L1].toDouble(), 42.0);
        QVERIFY(again["tabs"_L1].toArray()[2].toObject()["current"_L1].toBool());
    }
    void watchButtons()
    {
        // The buttons under the video: a screenshot to look at, with one of each state on.
        const Video v = Sample::section(u"Home"_s)[0];
        w->openVideo(v, false);
        QTest::qWait(300);
        w->watch()->overlay()->wake();
        w->watch()->surface()->setPaused(true);
        w->watch()->findChild<QPushButton *>(QString(), Qt::FindDirectChildrenOnly); // the page is up
        QTest::qWait(120);
        shot(u"watch-buttons"_s);
    }
    void settingsAndOthers()
    {
        w->page()->goSection(u"Comments"_s);
        QTest::qWait(200);
        shot(u"Comments"_s);
        SettingsDialog::openFor(w); // Configure GlassTube is a dialog now, not a page
        QTest::qWait(200);
        shot(u"Settings"_s);
        for (QDialog *d : w->findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly))
            d->reject();
    }
};

int main(int argc, char **argv)
{
    VideoSurface::useDesktopGL();
    QApplication app(argc, argv);
    Engine::setSampleMode(true);
    FeaturesTest t;
    return QTest::qExec(&t, argc, argv);
}
#include "features_test.moc"
