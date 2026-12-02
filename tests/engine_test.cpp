// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

// Talks to YouTube through the real engine, signed out. Needs network and a (nested) compositor.
#include "app/MainWindow.h"
#include "app/TabPage.h"
#include "cards/Shelf.h"
#include "cards/VideoDelegate.h"
#include "cards/VideoModel.h"
#include "cards/VideoView.h"
#include "comments/CommentArchive.h"
#include "comments/CommentItem.h"
#include "comments/CommentsPanel.h"
#include "downloads/DownloadDialog.h"
#include "folders/PlaylistFolder.h"
#include "folders/VideoFolder.h"
#include "library/Library.h"
#include "media/Screenshot.h"
#include "media/Thumbnails.h"
#include "media/VideoSurface.h"
#include "pages/ChannelVideos.h"
#include "player/PlayerOverlay.h"
#include "player/SeekBar.h"
#include "shorts/ShortsPool.h"
#include "shorts/ShortsView.h"
#include "transcripts/TranscriptPanel.h"
#include "transcripts/Transcripts.h"
#include "watch/ChatPanel.h"
#include "watch/WatchPage.h"
#include "widgets/ChannelHeader.h"
#include "widgets/ChipBar.h"
#include "widgets/Links.h"
#include "widgets/RichText.h"
#include "youtube/Engine.h"
#include "youtube/StreamResolver.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QToolButton>

#include <clocale>
using namespace Qt::StringLiterals;

