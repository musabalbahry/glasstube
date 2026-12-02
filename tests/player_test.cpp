// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

// Runs in a real (nested) compositor: needs OpenGL and GLASSTUBE_CLIP.
#include "app/MainWindow.h"
#include "app/TabPage.h"
#include "comments/CommentItem.h"
#include "comments/CommentsPanel.h"
#include "library/Library.h"
#include "media/Screenshot.h"
#include "media/PlaybackCoordinator.h"
#include "media/VideoSurface.h"
#include "player/OverlaySlider.h"
#include "player/PicturePanel.h"
#include "player/PlayerOverlay.h"
#include "player/EndScreen.h"
#include "player/SeekBar.h"
#include "settings/Settings.h"
#include "settings/SettingsDialog.h"
#include "sponsorblock/SponsorBlock.h"
#include "sponsorblock/SponsorSkipper.h"
#include "theme/FrameClock.h"
#include "theme/Spring.h"
#include "transcripts/TranscriptPanel.h"
#include "watch/WatchPage.h"
#include "watch/SplitBar.h"
#include "widgets/Links.h"
#include "widgets/RichText.h"
#include "widgets/TabStrip.h"
#include "youtube/Engine.h"

#include <QAbstractScrollArea>
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCheckBox>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QSet>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolButton>
#include <QWindow>

#include <clocale>
#include <cmath>
using namespace Qt::StringLiterals;

class Reporter : public QObject
{
    Q_OBJECT
public:
    QString text;
public Q_SLOTS:
    void report(const QString &t) { text = t; }
};

/// Stands in for the desktop's power management (org.freedesktop.ScreenSaver).
class FakeScreenSaver : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.ScreenSaver")
public:
    QSet<uint> held;
    QString who, why;
    uint next = 7;
public Q_SLOTS:
    Q_SCRIPTABLE uint Inhibit(const QString &application, const QString &reason)
    {
        who = application;
        why = reason;
        held.insert(next);
        return next++;
    }
    Q_SCRIPTABLE void UnInhibit(uint cookie) { held.remove(cookie); }
};

class PlayerTest : public QObject
{
    Q_OBJECT
    MainWindow *w = nullptr;
    QList<Video> videos = Sample::section(u"Home"_s);
    VideoSurface *v() { return w->watch()->surface(); }
    void key(Qt::Key k, Qt::KeyboardModifiers m = {}) { QTest::keyClick(w->focusWidget() ? w->focusWidget() : w, k, m); }

private Q_SLOTS:
    void initTestCase()
    {
        Settings::Player::theaterShare.reset();
        std::setlocale(LC_NUMERIC, "C");
    }
    void init()
    {
        PlaybackCoordinator::self().setAllowMultiple(false);
        w = new MainWindow(qEnvironmentVariable("GLASSTUBE_CLIP"), true);
        w->resize(1280, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowActive(w));
        w->openVideo(videos[0], false);
        QTRY_VERIFY_WITH_TIMEOUT(v()->duration() > 60, 8000);
        QTRY_VERIFY_WITH_TIMEOUT(v()->position() > 0.2, 8000);
        if (w->watch()->theater())
            w->toggleTheater();
        w->watch()->overlay()->setFocus();
    }
    void cleanup() { delete w; }

    void windowStays() // the first video used to close and reopen the whole window
    {
        MainWindow m(qEnvironmentVariable("GLASSTUBE_CLIP"), true);
        m.resize(900, 600);
        m.show();
        QVERIFY(QTest::qWaitForWindowActive(&m));
        struct Watch : QObject
        {
            QStringList seen;
            bool eventFilter(QObject *, QEvent *e) override
            {
                if (e->type() == QEvent::Hide || e->type() == QEvent::WinIdChange || e->type() == QEvent::PlatformSurface)
                    seen << QString::number(int(e->type()));
                return false;
            }
        } watch;
        QTest::qWait(300);
        QWindow *before = m.windowHandle();
        m.installEventFilter(&watch);
        before->installEventFilter(&watch);
        m.openVideo(videos[2], false);
        QTest::qWait(800);
        QCOMPARE(watch.seen, QStringList());
        QCOMPARE(m.windowHandle(), before);
    }
    /// While a video plays where it can be seen, the desktop must not lock the screen (issue #5); pausing lets it.
    void keepsTheScreenOn()
    {
        // the video started before the fake desktop was there: one refusal, not asked again and again (it once was,
        // thousands of times, and playback stalled)
        static std::atomic<int> refusals;
        refusals = 0;
        const QtMessageHandler before = qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) {
            if (m.contains(u"screen saver inhibit failed"_s))
                ++refusals;
        });
        key(Qt::Key_K);
        key(Qt::Key_K);
        QTest::qWait(500);
        qInstallMessageHandler(before);
        QVERIFY2(refusals <= 1, qPrintable(u"asked %1 times"_s.arg(int(refusals))));
        FakeScreenSaver saver;
        QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"screensaver"_s);
        QVERIFY(bus.registerService(u"org.freedesktop.ScreenSaver"_s));
        QVERIFY(bus.registerObject(u"/org/freedesktop/ScreenSaver"_s, &saver, QDBusConnection::ExportScriptableSlots));
        key(Qt::Key_K);
        QTRY_VERIFY(saver.held.isEmpty());
        key(Qt::Key_K);
        QTRY_COMPARE(saver.held.size(), 1);
        QCOMPARE(saver.who, u"GlassTube"_s);
        key(Qt::Key_K);
        QTRY_VERIFY(saver.held.isEmpty());
        key(Qt::Key_K);
        QTRY_COMPARE(saver.held.size(), 1);
        delete w; // closing the window lets go as well
        w = nullptr;
        QTRY_VERIFY(saver.held.isEmpty());
        bus.unregisterObject(u"/org/freedesktop/ScreenSaver"_s);
        bus.unregisterService(u"org.freedesktop.ScreenSaver"_s);
        QDBusConnection::disconnectFromBus(u"screensaver"_s);
    }
    /// The quality chosen in the player's menu is kept (player/quality) and the next video starts in it (issue #6).
    void nextVideoStartsInTheChosenQuality()
    {
        QCOMPARE(v()->maxHeight(), 1080); // the default
        Settings::Player::quality.set(0); // "Best", as the menu saves it
        w->openVideo(videos[1], true);
        QTRY_VERIFY(v()->maxHeight() == 0);
        Settings::Player::quality.set(1440);
        w->openVideo(videos[2], true);
        QTRY_COMPARE(v()->maxHeight(), 1440);
        Settings::Player::quality.reset();
    }
    void keys()
    {
        key(Qt::Key_K);
        QVERIFY(v()->paused());
        key(Qt::Key_Space);
        QVERIFY(!v()->paused());
        key(Qt::Key_K);
        key(Qt::Key_5);
        QTRY_VERIFY(qAbs(v()->position() - v()->duration() / 2) < 0.2);
        QTest::qWait(400);
        const double at = v()->position();
        key(Qt::Key_Left);
        QTRY_VERIFY(qAbs(v()->position() - (at - 10)) < 0.2);
        QCOMPARE(w->watch()->overlay()->feedbackText(), u"10 seconds"_s);
        key(Qt::Key_Left);
        QCOMPARE(w->watch()->overlay()->feedbackText(), u"20 seconds"_s);
        QTest::qWait(400);
        key(Qt::Key_L);
        QTRY_VERIFY(qAbs(v()->position() - (at - 10)) < 0.2);
        key(Qt::Key_Down);
        QCOMPARE(v()->volume(), 95);
        key(Qt::Key_M);
        QVERIFY(v()->muted());
        key(Qt::Key_Up);
        QVERIFY(!v()->muted());
        key(Qt::Key_Greater, Qt::ShiftModifier);
        QCOMPARE(v()->speed(), 1.25);
        key(Qt::Key_Less, Qt::ShiftModifier);
        QCOMPARE(v()->speed(), 1.0);
        QTRY_VERIFY(v()->hasSubtitles());
        key(Qt::Key_C);
        QVERIFY(v()->subtitles());
    }
    void typingIsNotStolen()
    {
        auto *s = w->findChild<QLineEdit *>();
        s->setFocus();
        QTRY_VERIFY(s->hasFocus());
        QTest::keyClicks(s, u"kf m10"_s);
        QCOMPARE(s->text(), u"kf m10"_s);
        QVERIFY(!v()->paused() && !w->isFullScreen() && !v()->muted());
    }
    void theaterAndFullscreen()
    {
        const QSize normal = v()->size();
        key(Qt::Key_T);
        QVERIFY(w->watch()->theater());
        QTRY_COMPARE(v()->width(), w->width());
        key(Qt::Key_F);
        QTRY_VERIFY(w->isFullScreen());
        QTRY_COMPARE(v()->size(), w->size());
        const double p = v()->position();
        key(Qt::Key_Escape);
        QTRY_VERIFY(!w->isFullScreen());
        QTRY_COMPARE(v()->width(), w->width());
        QVERIFY(w->watch()->theater()); // returns to theater
        QTRY_VERIFY(v()->position() > p); // never stopped
        key(Qt::Key_T);
        QTRY_COMPARE(v()->size(), normal);
    }
    void theaterMakesRoom()
    {
        const QSize was = w->size();
        w->resize(1580, 960);
        QTRY_COMPARE(w->width(), 1580);
        key(Qt::Key_T);
        auto *p = w->watch();
        auto *list = p->panel();
        const auto seen = [&] { return p->height() - list->y(); };
        QTRY_VERIFY(p->theater() && !FrameClock::self().running(p));
        QTest::qWait(300);
        QVERIFY2(seen() >= p->height() * 28 / 100, qPrintable(QString::number(seen())));
        const auto wheel = [&](int dy) {
            QWidget *at = list->currentWidget();
            if (auto *a = at->findChild<QAbstractScrollArea *>())
                at = a->viewport();
            QWheelEvent e(QPointF(20, 20), at->mapToGlobal(QPointF(20, 20)), {}, {0, dy}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(at, &e);
        };
        if (qEnvironmentVariableIsSet("GLASSTUBE_SHOTS"))
            w->grab().save(qEnvironmentVariable("GLASSTUBE_SHOTS") + u"/theater-a.png"_s);
        QVERIFY(list->geometry().bottom() < p->height()); // the transcript's current line is never off screen
        // down: the video makes room, the lists get it
        const int h = list->height();
        for (int i = 0; i < 6; ++i)
            wheel(-120);
        QTRY_VERIFY(p->pulled() > 0.999);
        QVERIFY(list->height() > h + 150);
        QVERIFY(seen() >= p->height() / 2);
        QVERIFY(list->geometry().bottom() < p->height()); // all of it is on screen
        QVERIFY(p->rect().contains(QRect(v()->mapTo(p, QPoint()), v()->size())));
        QVERIFY(!v()->paused());
        if (qEnvironmentVariableIsSet("GLASSTUBE_SHOTS"))
            w->grab().save(qEnvironmentVariable("GLASSTUBE_SHOTS") + u"/theater-b.png"_s);
        // up: the list first, then the video grows back
        for (int i = 0; i < 40 && p->pulled() > 0; ++i) {
            wheel(120);
            QTest::qWait(60);
        }
        QTRY_VERIFY(p->pulled() < 0.001);
        QVERIFY(list->height() >= 200); // never squashed
        if (qEnvironmentVariableIsSet("GLASSTUBE_SHOTS"))
            w->grab().save(qEnvironmentVariable("GLASSTUBE_SHOTS") + u"/theater-c.png"_s);
        Q_EMIT list->tabBarClicked(0); // choosing a tab shows it
        QTRY_VERIFY(p->pulled() > 0.999);
        // kept for the next time
        key(Qt::Key_T);
        QTest::qWait(400);
        key(Qt::Key_T);
        QTRY_VERIFY(p->pulled() > 0.999);
        key(Qt::Key_T);
        QTest::qWait(400);
        w->resize(was);
    }
    void theaterDragResizesVideo()
    {
        w->resize(1580, 960);
        QTRY_COMPARE(w->width(), 1580);
        key(Qt::Key_T);
        auto *p = w->watch();
        QTRY_VERIFY(p->theater() && !FrameClock::self().running(p));
        SplitBar *split = nullptr;
        for (auto *child : p->findChildren<QWidget *>())
            if ((split = dynamic_cast<SplitBar *>(child)))
                break;
        QVERIFY(split);
        QTRY_VERIFY(split->isVisible());
        if (p->pulled() > 0.01 && p->pulled() <= 0.5) {
            QTest::mouseDClick(split, Qt::LeftButton);
            QTRY_VERIFY(p->pulled() > 0.99);
        }
        if (p->pulled() > 0.5) {
            QTest::mouseDClick(split, Qt::LeftButton);
            QTRY_VERIFY(p->pulled() < 0.01);
        }
        const int oldHeight = v()->height();
        struct SplitEvents : QObject
        {
            int hides = 0;
            bool eventFilter(QObject *, QEvent *event) override
            {
                if (event->type() == QEvent::Hide)
                    ++hides;
                return false;
            }
        } events;
        split->installEventFilter(&events);
        const QPoint start = split->rect().center();
        QTest::mousePress(split, Qt::LeftButton, {}, start);
        QTest::mouseMove(split, start - QPoint(0, 50));
        const int firstHeight = v()->height();
        QTest::mouseMove(split, start - QPoint(0, 100));
        QTest::mouseRelease(split, Qt::LeftButton, {}, start - QPoint(0, 100));
        QVERIFY(firstHeight < oldHeight);
        QVERIFY(v()->height() < firstHeight);
        QCOMPARE(events.hides, 0); // hiding the bar drops the real mouse grab after the first move
    }
    /// Where KWin says the window is.
    QString kwinGeometry(QWidget *of)
    {
        Reporter rep;
        QDBusConnection::sessionBus().registerService(u"glasstube.test"_s);
        QDBusConnection::sessionBus().registerObject(u"/r"_s, &rep, QDBusConnection::ExportAllSlots);
        QTemporaryFile f(QDir::tempPath() + u"/gtXXXXXX.js"_s);
        if (!f.open())
            return {};
        f.write(
            u"workspace.windowList().forEach(w => { if (w.pid === %1 && w.caption === %2) { const g = w.frameGeometry; callDBus('glasstube.test', '/r', '', 'report', [g.x, g.y, g.width, g.height].map(Math.round).join(' ')); } });"_s
                .arg(QCoreApplication::applicationPid())
                .arg(QString::fromUtf8(QJsonDocument(QJsonArray {of->windowTitle()}).toJson(QJsonDocument::Compact)) + u"[0]"_s)
                .toUtf8());
        f.close();
        QDBusInterface s(u"org.kde.KWin"_s, u"/Scripting"_s, u"org.kde.kwin.Scripting"_s);
        const QString name = u"gt%1"_s.arg(QRandomGenerator::global()->generate());
        const QDBusReply<int> id = s.call(u"loadScript"_s, f.fileName(), name);
        QDBusInterface(u"org.kde.KWin"_s, u"/Scripting/Script%1"_s.arg(id.value()), u"org.kde.kwin.Script"_s).call(u"run"_s);
        (void)QTest::qWaitFor([&] { return !rep.text.isEmpty(); }, 3000);
        s.call(u"unloadScript"_s, name);
        QDBusConnection::sessionBus().unregisterObject(u"/r"_s);
        return rep.text;
    }
    void kwin(const QString &body) // runs a script on our window `w`
    {
        QTemporaryFile f(QDir::tempPath() + u"/gtXXXXXX.js"_s);
        QVERIFY(f.open());
        f.write(u"workspace.windowList().forEach(w => { if (w.pid === %1) { %2 } });"_s.arg(QCoreApplication::applicationPid()).arg(body).toUtf8());
        f.close();
        QDBusInterface s(u"org.kde.KWin"_s, u"/Scripting"_s, u"org.kde.kwin.Scripting"_s);
        const QString name = u"gt%1"_s.arg(QRandomGenerator::global()->generate());
        const QDBusReply<int> id = s.call(u"loadScript"_s, f.fileName(), name);
        QDBusInterface(u"org.kde.KWin"_s, u"/Scripting/Script%1"_s.arg(id.value()), u"org.kde.kwin.Script"_s).call(u"run"_s);
        QTest::qWait(700);
        s.call(u"unloadScript"_s, name);
    }
    void fullscreenComesBack()
    {
        const auto round = [this](const char *how, std::function<void()> in, std::function<void()> out) {
            QTest::qWait(500);
            const QString before = kwinGeometry(w);
            const QSize inner = w->size();
            in();
            QTRY_VERIFY(w->isFullScreen());
            QTest::qWait(900);
            out();
            QTRY_VERIFY(!w->isFullScreen());
            QTest::qWait(1200);
            qInfo("%s: %s -> %s", how, qPrintable(before), qPrintable(kwinGeometry(w)));
            QCOMPARE(kwinGeometry(w), before);
            QCOMPARE(w->size(), inner);
        };
        const auto f = [this] { key(Qt::Key_F); };
        const auto esc = [this] { key(Qt::Key_Escape); };
        const auto dbl = [this] {
            auto *o = w->watch()->overlay();
            QTest::mouseDClick(o, Qt::LeftButton, {}, o->rect().center());
        };
        kwin(u"w.frameGeometry = { x: 137, y: 91, width: 1010, height: 703 };"_s);
        round("F, Esc", f, esc);
        round("double-click", dbl, dbl);
        key(Qt::Key_T);
        round("theater", f, f);
        key(Qt::Key_T);
        kwin(u"w.setMaximize(true, true);"_s);
        QTRY_VERIFY(w->isMaximized());
        round("maximized", f, esc);
        QVERIFY(w->isMaximized());
        kwin(u"w.setMaximize(false, false);"_s);
        round("after maximized", f, esc);
        kwin(u"workspace.activeWindow = w; workspace.slotWindowQuickTileLeft();"_s);
        round("tiled left", f, esc);
    }
    void mouse()
    {
        auto *o = w->watch()->overlay();
        const QPoint c(o->width() / 2, o->height() / 2);
        QTest::mouseClick(o, Qt::LeftButton, {}, c);
        QVERIFY(v()->paused());
        QTest::mouseClick(o, Qt::LeftButton, {}, c);
        QVERIFY(!v()->paused());
        QTest::qWait(600);
        QTest::mouseClick(o, Qt::LeftButton, {}, c);
        QTest::mouseDClick(o, Qt::LeftButton, {}, c);
        QTRY_VERIFY(w->isFullScreen());
        QTest::mouseDClick(o, Qt::LeftButton, {}, c);
        QTRY_VERIFY(!w->isFullScreen());
    }
    void hidesControls()
    {
        auto *o = w->watch()->overlay();
        o->wake();
        QVERIFY(o->controlsShown());
        QTRY_VERIFY_WITH_TIMEOUT(!o->controlsShown(), 6000);
        key(Qt::Key_K);
        QVERIFY(o->controlsShown()); // always shown while paused
    }
    void tabs()
    {
        PlaybackCoordinator::self().setAllowMultiple(true);
        auto *bar = w->tabs();
        QCOMPARE(bar->count(), 1);
        w->openVideo(videos[1], true, false); // background tab
        QCOMPARE(bar->count(), 2);
        QCOMPARE(bar->currentIndex(), 0);
        QVERIFY(v()->playing());
        auto *first = w->page();
        key(Qt::Key_Tab, Qt::ControlModifier);
        QCOMPARE(bar->currentIndex(), 1);
        QCOMPARE(w->page()->title(), videos[1].title);
        QTRY_VERIFY(v()->playing());
        QTest::qWait(600);
        QVERIFY(first->player()->surface()->playing()); // tabs keep playing
        QVERIFY(v()->playing());
        const int other = bar->indexOfId(bar->idAt(0)); // its speaker mutes it without switching
        QVERIFY(bar->speaker(other)->isVisible());
        QTest::mouseClick(bar->speaker(other), Qt::LeftButton);
        QVERIFY(first->player()->surface()->muted());
        QCOMPARE(bar->currentIndex(), 1);
        key(Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(bar->currentIndex(), 0);
        key(Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(bar->count(), 3);
        QCOMPARE(w->page()->title(), u"Home"_s);
        key(Qt::Key_W, Qt::ControlModifier);
        QTRY_COMPARE(bar->count(), 2);
        bar->setCurrentIndex(1);
        key(Qt::Key_W, Qt::ControlModifier);
        QTRY_COMPARE(bar->count(), 1);
        QCOMPARE(w->page(), first);
        key(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(bar->count(), 2);
        QCOMPARE(w->page()->title(), videos[1].title);
        PlaybackCoordinator::self().setAllowMultiple(false);
    }
    void singlePlayback()
    {
        auto *first = v();
        w->openVideo(videos[1], true, false);
        QVERIFY(first->playing());
        w->tabs()->setCurrentIndex(1);
        auto *second = v();
        QVERIFY(second->paused());
        QVERIFY(first->playing());
        second->setPaused(false);
        QVERIFY(first->paused());
        QVERIFY(!second->paused());
        QTRY_VERIFY_WITH_TIMEOUT(second->position() > 0.3, 8000);
        QTest::qWait(300); // let the final position update after pausing arrive
        const double stoppedAt = first->position();
        QTest::qWait(500);
        QVERIFY(qAbs(first->position() - stoppedAt) < 0.2);
        first->setPaused(false);
        QVERIFY(second->paused());
        QVERIFY(!first->paused());
        PlaybackCoordinator::self().setAllowMultiple(true);
        second->setPaused(false);
        QVERIFY(!first->paused());
        QVERIFY(!second->paused());
        PlaybackCoordinator::self().setAllowMultiple(false);
        QVERIFY(first->paused());
        QVERIFY(!second->paused());
        QVERIFY(!Settings::Player::allowMultiplePlayback.get());
    }
    void soundOnlyHandoff()
    {
        Settings::Player::whenLeft.set(u"sound"_s);
        auto *first = v();
        w->page()->goSection(u"Home"_s);
        QVERIFY(!first->paused());
        const double before = first->position();
        QTRY_VERIFY_WITH_TIMEOUT(first->position() > before + 0.3, 5000);
        w->openVideo(videos[1], true, true);
        QVERIFY(first->paused());
        QTRY_VERIFY(!v()->paused());
        Settings::Player::whenLeft.reset();
    }
    void pendingAndPipPlayback()
    {
        auto *firstPage = w->watch();
        auto *first = firstPage->surface();
        firstPage->setPip(true);
        w->openVideo(videos[1], true, false);
        w->tabs()->setCurrentIndex(1);
        auto *second = v();
        second->setPaused(false);
        QVERIFY(first->paused());
        first->setPaused(false);
        QVERIFY(second->paused());
        second->beginLoading();
        second->setPaused(false);
        QVERIFY(first->paused());
        first->setPaused(false);
        QVERIFY(second->paused());
        second->open(qEnvironmentVariable("GLASSTUBE_CLIP"));
        QTest::qWait(300);
        QVERIFY(second->paused());
        QVERIFY(!first->paused());
    }
    void settingsMultiplePlayback()
    {
        Settings::Player::allowMultiplePlayback.reset();
        QVERIFY(Settings::Player::allowMultiplePlayback.get());
        PlaybackCoordinator::self().setAllowMultiple(false);
        SettingsDialog::openFor(w);
        auto *dialog = w->findChild<SettingsDialog *>();
        QVERIFY(dialog);
        QCheckBox *option = nullptr;
        for (auto *box : dialog->findChildren<QCheckBox *>())
            if (box->accessibleName() == u"Allow multiple videos to play at the same time"_s)
                option = box;
        QVERIFY(option);
        QVERIFY(!option->isChecked());
        option->click();
        QVERIFY(Settings::Player::allowMultiplePlayback.get());
        QCOMPARE(appSettings().value(u"player/allowMultiplePlayback"_s).toBool(), true);
        PlaybackCoordinator::self().setAllowMultiple(false);
        QVERIFY(!option->isChecked());
        dialog->close();
    }
    void supersededCountdown()
    {
        auto *firstPage = w->watch();
        firstPage->endScreen()->begin({videos[1]}, 0.5);
        QVERIFY(firstPage->endScreen()->counting());
        w->openVideo(videos[1], true, false);
        w->tabs()->setCurrentIndex(1);
        v()->setPaused(false);
        QVERIFY(!firstPage->endScreen()->counting());
        QTest::qWait(800);
        QCOMPARE(firstPage->video().id, videos[0].id);
    }
    void hiddenTabKeepsPlayingWithoutVideoDecoding()
    {
        auto *surface = v();
        key(Qt::Key_T, Qt::ControlModifier);
        QVERIFY(!surface->isVisible());
        QTRY_VERIFY(!surface->videoDecoding());
        QTRY_COMPARE(surface->property("vid"), u"no"_s);
        const double position = surface->position();
        QTRY_VERIFY_WITH_TIMEOUT(surface->position() > position + 0.3, 5000);
        key(Qt::Key_1, Qt::ControlModifier);
        QTRY_VERIFY(surface->isVisible());
        QTRY_VERIFY(surface->videoDecoding());
        QTRY_VERIFY_WITH_TIMEOUT(surface->property("vid") != u"no"_s, 5000);
        QVERIFY(surface->playing());
    }
    void history()
    {
        w->watch()->playNext();
        QVERIFY(w->page()->title() != videos[0].title || w->watch()->video().id != videos[0].id);
        w->page()->back();
        QCOMPARE(w->watch()->video().id, videos[0].id);
        w->page()->back();
        QCOMPARE(w->page()->title(), u"Home"_s);
        // leaving a playing video keeps it going, floating
        auto *wp = w->page()->player();
        QVERIFY(wp->pip() && wp->leftBehind());
        auto *s = wp->surface();
        QTRY_VERIFY(s->isVisible() && s->window() != w);
        const double at = s->position();
        QTRY_VERIFY_WITH_TIMEOUT(s->position() > at + 0.8, 4000);
        QVERIFY(w->page()->audible());
        w->page()->forward(); // and it comes back where it was
        QVERIFY(!wp->pip());
        QCOMPARE(s->window(), static_cast<QWidget *>(w));
        QCOMPARE(w->watch()->video().id, videos[0].id);
        QVERIFY(v()->position() > at); // continued, not restarted
        // one that was put there on purpose stays there
        w->watch()->setPip(true);
        w->page()->back();
        QVERIFY(wp->pip() && !wp->leftBehind());
        w->page()->forward();
        QVERIFY(wp->pip());
        wp->setPip(false);
        // closing it stops it
        w->page()->back();
        QVERIFY(wp->leftBehind());
        Q_EMIT wp->overlay()->closeRequested();
        QTRY_VERIFY(!wp->pip());
        QVERIFY(s->paused());
        // the other choices
        w->page()->forward();
        s->setPaused(false);
        Settings::Player::whenLeft.set(u"pause"_s);
        w->page()->back();
        QVERIFY(!wp->pip() && s->paused());
        w->page()->forward();
        s->setPaused(false);
        Settings::Player::whenLeft.set(u"sound"_s);
        w->page()->back();
        QVERIFY(!wp->pip() && !s->paused());
        const double still = s->position();
        QTRY_VERIFY_WITH_TIMEOUT(s->position() > still + 0.5, 4000);
        Settings::Player::whenLeft.set(u"pip"_s);
        w->page()->forward();
        s->setPaused(true);
        w->page()->back(); // a paused one just stays paused
        QVERIFY(!wp->pip());
    }
    void pictureControls()
    {
        if (!w->watch())
            w->page()->goVideo(videos[0]);
        auto *o = w->watch()->overlay();
        auto *s = v();
        s->setPaused(false);
        QTRY_VERIFY(!s->videoSize().isEmpty());
        key(Qt::Key_Z);
        auto *p = o->picturePanel();
        QVERIFY(p && p->isVisible());
        QVERIFY(QRect(QPoint(), o->size()).contains(p->geometry()));
        QVERIFY(!p->slider(u"x"_s)->isEnabled()); // nothing to move without zoom
        p->slider(u"contrast"_s)->setValue(40);
        p->slider(u"brightness"_s)->setValue(-20);
        QTRY_COMPARE(s->property("contrast").toDouble(), 40.0);
        QTRY_COMPARE(s->property("brightness").toDouble(), -20.0);
        // Ctrl + wheel: what is under the pointer stays there
        const QPointF at(s->width() * 0.3, s->height() * 0.4);
        const auto under = [&] {
            const QRectF r = s->pictureRect();
            const double z = std::exp2(s->look().zoom);
            return QPointF((at.x() - r.center().x()) / (z * r.width()) - s->look().panX, (at.y() - r.center().y()) / (z * r.height()) - s->look().panY);
        };
        const QPointF before = under();
        for (int i = 0; i < 6; ++i) {
            QWheelEvent e(at, o->mapToGlobal(at), {}, {0, 120}, Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(o, &e);
        }
        QVERIFY(s->look().zoom > 1);
        QVERIFY(QLineF(before, under()).length() < 0.001);
        QTRY_VERIFY(qAbs(s->property("video-zoom").toDouble() - s->look().zoom) < 0.001);
        QVERIFY(p->slider(u"x"_s)->isEnabled());
        // dragging moves it, and is no click
        const double x = s->look().panX;
        const bool paused = s->paused();
        QTest::mousePress(o, Qt::LeftButton, {}, QPoint(100, 200));
        for (int i = 1; i <= 10; ++i)
            QTest::mouseMove(o, QPoint(100 + i * 4, 200));
        QTest::mouseRelease(o, Qt::LeftButton, {}, QPoint(140, 200));
        QTest::qWait(QApplication::doubleClickInterval() + 100);
        QVERIFY2(s->look().panX > x, qPrintable(u"%1 %2"_s.arg(x).arg(s->look().panX)));
        QCOMPARE(s->paused(), paused);
        s->panBy({1e6, 1e6}); // never past its edge
        QVERIFY(s->look().panX <= VideoSurface::mostPan(s->look().zoom) + 1e-9);
        if (const QString d = qEnvironmentVariable("GLASSTUBE_LOOK"); !d.isEmpty()) {
            o->wake();
            QTest::qWait(300);
            w->grab().save(d + u"/l_picture.png"_s);
        }
        s->setLook({});
        QCOMPARE(p->slider(u"contrast"_s)->value(), 0);
        key(Qt::Key_Z);
        QVERIFY(!p->isVisible());
    }
    void screenshots()
    {
        QTemporaryDir dir;
        Screenshot::setFolder(dir.path());
        auto *s = v();
        s->setPaused(true);
        QTest::qWait(300);
        const QSize size = s->videoSize();
        VideoSurface::Look l; // what is saved is the picture, not how it is being looked at
        l.zoom = 1.5;
        s->setLook(l);
        key(Qt::Key_S);
        const auto files = [&] { return QDir(dir.path()).entryList({u"*.png"_s}, QDir::Files); };
        QTRY_COMPARE_WITH_TIMEOUT(files().size(), 1, 6000);
        QTest::qWait(400);
        const QImage img(dir.filePath(files().first()));
        QCOMPARE(img.size(), size);
        if (const QString d = qEnvironmentVariable("GLASSTUBE_LOOK"); !d.isEmpty())
            img.save(d + u"/l_shot.png"_s);
        s->setLook({});
        QTest::qWait(300);
        key(Qt::Key_S); // never over the first
        QTRY_COMPARE_WITH_TIMEOUT(files().size(), 2, 6000);
        QVERIFY(!Screenshot::file(u"a/b:c?\\d"_s, 3723, {10, 20}).section('/'_L1, -1).contains(QRegularExpression(u"[:?\\\\]"_s)));
        QVERIFY(Screenshot::file(u"T"_s, 3723, {10, 20}).endsWith("T [1h02m03s] 10x20.png"_L1));
        QCOMPARE(Screenshot::arguments(u"u"_s, {}, 1.5, u"f"_s).last(), u"f"_s);
        s->setPaused(false);
    }
    void mostReplayed()
    {
        auto *o = w->watch()->overlay();
        o->wake();
        QTest::qWait(400);
        w->grab();
        QVERIFY(!o->heatLine().isEmpty());
        const QRectF r = o->heatLine().boundingRect();
        QVERIFY2(r.height() >= 12 && r.height() <= 48, qPrintable(QString::number(r.height())));
        QVERIFY(r.width() > o->width() * 0.8);
        if (const QString d = qEnvironmentVariable("GLASSTUBE_LOOK"); !d.isEmpty()) {
            v()->seek(v()->duration() * 0.45);
            QTest::qWait(400);
            o->wake();
            QTest::qWait(300);
            w->grab().save(d + u"/l_heat.png"_s);
        }
    }
    void hiddenTabKeepsPlaying()
    {
        auto *s = v();
        w->newTab();
        QVERIFY(!s->isVisible());
        const double p = s->position();
        QTest::qWait(1500);
        QVERIFY2(s->position() > p + 1.0, "playback stalled in a background tab");
    }
    void replies()
    {
        auto *c = w->watch()->comments();
        w->watch()->showComments(true);
        const int before = int(c->items().size());
        c->composer()->begin(u"First!"_s);
        QTest::keyClick(c->composer()->edit(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(c->items().size(), before + 1);
        auto find = [&](auto pred) {
            for (auto *i : c->items())
                if (pred(i))
                    return i;
            return (CommentItem *)nullptr;
        };
        auto *item = find([](CommentItem *i) { return i->repliesToggle()->isVisibleTo(i); });
        QVERIFY(item);
        const int n = item->repliesToggle()->text().section(' '_L1, 0, 0).toInt();
        item->repliesToggle()->click();
        auto answers = item->findChildren<CommentItem *>();
        QCOMPARE(answers.size(), n);
        QVERIFY(answers[0]->isVisibleTo(item));
        answers[0]->replyButton()->click(); // answering a reply mentions its author
        QVERIFY(item->composer()->isVisibleTo(item));
        QVERIFY(item->composer()->edit()->toPlainText().startsWith('@'_L1));
        QTest::keyClicks(item->composer()->edit(), u"thanks k m f"_s); // player keys must not fire
        QVERIFY(!v()->paused() && !w->isFullScreen());
        QTest::keyClick(item->composer()->edit(), Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(item->repliesToggle()->text().startsWith(QString::number(n + 1)));
        QTRY_VERIFY(!item->composer()->isVisibleTo(item));
        // still there after leaving and coming back
        w->watch()->playNext();
        w->page()->back();
        QCOMPARE(c->items().size(), before + 1);
    }
    void queue()
    {
        auto &lib = Library::self();
        lib.clearQueue();
        lib.enqueue(videos[3]);
        lib.enqueue(videos[4]);
        lib.enqueue(videos[5], true);
        QCOMPARE(lib.queue()[0].id, videos[5].id);
        lib.moveQueued(0, 3);
        QCOMPARE(lib.queue()[2].id, videos[5].id);
        w->watch()->playNext();
        QCOMPARE(w->watch()->video().id, videos[3].id);
        QCOMPARE(lib.queueAt(), 0);
        w->watch()->playNext();
        QCOMPARE(w->watch()->video().id, videos[4].id);
        lib.removeQueued(0);
        QCOMPARE(lib.queueAt(), 0);
        QCOMPARE(lib.queue().size(), 2);
    }
    void sponsorBlock()
    {
        auto *o = w->watch()->overlay();
        v()->seek(24);
        QTRY_VERIFY_WITH_TIMEOUT(v()->position() > 35.5, 6000); // sample sponsor at 26-36
        QVERIFY(o->offerText().contains(u"Undo"_s));
        o->takeOffer();
        QTRY_VERIFY(v()->position() < 30);
        QTest::qWait(1500);
        QVERIFY2(v()->position() < 30, "skipped again after undo");
        v()->seek(59);
        QTRY_VERIFY_WITH_TIMEOUT(o->offerText().startsWith(u"Skip:"_s), 4000);
        key(Qt::Key_Return);
        QTRY_VERIFY(v()->position() > 65.5);
        QVERIFY(w->watch()->dislikeButton()->text().size() > 0);
    }
    void pictureInPicture()
    {
        const double p = v()->position();
        key(Qt::Key_P);
        QVERIFY(w->watch()->pip());
        auto *pip = w->watch()->pipWindow();
        QTRY_VERIFY(pip->isVisible());
        QCOMPARE(v()->window(), pip);
        QTRY_VERIFY_WITH_TIMEOUT(v()->position() > p + 1, 5000); // keeps playing
        auto *s = v();
        w->page()->goSection(u"Home"_s); // and while browsing
        const double q = s->position();
        QTest::qWait(1200);
        QVERIFY(s->position() > q + 0.6);
        if (!qEnvironmentVariable("GLASSTUBE_SHOTS").isEmpty())
            QTest::qWait(qEnvironmentVariableIntValue("GLASSTUBE_PIPWAIT"));
        Q_EMIT w->page()->player()->overlay()->pipRequested(); // back to tab
        QTRY_VERIFY(w->watch() && !w->watch()->pip());
        QCOMPARE(v()->window(), w);
        QVERIFY(v()->position() > q);
        const double r = v()->position();
        QTRY_VERIFY_WITH_TIMEOUT(v()->position() > r + 0.5, 4000);
        // closing the floating window pauses and returns
        w->togglePip();
        QTRY_VERIFY(w->watch()->pipWindow()->isVisible());
        w->watch()->pipWindow()->close();
        QTRY_VERIFY(!w->watch()->pip());
        QVERIFY(v()->paused());
    }
    void transcript()
    {
        auto *t = w->watch()->transcript();
        w->watch()->panel()->setCurrentWidget(t);
        QTRY_VERIFY(t->list()->count() == 24);
        t->filter()->setText(u"pin"_s);
        int shown = 0;
        for (int i = 0; i < t->list()->count(); ++i)
            shown += !t->list()->item(i)->isHidden();
        QVERIFY(shown > 0 && shown < 24);
        Q_EMIT t->list()->itemClicked(t->list()->item(20));
        QTRY_VERIFY(qAbs(v()->position() - 100) < 1);
        const QList<Cue> c = YouTube::parseVtt(
            u"WEBVTT\n\n00:01.000 --> 00:02.500 align:start\nHello <c>there</c>\n\n00:02.500 --> 00:04.000\nHello there\nfriend &amp; co\n"_s);
        QCOMPARE(c.size(), 2);
        QCOMPARE(c[1].text, u"friend & co"_s);
        QCOMPARE(YouTube::render(c, YouTube::Srt).split('\n'_L1)[1], u"00:00:01,000 --> 00:00:02,500"_s);
    }
    void sections()
    {
        for (const char *s : {"Home", "Subscriptions", "Shorts", "Explore", "Channels", "Playlists", "Playlist:Focus music", "History", "Queue", "Downloads",
                              "Search:lathe", "Channel:Field Notes"}) {
            w->page()->goSection(QString::fromLatin1(s));
            QTest::qWait(60);
            QCOMPARE(w->page()->place().section, QString::fromLatin1(s));
        }
        auto &lib = Library::self();
        lib.setSubscribed(u"Low Tide Audio"_s, false);
        lib.setSubscribed(u"Low Tide Audio"_s, true);
        lib.clearHistory();
        lib.removePlaylist(u"Focus music"_s);
        QTest::qWait(100);
    }
    void colorsStayRight()
    {
        v()->setPaused(true);
        v()->seek(50);
        QTest::qWait(900);
        w->watch()->overlay()->hide();
        const auto at = [this] {
            QTest::qWait(400);
            const QImage i = v()->grabFramebuffer();
            return i.pixelColor(i.width() / 8, i.height() / 4);
        };
        v()->setCornerRadius(0);
        const QColor plain = at();
        v()->setSubtitles(true);
        v()->setCornerRadius(12);
        v()->seek(50.5);
        v()->seek(50);
        const QColor both = at();
        QVERIFY2(qAbs(plain.red() - both.red()) < 6 && qAbs(plain.green() - both.green()) < 6 && qAbs(plain.blue() - both.blue()) < 6,
                 qPrintable(plain.name() + u" became "_s + both.name()));
    }
    /// Where a linked piece of text is drawn.
    static QPoint spot(RichText *t, const QString &text)
    {
        QTextDocument d;
        d.setDefaultFont(t->font());
        d.setDocumentMargin(0);
        d.setHtml(t->text());
        d.setTextWidth(t->contentsRect().width());
        (void)d.size(); // lays it out
        QTextCursor c = d.find(text);
        c.setPosition(c.selectionStart() + int(text.size()) / 2);
        const QTextBlock b = c.block();
        const QTextLine l = b.layout()->lineForTextPosition(c.positionInBlock());
        const QPointF at = d.documentLayout()->blockBoundingRect(b).topLeft() + QPointF(l.cursorToX(c.positionInBlock()), l.y() + l.height() / 2);
        return at.toPoint() + QPoint(t->contentsRect().left(), t->contentsRect().top());
    }
    void clickableText()
    {
        RichText t;
        t.resize(500, 300);
        t.setAlignment(Qt::AlignTop | Qt::AlignLeft);
        t.setDuration(120);
        t.setPlain(u"At 1:18 the pin, 9:99 no, 5:00 too late. See https://example.com/a(b)c. and (youtu.be/dQw4w9WgXcQ?t=1m5s)!\n"
                   "#lathe by @BlenderOfficial, mail me@example.org <b>bold</b> javascript:alert(1) score 3:75"_s);
        t.show();
        QVERIFY(QTest::qWaitForWindowExposed(&t));
        QVERIFY(!t.text().contains(u"<b>bold"_s)); // markup is shown, not obeyed
        QCOMPARE(RichText::times(t.plain(), 120), QList<double> {78});
        double sought = -1;
        QList<QPair<Link, bool>> opened;
        connect(&t, &RichText::seek, this, [&](double s) { sought = s; });
        const auto c = connect(&Links::self(), &Links::opened, this, [&](const Link &l, bool n) { opened << qMakePair(l, n); });
        disconnect(&Links::self(), nullptr, w, nullptr); // do not really open anything
        const auto click = [&](const QString &s, Qt::MouseButton b = Qt::LeftButton, Qt::KeyboardModifiers m = {}) {
            const QPoint p = spot(&t, s);
            QTest::mouseMove(&t, p - QPoint(1, 0));
            QMouseEvent move(QEvent::MouseMove, p, t.mapToGlobal(p), Qt::NoButton, Qt::NoButton, {});
            QCoreApplication::sendEvent(&t, &move);
            QTest::mouseClick(&t, b, m, p);
        };
        click(u"1:18"_s);
        QCOMPARE(sought, 78.0);
        click(u"example.com/a"_s);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.last().first.kind, Link::Web);
        QCOMPARE(opened.last().first.url, u"https://example.com/a(b)c"_s);
        click(u"youtu.be"_s, Qt::MiddleButton);
        QCOMPARE(opened.size(), 2);
        QCOMPARE(opened.last().first.kind, Link::Video);
        QCOMPARE(opened.last().first.seconds, 65.0);
        QVERIFY(opened.last().second);
        click(u"#lathe"_s);
        QCOMPARE(opened.last().first.id, u"#lathe"_s);
        click(u"@BlenderOfficial"_s);
        QCOMPARE(opened.last().first.id, u"@BlenderOfficial"_s);
        click(u"me@example.org"_s);
        QCOMPARE(opened.last().first.url, u"mailto:me@example.org"_s);
        const auto n = opened.size();
        click(u"javascript"_s);
        click(u"5:00"_s);
        QCOMPARE(opened.size(), n);
        QCOMPARE(sought, 78.0);
        disconnect(c);
        connect(&Links::self(), &Links::opened, w, [this](const Link &l, bool tab) { w->openLink(l.url, tab); });
    }
    void addresses()
    {
        const auto kind = [](const char *s) { return Link::fromUrl(QString::fromLatin1(s)).kind; };
        QCOMPARE(kind("https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=90"), Link::Video);
        QCOMPARE(kind("https://www.youtube.com/results?search_query=blender+open+movie"), Link::Search);
        QCOMPARE(Link::fromUrl(u"https://www.youtube.com/results?search_query=blender+open+movie"_s).id, u"blender open movie"_s);
        QCOMPARE(kind("https://www.youtube.com/results?search_query="), Link::Web); // nothing to search: the browser
        QCOMPARE(Link::fromUrl(u"https://youtu.be/dQw4w9WgXcQ?t=1h2m3s"_s).seconds, 3723.0);
        QCOMPARE(kind("https://youtube.com/shorts/dQw4w9WgXcQ"), Link::Video);
        QVERIFY(Link::fromUrl(u"https://youtube.com/shorts/dQw4w9WgXcQ"_s).isShort);
        QCOMPARE(kind("https://www.youtube.com/playlist?list=PLabc_123"), Link::List);
        QCOMPARE(kind("https://www.youtube.com/@Blender"), Link::Handle);
        QCOMPARE(kind("https://www.youtube.com/channel/UCSMOQeBJ2RAnuFungnQOxLg"), Link::Channel);
        QCOMPARE(Link::fromUrl(u"https://www.youtube.com/redirect?event=x&q=https%3A%2F%2Fexample.com%2Fp%3Fa%3D1"_s).url, u"https://example.com/p?a=1"_s);
        QCOMPARE(kind("https://youtube.com.evil.example/watch?v=dQw4w9WgXcQ"), Link::Web); // only looks like it
        for (const char *bad : {"javascript:alert(1)", "file:///etc/passwd", "data:text/html,x", "https://youtube.com@evil.example/", "smb://x/y", ""})
            QVERIFY2(kind(bad) == Link::None || !Link::fromUrl(QString::fromLatin1(bad)).url.startsWith(u"file"_s), bad);
        QCOMPARE(kind("https://youtube.com@evil.example/"), Link::None);
    }
    void textInTheApp() // descriptions and comments, with real clicks
    {
        auto *p = w->watch();
        VideoInfo i = p->info();
        auto *d = p->description();
        QVERIFY(d->isVisible());
        d->setPlain(u"0:30 here"_s);
        d->setDuration(120);
        QTest::qWait(100);
        QPoint at = spot(d, u"0:30"_s);
        QMouseEvent move(QEvent::MouseMove, at, d->mapToGlobal(at), Qt::NoButton, Qt::NoButton, {});
        QCoreApplication::sendEvent(d, &move);
        QTest::mouseClick(d, Qt::LeftButton, {}, at);
        QTRY_VERIFY(qAbs(v()->position() - 30) < 2);
        p->showComments(true);
        QTest::qWait(200);
        for (auto *c : p->comments()->items())
            if (c->text()->plain().contains(u"1:18"_s)) {
                at = spot(c->text(), u"1:18"_s);
                QMouseEvent m2(QEvent::MouseMove, at, c->text()->mapToGlobal(at), Qt::NoButton, Qt::NoButton, {});
                QCoreApplication::sendEvent(c->text(), &m2);
                QTest::mouseClick(c->text(), Qt::LeftButton, {}, at);
                QTRY_VERIFY(qAbs(v()->position() - 78) < 2);
                return;
            }
        QFAIL("no comment with a time");
    }
    void links()
    {
        QCOMPARE(YouTube::parseLink(u"https://www.youtube.com/watch?list=abc&v=dQw4w9WgXcQ&t=4"_s), u"dQw4w9WgXcQ"_s);
        QCOMPARE(YouTube::parseLink(u"https://youtu.be/dQw4w9WgXcQ?si=x"_s), u"dQw4w9WgXcQ"_s);
        QCOMPARE(YouTube::parseLink(u"https://www.youtube.com/shorts/dQw4w9WgXcQ"_s), u"dQw4w9WgXcQ"_s);
        QVERIFY(YouTube::parseLink(u"how to fix a lathe"_s).isEmpty());
    }
    void network()
    {
        if (!qEnvironmentVariableIsSet("GLASSTUBE_NET"))
            QSKIP("set GLASSTUBE_NET to contact YouTube, SponsorBlock and Return YouTube Dislike");
        auto *search = w->findChild<QLineEdit *>();
        search->setText(u"https://youtu.be/dQw4w9WgXcQ"_s);
        Q_EMIT search->returnPressed();
        QCOMPARE(w->watch()->video().id, u"dQw4w9WgXcQ"_s);
        QTRY_VERIFY_WITH_TIMEOUT(!w->watch()->video().title.isEmpty(), 30000);
        qInfo() << w->watch()->video().title << w->watch()->video().channel << w->watch()->info().heights << w->watch()->info().codecs;
        QTRY_VERIFY_WITH_TIMEOUT(v()->position() > 1, 40000);
        QTRY_VERIFY_WITH_TIMEOUT(!w->watch()->dislikeButton()->text().isEmpty(), 15000);
        QList<Segment> segs; // this video may have none, so ask for one that has
        SponsorBlock::segments(u"9bZkp7q19f0"_s, w, [&](const QList<Segment> &s) { segs = s; });
        QTRY_VERIFY_WITH_TIMEOUT(!segs.isEmpty(), 15000);
        qInfo() << "dislikes" << w->watch()->dislikeButton()->text();
        for (const auto &s : segs)
            qInfo() << "segment" << s.category << s.action << s.start << s.end;
        if (const QString dir = qEnvironmentVariable("GLASSTUBE_SHOTS"); !dir.isEmpty()) {
            w->watch()->overlay()->wake();
            QTest::qWait(400);
            w->grab().save(dir + u"/real.png"_s);
        }
        auto *t = w->watch()->transcript();
        w->watch()->panel()->setCurrentWidget(t);
        QTRY_VERIFY_WITH_TIMEOUT(t->list()->count() > 10, 40000);
        qInfo() << "transcript" << t->list()->count() << t->list()->item(2)->text();

        QTemporaryDir dir;
        QStringList files;
        const auto run = [&](DownloadOptions o, const QString &ext) {
            o.folder = dir.path();
            auto *d = Library::self().download(w->watch()->video(), o);
            const bool ok = QTest::qWaitFor([d] { return d->state() == Download::Done || d->state() == Download::Failed; }, 120000);
            qInfo() << o.summary() << ok << d->state() << d->file() << QFileInfo(d->file()).size() << d->detail();
            files << d->file();
            return ok && d->state() == Download::Done && d->file().endsWith(ext) && QFileInfo(d->file()).size() > 100000;
        };
        DownloadOptions o;
        o.height = 360;
        QVERIFY(run(o, u".mp4"_s));
        o.container = u"webm"_s;
        QVERIFY(run(o, u".webm"_s));
        o.container = u"mkv"_s;
        o.codec = u"H.264"_s;
        o.subtitles = {u"en"_s};
        QVERIFY(run(o, u".mkv"_s));
        for (const char *a : {"m4a", "opus", "mp3"}) {
            DownloadOptions au;
            au.audioOnly = true;
            au.audioFormat = QString::fromLatin1(a);
            QVERIFY2(run(au, u"."_s + QString::fromLatin1(a)), a);
        }
        QVERIFY(QDir(dir.path()).entryList({u"*.part"_s}).isEmpty());
        for (const QString &f : std::as_const(files)) // none may remove another
            QVERIFY2(QFileInfo::exists(f), qPrintable(f));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), files.size()); // and nothing is left over
        if (const QString keep = qEnvironmentVariable("GLASSTUBE_SHOTS"); !keep.isEmpty()) {
            QProcess pr;
            pr.start(
                u"sh"_s,
                {u"-c"_s,
                 u"for f in \"$1\"/*; do echo \"$(basename \"$f\")\"; ffprobe -v error -show_entries stream=codec_name,codec_type,height -of csv=p=0 \"$f\" | tr '\\n' ' '; echo; done"_s,
                 u"sh"_s, dir.path()});
            pr.waitForFinished();
            qInfo().noquote() << pr.readAllStandardOutput();
        }
    }
    void shots()
    {
        const QString dir = qEnvironmentVariable("GLASSTUBE_SHOTS");
        if (dir.isEmpty())
            QSKIP("set GLASSTUBE_SHOTS");
        auto *o = w->watch()->overlay();
        key(Qt::Key_5);
        key(Qt::Key_C);
        QTest::qWait(700);
        auto *seek = o->findChild<SeekBar *>();
        QTest::mouseMove(seek, {seek->width() * 2 / 3, seek->height() / 2});
        QTest::mouseMove(seek, {seek->width() * 2 / 3 + 1, seek->height() / 2});
        QTest::qWait(300);
        w->grab().save(dir + u"/ctl_preview.png"_s);
        key(Qt::Key_Left);
        key(Qt::Key_Left);
        QTest::qWait(250);
        w->grab().save(dir + u"/ctl_skip.png"_s);
        QTest::qWait(900);
        auto *vol = o->findChild<OverlaySlider *>();
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(vol, &enter);
        key(Qt::Key_K);
        QTest::qWait(220);
        w->grab().save(dir + u"/ctl_paused.png"_s);
    }
};

int main(int argc, char **argv)
{
    VideoSurface::useDesktopGL();
    QApplication app(argc, argv);
    Engine::setSampleMode(true);
    PlayerTest t;
    return QTest::qExec(&t, argc, argv);
}
#include "player_test.moc"