class EngineTest : public QObject
{
    Q_OBJECT
    MainWindow *w = nullptr;
    QTemporaryDir dir;
    QString shots = qEnvironmentVariable("GLASSTUBE_SHOTS");
    int cards() const
    {
        int n = 0;
        for (auto *v : w->page()->currentWidget()->findChildren<VideoView *>())
            if (v->model())
                n += v->model()->rowCount();
        return n;
    }
    void shot(const QString &name)
    {
        if (shots.isEmpty())
            return;
        QTest::qWait(2500); // pictures
        w->grab().save(shots + u"/e_"_s + name + u".png"_s);
    }

private Q_SLOTS:
    void initTestCase()
    {
        std::setlocale(LC_NUMERIC, "C");
        w = new MainWindow({}, true);
        w->resize(1280, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowActive(w));
        QTRY_VERIFY_WITH_TIMEOUT(Engine::self().known(), 10000);
        QVERIFY(!Engine::self().signedIn());
    }
    void seekTimes() // run alone, with GLASSTUBE_SEEKS
    {
        if (!qEnvironmentVariableIsSet("GLASSTUBE_SEEKS"))
            QSKIP("set GLASSTUBE_SEEKS");
        QTest::qWait(3000);
        for (const char *id : {"9bZkp7q19f0", "aqz-KE-bpKQ"}) {
            w->openLink(u"https://youtu.be/"_s + QString::fromLatin1(id), false);
            auto *s = w->watch()->surface();
            QElapsedTimer opened;
            opened.start();
            QTRY_VERIFY_WITH_TIMEOUT(s->position() > 1, 40000);
            qInfo("%s at %.1f s after %lld ms, loading %d", id, s->position(), opened.elapsed(), int(s->loading()));
            QTRY_VERIFY_WITH_TIMEOUT(Trace::last("picture") > 0 && !s->loading(), 20000);
            qInfo("%s start: resolved %.0f ms, picture %.0f ms", id, Trace::last("resolved"), Trace::last("picture"));
            QStringList out;
            for (double f : {0.5, 0.85, 0.25, 0.7, 0.4, 0.95, 0.501}) {
                if (qEnvironmentVariableIntValue("GLASSTUBE_SEEKS") > 1) { // as with a pointer resting on the bar
                    s->prepareSeek(s->duration() * f);
                    QTest::qWait(600);
                }
                QSignalSpy spy(s, &VideoSurface::restarted);
                QElapsedTimer t;
                t.start();
                s->seek(s->duration() * f);
                QVERIFY(spy.wait(20000));
                out << QString::number(t.elapsed());
                QTest::qWait(500);
            }
            qInfo("%s seeks ms: %s", id, qPrintable(out.join(u" "_s)));
        }
    }
    void firstVideo() // in a fresh process; run alone
    {
        if (!qEnvironmentVariableIsSet("GLASSTUBE_FIRST"))
            QSKIP("set GLASSTUBE_FIRST to the milliseconds to wait first");
        QTest::qWait(qEnvironmentVariableIntValue("GLASSTUBE_FIRST"));
        w->openLink(u"https://youtu.be/9bZkp7q19f0"_s, false);
        QTRY_VERIFY_WITH_TIMEOUT(Trace::last("picture") > 0, 40000);
        qInfo("first video: resolved %.0f ms, picture %.0f ms", Trace::last("resolved"), Trace::last("picture"));
    }
    void animatedCaptions() // the video the person named
    {
        w->openLink(u"https://www.youtube.com/watch?v=8Oos6D4_Bjo"_s, false);
        auto *p = w->watch();
        QTRY_VERIFY_WITH_TIMEOUT(!p->surface()->loading() && p->surface()->position() > 0.3 && p->surface()->hasSubtitles(), 40000);
        p->surface()->setSubtitles(true);
        QTRY_VERIFY_WITH_TIMEOUT(!p->overlay()->captions().timed().empty(), 20000);
        QVERIFY(p->overlay()->captions().timed().styled());
        QVERIFY(p->overlay()->captions().asYouTube());
        QSet<int> keys;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 4000) {
            keys.insert(p->overlay()->captions().key(p->surface()->position()));
            QTest::qWait(20);
        }
        qInfo("%lld caption pictures in 4 s", qint64(keys.size()));
        QVERIFY(keys.size() >= 12);
        shot(u"animated"_s);
        p->surface()->setSubtitles(false);
    }
    void mix()
    {
        Video v;
        v.id = u"gYrjTLVfJyM"_s;
        v.listId = u"RDgYrjTLVfJyM"_s;
        v.title = u"Mix"_s;
        w->openVideo(v, false);
        QTRY_VERIFY_WITH_TIMEOUT(Library::self().queue().size() > 10, 20000);
        QVERIFY(!Library::self().listTitle().isEmpty());
        QCOMPARE(Library::self().queueAt(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(w->watch()->surface()->position() > 0.5, 30000);
        const QString second = Library::self().queue()[1].id;
        w->watch()->playNext();
        QTRY_COMPARE(w->watch()->video().id, second);
        QCOMPARE(Library::self().queueAt(), 1);
        QTest::qWait(4000); // its details arrive: still the same queue, still at its place
        QCOMPARE(Library::self().queueAt(), 1);
        QVERIFY(Library::self().queue().size() > 10);
        shot(u"mix"_s);
        Library::self().clearQueue();
    }
    void shortsAreReady() // after the app has been open for a little while
    {
        ShortsPool::setSource(ShortsPool::Recommended);
        ShortsPool::self().warm();
        QTRY_VERIFY_WITH_TIMEOUT(ShortsPool::self().count() >= 4, 20000);
        QTest::qWait(8000);
        QElapsedTimer t;
        t.start();
        w->page()->goSection(u"Shorts"_s);
        auto *s = w->page()->currentWidget()->findChild<ShortsView *>();
        QVERIFY(s && s->items().size() >= 4);
        while (t.elapsed() < 20000 && !(s->current() && s->current()->ready() && s->current()->surface()->position() > 0.03))
            QTest::qWait(4);
        qInfo("first Short playing after %lld ms", t.elapsed());
        QVERIFY(t.elapsed() < 20000);
        QTest::qWait(3000);
        // the newest of some channels
        QList<Video> found;
        int next = -2;
        const QSet<QString> mine {u"UCX6OQ3DkcsbYNE6H8uQQuVA"_s, u"UC-lHJZR3Gqxm24_Vd_AJ5Yw"_s};
        QString said;
        ShortsPool::self().subscriptions(
            0, this, [&](const QList<Video> &l) { found += l; },
            [&](int n, const QString &e) {
                next = n;
                said = e;
            });
        QTRY_VERIFY(next != -2);
        QVERIFY(found.isEmpty() && said.contains(u"Sign in"_s)); // signed out: nothing instead of something else
        next = -2;
        ShortsPool::self().setChannels(mine.values());
        t.restart();
        ShortsPool::self().subscriptions(0, this, [&](const QList<Video> &l) { found += l; }, [&](int n, const QString &) { next = n; });
        QTRY_VERIFY_WITH_TIMEOUT(next != -2, 20000);
        qInfo("%d Shorts of %d channels in %lld ms", int(found.size()), 2, t.elapsed());
        QVERIFY(found.size() >= 6);
        for (const Video &v : std::as_const(found))
            QVERIFY(v.shorts && mine.contains(v.channelId));
        auto *chips = s->findChild<ChipBar *>();
        QVERIFY(chips);
        Q_EMIT chips->picked(u"Subscriptions"_s);
        QTRY_VERIFY_WITH_TIMEOUT(s->items().size() >= 6 && s->current() && s->current()->ready(), 30000);
        QVERIFY(std::any_of(found.begin(), found.end(), [&](const Video &v) { return v.id == s->items()[0].id; })); // one that cannot play is left out
        QTest::qWait(1500);
        for (const Video &v : s->items())
            QVERIFY2(mine.contains(v.channelId), qPrintable(v.channel)); // only those
        for (int k = 0; k < 30 && s->at() + 1 < s->items().size(); ++k) { // to the end, and no further
            s->step(1);
            QTest::qWait(60);
        }
        QTest::qWait(2500);
        for (const Video &v : s->items())
            QVERIFY2(mine.contains(v.channelId), qPrintable(v.channel));
        shot(u"shorts-subscriptions"_s);
        Q_EMIT chips->picked(u"For you"_s);
        QTRY_VERIFY_WITH_TIMEOUT(!s->items().isEmpty() && s->current() && s->current()->ready(), 40000);
        w->page()->goSection(u"Explore"_s);
        w->page()->forgetSections();
    }
    void shortsForReal()
    {
        QElapsedTimer t;
        t.start();
        w->page()->goSection(u"Shorts"_s);
        auto *s = w->page()->currentWidget()->findChild<ShortsView *>();
        QVERIFY(s);
        QTRY_VERIFY_WITH_TIMEOUT(s->items().size() > 0, 20000);
        const auto first = t.elapsed();
        QTRY_VERIFY_WITH_TIMEOUT(s->current() && s->current()->ready(), 30000);
        qInfo("first Short known after %lld ms, playing after %lld ms", first, t.elapsed());
        QTest::qWait(9000); // as if watching it
        QList<qint64> flicks;
        for (int k = 0; k < 8; ++k) { // 3 s each, like someone looking for something
            t.restart();
            s->step(1);
            while (t.elapsed() < 20000 && !(s->current() && s->current()->ready() && s->current()->surface()->position() > 0.03))
                QTest::qWait(4);
            QVERIFY(s->current() && s->current()->ready() && s->current()->surface()->position() > 0.03);
            flicks << t.elapsed();
            QTest::qWait(3000);
        }
        for (int k = 0; k < 4; ++k) { // in a hurry
            t.restart();
            s->step(1);
            while (t.elapsed() < 20000 && !(s->current() && s->current()->ready() && s->current()->surface()->position() > 0.03))
                QTest::qWait(4);
            flicks << t.elapsed();
            QTest::qWait(700);
        }
        QString all;
        for (qint64 f : std::as_const(flicks))
            all += QString::number(f) + ' '_L1;
        qInfo("flick to a moving picture (8 calm, 4 hurried): %s ms", qPrintable(all));
        shot(u"shorts-real"_s);
        s->showComments(true);
        QTest::qWait(3000);
        shot(u"shorts-real2"_s);
        s->showComments(false);
    }
    void shortFromElsewhere() // its list is there before the page is on screen
    {
        Video v;
        v.id = u"8Oos6D4_Bjo"_s;
        v.title = u"A Short from a row"_s;
        v.shorts = true;
        ShortsView::hand({v}, 0);
        w->page()->goSection(u"Short:"_s + v.id);
        ShortsView *s = nullptr;
        QTRY_VERIFY((s = w->page()->currentWidget()->findChild<ShortsView *>()) && s->current());
        s->showComments(true);
        auto *p = s->findChild<CommentsPanel *>();
        QCOMPARE(p->video().id, v.id);
        QTRY_VERIFY_WITH_TIMEOUT(p->loaded() > 5, 25000);
        const int once = p->loaded();
        p->setLive(u"again"_s); // a late or second answer must not crash or empty it
        QTest::qWait(1500);
        QVERIFY(p->loaded() >= once);
        s->showComments(false);
    }
    void commentsWithoutOpening()
    {
        auto &a = CommentArchive::self();
        Video v;
        v.id = v.title = u"dQw4w9WgXcQ"_s;
        CommentArchive::Options o;
        o.to = 50;
        o.repliesEach = 3;
        QElapsedTimer t;
        t.start();
        a.fetch(v, o);
        QTRY_VERIFY_WITH_TIMEOUT(!a.fetching(v.id), 90000);
        const auto *c = a.find(v.id);
        QVERIFY(c);
        qInfo("%d comments and %d replies of '%s' in %.1f s", int(c->list.size()), c->total() - int(c->list.size()), qPrintable(c->video.title),
              t.elapsed() / 1000.0);
        QCOMPARE(c->list.size(), 50);
        QVERIFY(c->total() > 50 && c->video.title.contains(u"Never Gonna"_s));
        for (const Comment &x : c->list)
            QVERIFY(x.replies.size() <= 3 && !x.text.isEmpty() && !x.author.isEmpty());
        o.to = 0;
        a.fetch(v, o); // the whole section, stopped early: what has come is kept
        QTest::qWait(6000);
        a.stop();
        QVERIFY(!a.fetching(v.id) && a.find(v.id)->list.size() > 0 && !a.find(v.id)->whole);
        a.remove(v.id);
    }
    void transcriptWithoutOpening()
    {
        auto &t = Transcripts::self();
        QCOMPARE(t.fetchLinks(u"https://youtu.be/dQw4w9WgXcQ"_s), 1);
        QTRY_COMPARE_WITH_TIMEOUT(t.work().left, 0, 40000);
        const auto *k = t.find(t.anyKey(u"dQw4w9WgXcQ"_s));
        QVERIFY(k);
        qInfo("kept: %s, %s, %s, %d lines", qPrintable(k->video.title), qPrintable(k->video.channel), qPrintable(k->languageName), int(k->cues.size()));
        QVERIFY(k->cues.size() > 20 && k->video.title.contains(u"Never Gonna"_s));
        t.remove(k->key());
        QCOMPARE(t.fetchLinks(u"https://www.youtube.com/playlist?list=PLFgquLnL59alCl_2TQvOiD5Vgm1hCaGSI"_s), 1);
        QVERIFY(t.work().left > 0);
        t.stopFetching();
        QCOMPARE(t.work().left, 0);
    }
    void picturesArrive() // how long a page of cards takes to look finished
    {
        QDir(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/glasstube/images"_s).removeRecursively();
        w->resize(1580, 960);
        w->page()->goSection(u"Search:mountain bike trails"_s);
        QElapsedTimer t, gap;
        QTRY_VERIFY_WITH_TIMEOUT(cards() > 15, 20000);
        auto *model = w->page()->currentWidget()->findChild<VideoView *>()->model();
        QList<Video> list = static_cast<VideoModel *>(model)->videos().mid(0, 40);
        list.removeIf([](const Video &v) { return v.kind != Video::Video_ || v.shorts; });
        VideoView grid(VideoView::Grid);
        auto *m = new VideoModel(&grid);
        grid.setModel(m);
        grid.resize(1400, 1400);
        grid.show();
        QVERIFY(QTest::qWaitForWindowExposed(&grid));
        m->setVideos(list);
        t.start();
        gap.start();
        qint64 worst = 0;
        const auto left = [&] {
            int n = 0;
            for (int i = 0; i < m->rowCount(); ++i) {
                const QRect r = grid.visualRect(m->index(i, 0));
                if (grid.viewport()->rect().intersects(r))
                    n += Thumbnails::isPlaceholder(
                        Thumbnails::self().get(list[i], VideoDelegate::thumbRect(VideoView::Grid, r).size(), grid.devicePixelRatioF()));
            }
            return n;
        };
        QTest::qWait(60);
        gap.restart();
        while (left() > 0 && t.elapsed() < 30000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 4);
            QThread::msleep(2);
            worst = qMax(worst, gap.restart());
        }
        qInfo("every picture after %lld ms, longest hitch %lld ms", t.elapsed(), worst);
        QVERIFY(left() == 0);
        gap.restart(); // painting it all again
        for (int k = 0; k < 10; ++k)
            grid.grab();
        qInfo("painting it: %.1f ms", gap.elapsed() / 10.0);
    }
    void homeRows() // signed out
    {
        w->page()->goSection(u"Home"_s);
        QTRY_VERIFY_WITH_TIMEOUT(
            [this] {
                int shorts = 0;
                for (auto *s : w->page()->currentWidget()->findChildren<Shelf *>())
                    shorts += s->isVisible() && s->view()->layout() == VideoView::Portrait && s->count() > 3;
                return shorts == 1;
            }(),
            30000);
        QTest::qWait(3000);
        shot(u"home-rows"_s);
    }
    void gpuDecoding()
    {
        for (const char *id : {"aqz-KE-bpKQ", "8Oos6D4_Bjo"}) {
            w->openLink(u"https://youtu.be/"_s + QString::fromLatin1(id), false);
            auto *s = w->watch()->surface();
            QTRY_VERIFY_WITH_TIMEOUT(!s->loading() && s->position() > 0.5, 40000);
            QTest::qWait(1500);
            qInfo("%s: %s, decoder: %s, dropped %s + %s", id, qPrintable(s->videoFacts()), qPrintable(s->gpuDecoder()),
                  qPrintable(s->property("decoder-frame-drop-count")), qPrintable(s->property("frame-drop-count")));
            QVERIFY(!s->gpuDecoder().isEmpty());
        }
    }
    void home()
    {
        auto find = [this] {
            for (auto *b : w->page()->currentWidget()->findChildren<QPushButton *>())
                if (b->isVisible())
                    return b;
            return (QPushButton *)nullptr;
        };
        QTRY_VERIFY_WITH_TIMEOUT(find() || cards() > 0, 15000); // sign-in prompt, or videos
        shot(u"home"_s);
    }
    void explore()
    {
        w->page()->goSection(u"Explore"_s);
        QTRY_VERIFY_WITH_TIMEOUT(cards() > 15, 20000);
        shot(u"explore"_s);
    }
    void signedOutPages()
    {
        w->page()->goSection(u"Subscriptions"_s);
        QTRY_VERIFY_WITH_TIMEOUT([this] {
            for (auto *label : w->page()->currentWidget()->findChildren<QLabel *>())
                if (label->isVisible() && label->text() == u"No subscriptions yet"_s)
                    return true;
            return false;
        }(), 5000);
        for (const char *s : {"Channels", "Notifications"}) {
            w->page()->goSection(QString::fromLatin1(s));
            QTest::qWait(400);
            bool ask = false;
            for (auto *b : w->page()->currentWidget()->findChildren<QPushButton *>())
                ask |= b->isVisible() && b->text().startsWith(u"Sign In"_s);
            QVERIFY2(ask, s);
        }
        for (const char *s : {"Playlists", "History", "Queue", "Downloads"}) { // local ones still work
            w->page()->goSection(QString::fromLatin1(s));
            QTest::qWait(100);
        }
    }
    void search()
    {
        w->page()->goSection(u"Search:big buck bunny"_s);
        QTRY_VERIFY_WITH_TIMEOUT(cards() >= 10, 20000);
        shot(u"search"_s);
        for (auto *b : w->page()->currentWidget()->findChildren<QScrollBar *>()) // continues while scrolling
            b->setValue(b->maximum());
        QTRY_VERIFY_WITH_TIMEOUT(cards() >= 30, 20000);
    }
    void channel()
    {
        w->page()->goSection(u"Channel:UCSMOQeBJ2RAnuFungnQOxLg|Blender"_s);
        QTRY_VERIFY_WITH_TIMEOUT(cards() > 40, 20000);
        auto *h = w->page()->currentWidget()->findChild<ChannelHeader *>();
        QVERIFY(h);
        QTRY_VERIFY_WITH_TIMEOUT(!h->info().banners.isEmpty(), 15000);
        const ChannelInfo c = h->info();
        QCOMPARE(c.name, u"Blender"_s);
        QCOMPARE(c.handle, u"@BlenderOfficial"_s);
        QVERIFY(c.verified && c.subscribers.contains(u"subscribers"_s) && !c.videos.isEmpty() && c.banner(1200).contains(u"w1707"_s));
        shot(u"channel"_s);
        // folds while scrolling, and opens again at the top
        auto *page = w->page()->currentWidget();
        const int full = h->height();
        QScrollBar *bar = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] { // its rows come one by one
                for (auto *a : page->findChildren<QScrollArea *>())
                    if (a->isVisible() && a->verticalScrollBar()->maximum() > 800)
                        bar = a->verticalScrollBar();
                return bar != nullptr;
            }(),
            15000);
        bar->setValue(500);
        QTRY_VERIFY(h->compact() && h->height() < full / 2);
        shot(u"channel-folded"_s);
        bar->setValue(0);
        QTRY_VERIFY(!h->compact() && h->height() == full);
        auto *chips = page->findChild<ChipBar *>();
        for (const char *tab : {"Videos", "Shorts", "Live", "Playlists"}) {
            chips->pick(QString::fromLatin1(tab));
            Q_EMIT chips->picked(QString::fromLatin1(tab));
            VideoView *view = nullptr;
            QTRY_VERIFY2_WITH_TIMEOUT(
                [&] {
                    for (auto *v : page->findChildren<VideoView *>())
                        if (v->isVisible() && v->model() && v->model()->rowCount() > 5)
                            view = v;
                    return view && view->model()->rowCount() > 5;
                }(),
                tab, 20000);
            const Video v = view->model()->index(0, 0).data(VideoModel::VideoRole).value<Video>();
            QCOMPARE(v.kind, qstrcmp(tab, "Playlists") == 0 ? Video::List : Video::Video_);
            QCOMPARE(v.shorts, qstrcmp(tab, "Shorts") == 0);
            shot(u"channel-"_s + QLatin1String(tab));
        }
        // sorted by age: the whole list, the oldest first
        chips->pick(u"Videos"_s);
        Q_EMIT chips->picked(u"Videos"_s);
        QComboBox *sort = nullptr;
        for (auto *c : page->findChildren<QComboBox *>())
            if (c->isVisible() && c->count() == 6)
                sort = c;
        QVERIFY(sort);
        QElapsedTimer took;
        took.start();
        sort->setCurrentIndex(2);
        ChannelVideos *all = nullptr;
        bool reading = true;
        int known = 0;
        QTRY_VERIFY((all = page->findChild<ChannelVideos *>()) && all->isVisible());
        connect(all, &ChannelVideos::counted, this, [&](int, int k, bool r) {
            known = k;
            reading = r;
        });
        QTRY_VERIFY_WITH_TIMEOUT(!reading, 60000);
        qInfo("%d videos read in %.1f s; the oldest: %s (%s)", known, took.elapsed() / 1000.0, qPrintable(all->videos()[0].title),
              qPrintable(all->videos()[0].age));
        QVERIFY(known > 1000 && all->videos()[0].age.contains(u"1"_s) && all->videos()[0].age.contains(u"year"_s));
        shot(u"channel-oldest"_s);
        sort->setCurrentIndex(3);
        QVERIFY(all->videos()[0].seconds >= all->videos()[1].seconds && all->videos()[0].seconds > 3600);
        sort->setCurrentIndex(0);
        // search inside, as one types
        QLineEdit *search = nullptr;
        for (auto *l : page->findChildren<QLineEdit *>())
            if (l->isVisible() && l->placeholderText().contains(u"this channel"_s))
                search = l;
        QVERIFY(search);
        search->setFocus();
        QTest::keyClicks(search, u"donut"_s);
        ChannelVideos *found = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                for (auto *c : page->findChildren<ChannelVideos *>())
                    if (c->isVisible() && c != all && !c->videos().isEmpty())
                        found = c;
                return found != nullptr;
            }(),
            20000);
        qInfo("%d found for donut: %s", int(found->videos().size()), qPrintable(found->videos()[0].title));
        shot(u"channel-search"_s);
        search->clear();
        QTRY_VERIFY(!found->isVisible()); // back where one was
        chips->pick(u"About"_s);
        Q_EMIT chips->picked(u"About"_s);
        bool joined = false;
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                for (auto *l : page->findChildren<QLabel *>())
                    joined |= l->isVisible() && l->text().contains(u"Joined"_s);
                return joined;
            }(),
            15000);
        shot(u"channel-about"_s);
    }
    void watch()
    {
        QVERIFY(w->openLink(u"https://youtu.be/dQw4w9WgXcQ"_s, false));
        auto *p = w->watch();
        QTRY_VERIFY_WITH_TIMEOUT(p->related().size() > 5, 20000);
        QVERIFY(!p->video().channelId.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(p->comments()->loaded() > 5, 20000);
        QTRY_VERIFY_WITH_TIMEOUT(p->surface()->position() > 1, 40000);
        shot(u"watch"_s);
        p->showComments(true);
        CommentItem *item = nullptr;
        for (auto *i : p->comments()->items())
            if (!item && i->repliesToggle()->isVisibleTo(i))
                item = i;
        QVERIFY(item);
        item->repliesToggle()->click();
        QTRY_VERIFY_WITH_TIMEOUT(!item->findChildren<CommentItem *>().isEmpty(), 20000);
        item->replyButton()->click(); // signed out: asks instead of opening the box
        QVERIFY(!item->composer()->isVisibleTo(item));
        shot(u"comments"_s);
        auto *seek = p->overlay()->findChild<SeekBar *>();
        const QPointF at(seek->width() * 0.5, seek->height() / 2.0);
        QMouseEvent move(QEvent::MouseMove, at, seek->mapToGlobal(at), Qt::NoButton, Qt::NoButton, {});
        QCoreApplication::sendEvent(seek, &move);
        QTest::qWait(3000);
        p->overlay()->wake();
        QCoreApplication::sendEvent(seek, &move);
        shot(u"seek"_s);
        const QString first = p->video().id;
        p->playNext();
        QTRY_VERIFY(w->watch()->video().id != first);
        QTRY_VERIFY_WITH_TIMEOUT(w->watch()->surface()->position() > 1, 40000);
    }
    void replayLineAndBestScreenshot()
    {
        w->resize(1300, 860);
        w->openLink(u"https://youtu.be/aqz-KE-bpKQ?t=30"_s, false);
        auto *s = w->watch()->surface();
        QTRY_VERIFY_WITH_TIMEOUT(s->position() >= 30 && !s->loading() && !s->videoSize().isEmpty(), 40000);
        QTRY_VERIFY_WITH_TIMEOUT(!w->watch()->info().heat.isEmpty(), 20000);
        qInfo("replay data: %d points, playing %dx%d", int(w->watch()->info().heat.size()), s->videoSize().width(), s->videoSize().height());
        auto *o = w->watch()->overlay();
        o->wake();
        QTest::qWait(300);
        w->grab();
        QVERIFY(!o->heatLine().isEmpty());
        shot(u"heat"_s);
        QTemporaryDir dir;
        Screenshot::setFolder(dir.path());
        Screenshot::setBest(true);
        s->setPaused(true);
        QTest::qWait(300);
        const QSize playing = s->videoSize();
        QElapsedTimer t;
        t.start();
        o->takeScreenshot();
        const auto files = [&] { return QDir(dir.path()).entryList({u"*.png"_s}, QDir::Files); };
        QTRY_COMPARE_WITH_TIMEOUT(files().size(), 1, 8000);
        const qint64 first = t.elapsed();
        // then the same moment from the best stream takes its place
        QTRY_VERIFY_WITH_TIMEOUT(QImageReader(dir.filePath(files().value(0))).size().height() > playing.height(), 120000);
        QCOMPARE(files().size(), 1);
        qInfo("screenshot: %dx%d after %lld ms, then %dx%d after %lld ms (%s)", playing.width(), playing.height(), first,
              QImageReader(dir.filePath(files().first())).size().width(), QImageReader(dir.filePath(files().first())).size().height(), t.elapsed(),
              qPrintable(files().first()));
        s->setPaused(false);
    }
    void resolverOnceAndFast()
    {
        auto &r = StreamResolver::self();
        const QString id = u"jNQXAC9IVRw"_s; // not seen yet
        r.forget(id);
        const int before = r.lookups(id);
        w->openLink(u"https://youtu.be/%1?t=5"_s.arg(id), false);
        QTRY_VERIFY_WITH_TIMEOUT(w->watch()->surface()->position() >= 5 && !w->watch()->surface()->loading(), 30000);
        QCOMPARE(r.lookups(id) - before, 1); // one lookup for details and playback
        QVERIFY(w->watch()->surface()->source().startsWith(u"gt://"_s));
        qInfo("cold: resolved %.0f ms, picture %.0f ms", Trace::last("resolved"), Trace::last("picture"));
        // worked ahead
        const QString next = u"9bZkp7q19f0"_s;
        r.prefetch(next);
        QTRY_VERIFY_WITH_TIMEOUT(r.has(next), 30000);
        w->openLink(u"https://youtu.be/"_s + next, false);
        QCOMPARE(r.lookups(next), 1);
        QTRY_VERIFY_WITH_TIMEOUT(Trace::last("picture") > 0, 20000);
        qInfo("prepared: resolved %.0f ms, picture %.0f ms", Trace::last("resolved"), Trace::last("picture"));
        // asked for while still being prepared
        const QString third = u"kJQP7kiw5Fk"_s;
        r.prefetch(third);
        QTest::qWait(700);
        w->openLink(u"https://youtu.be/"_s + third, false);
        QTRY_VERIFY_WITH_TIMEOUT(Trace::last("picture") > 0, 20000);
        qInfo("half prepared: picture %.0f ms", Trace::last("picture"));
        QCOMPARE(r.lookups(third), 1);
        w->watch()->surface()->setSubtitles(true); // real subtitles
        QTRY_VERIFY_WITH_TIMEOUT(w->watch()->surface()->hasSubtitles(), 10000);
    }
    void links()
    {
        Link l = Link::fromUrl(u"https://www.youtube.com/@BlenderOfficial"_s);
        Links::self().open(l, false);
        QTRY_VERIFY_WITH_TIMEOUT(w->page()->place().section.startsWith(u"Channel:UCSMOQeBJ2RAnuFungnQOxLg"_s), 15000);
        Links::self().open(Link::fromUrl(u"https://www.youtube.com/playlist?list=PLa1F2ddGya_-UvuAqHAksYnB0qL9yWDO6"_s), false);
        auto *f = PlaylistFolder::in(w->page()); // over the page, which stays
        QVERIFY(f && w->page()->place().section.startsWith(u"Channel:UCSMOQeBJ2RAnuFungnQOxLg"_s));
        QTRY_VERIFY_WITH_TIMEOUT(f->model()->rowCount() > 10, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(f->title() != u"Playlist"_s, 8000);
        shot(u"folder"_s);
        f->close(false);
    }
    void transcriptAndCommentsOverThePage()
    {
        w->page()->goSection(u"Explore"_s);
        QTRY_VERIFY_WITH_TIMEOUT(cards() > 5, 20000);
        auto *page = w->page()->currentWidget();
        Video v;
        v.id = u"dQw4w9WgXcQ"_s;
        v.title = u"A card"_s;
        QElapsedTimer t;
        t.start();
        auto *f = VideoFolder::open(page, v, VideoFolder::Transcript);
        QVERIFY(f);
        QTRY_VERIFY_WITH_TIMEOUT(f->transcript()->list()->count() > 20, 40000);
        const auto words = t.restart();
        shot(u"over-transcript"_s);
        t.restart();
        f->show(VideoFolder::Comments);
        QTRY_VERIFY_WITH_TIMEOUT(f->comments()->loaded() > 5, 30000);
        qInfo("transcript after %lld ms, comments after %lld ms", words, t.elapsed());
        shot(u"over-comments"_s);
        QCOMPARE(w->page()->currentWidget(), page);
        f->close(false);
        v.id = u"aqz-KE-bpKQ"_s; // no captions
        f = VideoFolder::open(page, v, VideoFolder::Transcript);
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                for (auto *l : f->transcript()->findChildren<QLabel *>())
                    if (l->isVisible() && l->text().contains(u"no transcript"_s))
                        return true;
                return f->transcript()->list()->count() > 0;
            }(),
            40000);
        qInfo("second: %d lines", f->transcript()->list()->count());
        f->close(false);
    }
    void searchHasPlaylists()
    {
        w->page()->goSection(u"Search:linear algebra lectures"_s);
        VideoView *view = nullptr;
        const auto lists = [&] {
            int n = 0;
            if ((view = w->page()->currentWidget()->findChild<VideoView *>()))
                for (const Video &v : static_cast<VideoModel *>(view->model())->videos().mid(0, 20))
                    n += v.kind == Video::List && !v.listId.isEmpty();
            return n;
        };
        QTRY_VERIFY_WITH_TIMEOUT(lists() >= 2, 20000);
        shot(u"search-playlists"_s);
        Video list;
        for (const Video &v : static_cast<VideoModel *>(view->model())->videos())
            if (list.listId.isEmpty() && v.kind == Video::List)
                list = v;
        const QString before = w->page()->place().section;
        auto *f = PlaylistFolder::open(view, list);
        QVERIFY(f);
        QTRY_VERIFY_WITH_TIMEOUT(f->model()->rowCount() > 2, 15000);
        bool all = false;
        f->loadAll([&] { all = true; });
        QTRY_VERIFY_WITH_TIMEOUT(all, 60000);
        qInfo("playlist '%s' (%s): %d videos", qPrintable(f->title()), qPrintable(list.badge), f->model()->rowCount());
        QCOMPARE(w->page()->place().section, before); // still on the search
        const Video third = f->model()->videos()[2];
        const int n = f->model()->rowCount();
        Q_EMIT f->view()->openVideo(third, false);
        QTRY_VERIFY(w->watch() && w->watch()->video().id == third.id);
        QVERIFY(!PlaylistFolder::in(w->page()));
        auto &lib = Library::self();
        QVERIFY(lib.queue().size() >= n - 1);
        QCOMPARE(lib.queue()[lib.queueAt()].id, third.id);
        QTest::qWait(5000); // its details arrive; the queue stays
        QCOMPARE(lib.queue()[lib.queueAt()].id, third.id);
        const QString fourth = lib.queue()[lib.queueAt() + 1].id;
        w->watch()->playNext();
        QTRY_COMPARE(w->watch()->video().id, fourth);
        w->page()->back();
        w->page()->back();
        QTRY_COMPARE(w->page()->place().section, before);
        lib.clearQueue();
    }
    void captions()
    {
        w->openLink(u"https://youtu.be/dQw4w9WgXcQ?t=43"_s, false);
        auto *p = w->watch();
        QTRY_VERIFY_WITH_TIMEOUT(p->surface()->position() > 43.2 && p->surface()->hasSubtitles(), 20000);
        p->surface()->setSubtitles(true);
        QTRY_VERIFY_WITH_TIMEOUT(!p->overlay()->captions().empty(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!p->overlay()->captions().textAt(p->surface()->position()).isEmpty(), 15000);
        shot(u"cap1"_s);
        Q_EMIT p->overlay()->captionTrackRequested(u"en·auto"_s); // automatic: word by word
        QTest::qWait(2500);
        int rolling = 0;
        const auto codes = p->info().subtitles.keys();
        for (const QString &code : codes)
            rolling += code == u"en·auto"_s || code == u"en-orig·auto"_s;
        QVERIFY(rolling > 0);
        shot(u"cap2"_s);
    }
    void unavailable()
    {
        w->openLink(u"https://youtu.be/aaaaaaaaaaa"_s, false);
        QTRY_VERIFY_WITH_TIMEOUT(!w->watch()->surface()->error().isEmpty(), 20000);
        qInfo() << w->watch()->surface()->error();
        QVERIFY(!w->watch()->surface()->loading());
        w->openLink(u"https://youtu.be/dQw4w9WgXcQ?t=60"_s, false); // and the next one works
        QTRY_VERIFY_WITH_TIMEOUT(w->watch()->surface()->position() > 60, 20000);
        if (!shots.isEmpty()) {
            QTest::qWait(1500);
            shot(u"desc"_s);
            w->page()->goSection(u"Explore"_s);
            QTRY_VERIFY_WITH_TIMEOUT(cards() > 10, 15000);
            QVERIFY(w->page()->player()->leftBehind());
        }
    }
    void closingDuringLookup() // crashed on 2026-11-25
    {
        Video v;
        v.id = u"aqz-KE-bpKQ"_s;
        DownloadDialog::ask(v, w);
        auto *d = w->findChild<DownloadDialog *>();
        QVERIFY(d);
        QTest::qWait(400); // yt-dlp is running
        QPointer<DownloadDialog> gone(d);
        d->reject();
        QTRY_VERIFY(!gone);
        w->openVideo(v, true); // and a tab closed right after opening
        QTest::qWait(400);
        QPointer<TabPage> tab(w->page());
        QTest::keyClick(w, Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(!tab);
        QTest::qWait(1500);
    }
    void liveChat()
    {
        QList<FeedGroup> got;
        Engine::self().groups(u"section"_s, {{u"name"_s, u"live"_s}}, this, [&](const QList<FeedGroup> &g) { got += g; }, [](const QString &) { });
        Video live;
        auto find = [&] {
            for (const auto &g : got)
                for (const auto &v : g.items)
                    if (v.kind == Video::Video_ && v.live) {
                        live = v;
                        return true;
                    }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(find(), 20000);
        w->openVideo(live, false);
        if (!QTest::qWaitFor([this] { return !w->watch()->chat()->key().isEmpty(); }, 20000))
            QSKIP("this stream has no chat");
        w->watch()->showChat(true);
        QTRY_VERIFY_WITH_TIMEOUT(w->watch()->chat()->messages() > 0, 30000);
        shot(u"chat"_s);
    }
    void signInCode()
    {
        QString code;
        connect(&Engine::self(), &Engine::signInCode, this, [&](const QString &c, const QString &) { code = c; });
        Engine::self().startSignIn();
        QTRY_VERIFY_WITH_TIMEOUT(code.size() > 6, 15000);
        Engine::self().cancelSignIn();
    }
    void cleanupTestCase()
    {
        // Leave with a download and a lookup running; main() then quits the app for real.
        Video v;
        v.id = u"aqz-KE-bpKQ"_s;
        DownloadOptions o;
        o.height = 2160;
        o.folder = dir.path();
        auto *d = Library::self().download(v, o);
        QTRY_VERIFY_WITH_TIMEOUT(d->progress() > 0, 40000);
        w->openVideo(v, true);
        QTest::qWait(300);
        delete w;
        DownloadDialog::ask(v, nullptr);
        QTest::qWait(300);
    }
};

int main(int argc, char **argv)
{
    VideoSurface::useDesktopGL();
    QApplication app(argc, argv);
    EngineTest t;
    const int result = QTest::qExec(&t, argc, argv);
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
    app.exec(); // the normal way out
    return result;
}
#include "engine_test.moc"
