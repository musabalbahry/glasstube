// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

// Motion and timed comments, measured.
#include "app/MainWindow.h"
#include "app/TabPage.h"
#include "cards/VideoDelegate.h"
#include "cards/VideoView.h"
#include "comments/CommentItem.h"
#include "comments/CommentsPanel.h"
#include "media/VideoSurface.h"
#include "player/PlayerOverlay.h"
#include "player/SeekBar.h"
#include "settings/Settings.h"
#include "theme/FrameClock.h"
#include "theme/Hero.h"
#include "theme/Motion.h"
#include "theme/Spring.h"
#include "watch/WatchPage.h"
#include "widgets/SmoothScroll.h"
#include "youtube/Engine.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QPainter>
#include <QScrollBar>
#include <QSettings>
#include <QTest>
#include <QToolButton>
#include <QWheelEvent>

#include <clocale>
using namespace Qt::StringLiterals;

class MotionTest : public QObject
{
    Q_OBJECT
    MainWindow *w = nullptr;
    QString shots = qEnvironmentVariable("GLASSTUBE_SHOTS");
    void shot(const QString &n)
    {
        if (!shots.isEmpty())
            w->grab().save(shots + u"/m_"_s + n + u".png"_s);
    }
    VideoView *cards()
    {
        for (auto *v : w->page()->currentWidget()->findChildren<VideoView *>())
            if (v->isVisible() && v->model()->rowCount() > 3)
                return v;
        return nullptr;
    }

private Q_SLOTS:
    void initTestCase()
    {
        std::setlocale(LC_NUMERIC, "C");
        SmoothScroll::install();
        w = new MainWindow(qEnvironmentVariable("GLASSTUBE_CLIP"), true);
        w->resize(1400, 900);
        w->show();
        QVERIFY(QTest::qWaitForWindowActive(w));
    }
    void cleanupTestCase() { delete w; }

    void springs()
    {
        Spring s(0, 260, 26);
        s.target = 1;
        double t = 0, most = 0, last = 0;
        bool jumped = false;
        while (s.step(0.01) && t < 5) {
            t += 0.01;
            most = qMax(most, s.value);
            jumped |= qAbs(s.value - last) > 0.2;
            last = s.value;
            if (t > 0.1 && t < 0.111)
                s.target = 0.5; // changes its mind without a jump
        }
        QVERIFY(t < 2);
        QVERIFY(!jumped);
        QCOMPARE(s.value, 0.5);
        Spring late(0, 700, 34); // one long frame must not make it explode
        late.target = 1;
        late.step(0.5);
        QVERIFY(qAbs(late.value) < 2);
    }
    void scrolling()
    {
        w->page()->goSection(u"Home"_s);
        QTRY_VERIFY(cards());
        auto *v = cards();
        QTRY_VERIFY(v->verticalScrollBar()->maximum() > 600);
        auto *bar = v->verticalScrollBar();
        bar->setValue(0);
        const QPointF at = v->viewport()->rect().center();
        const auto wheel = [&](int d) {
            QWheelEvent e(at, v->viewport()->mapToGlobal(at), {}, {0, d}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(v->viewport(), &e);
        };
        wheel(-120);
        QSet<int> seen;
        QList<int> all;
        for (int i = 0; i < 60; ++i) {
            QTest::qWait(8);
            seen << bar->value();
            all << bar->value();
        }
        QVERIFY2(seen.size() > 8, qPrintable(QString::number(seen.size())));
        for (qsizetype i = 1; i < all.size(); ++i)
            QVERIFY2(all[i] >= all[i - 1] - 1, "moved backwards");
        QVERIFY(bar->value() > 60);
        for (int i = 0; i < 80; ++i)
            wheel(-120);
        QTRY_VERIFY_WITH_TIMEOUT(!FrameClock::self().running(bar), 4000); // and comes to rest at the end
        QCOMPARE(bar->value(), bar->maximum());
        bar->setValue(0);
    }
    void cardsRise()
    {
        auto *v = cards();
        QVERIFY(v);
        QTest::qWait(1200);
        const QModelIndex i = v->model()->index(1, 0);
        const auto over = [v](const QModelIndex &x) { // sent straight to the list: there is no real pointer here
            const QPointF at = v->visualRect(x).center();
            QMouseEvent e(QEvent::MouseMove, at, v->viewport()->mapToGlobal(at), Qt::NoButton, Qt::NoButton, {});
            QCoreApplication::sendEvent(v->viewport(), &e);
        };
        over(i);
        QTRY_VERIFY(v->lift(i) > 0.9);
        shot(u"lift"_s);
        over(v->model()->index(2, 0));
        QTRY_VERIFY(v->lift(i) < 0.05);
        // nothing keeps running once everything is still
        QTRY_VERIFY_WITH_TIMEOUT(!FrameClock::self().running(v), 6000);
    }
    // The risen card is larger, but never so large that it lies over a neighbour's picture or words or sticks out
    // of the view; a card at an edge grows less on that side, and is not pushed over the next card instead.
    void risenCardKeepsToItsSpace()
    {
        auto *v = cards();
        QVERIFY(v);
        const QRect port = v->viewport()->rect();
        const auto content = [](const QRect &item) { return QRectF(item).adjusted(8, 8, -8, -8); }; // picture and words
        int tried = 0;
        for (int row = 0; row < v->model()->rowCount(); ++row) {
            const QRect item = v->visualRect(v->model()->index(row, 0));
            if (!port.contains(item))
                continue;
            const VideoDelegate::Lift lift = VideoDelegate::lifted(v->layout(), item, port);
            QVERIFY2(lift.grow > 0.03 && lift.grow <= 0.07 + 1e-9, qPrintable(u"card %1 grows by %2"_s.arg(row).arg(lift.grow)));
            const double s = 1 + lift.grow;
            const QPointF c = QRectF(item).center() + lift.shift;
            const QRectF was = content(item);
            const QRectF grown(c.x() + (was.left() - QRectF(item).center().x()) * s, c.y() + (was.top() - QRectF(item).center().y()) * s, was.width() * s,
                               was.height() * s);
            QVERIFY2(QRectF(port).adjusted(-0.5, -0.5, 0.5, 0.5).contains(grown), qPrintable(u"card %1 leaves the view"_s.arg(row)));
            for (int other = 0; other < v->model()->rowCount(); ++other)
                if (other != row)
                    QVERIFY2(!grown.intersects(content(v->visualRect(v->model()->index(other, 0)))),
                             qPrintable(u"card %1 lies over card %2"_s.arg(row).arg(other)));
            QVERIFY(QRectF(VideoDelegate::liftedThumbRect(v->layout(), item, port)).width() > VideoDelegate::thumbRect(v->layout(), item).width());
            ++tried;
        }
        QVERIFY(tried > 3);
        // rows in a list keep the small lift
        QCOMPARE(VideoDelegate::lifted(VideoView::Compact, QRect(0, 0, 400, 90), QRect(0, 0, 400, 900)).grow, 0.022);
    }

    void heroGrows()
    {
        auto *v = cards();
        const QModelIndex i = v->model()->index(0, 0);
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, v->visualRect(i).center());
        QTRY_VERIFY(w->watch());
        QTRY_VERIFY(w->findChild<Hero *>());
        QTest::qWait(90);
        shot(u"hero1"_s);
        QTest::qWait(130);
        shot(u"hero2"_s);
        QTRY_VERIFY_WITH_TIMEOUT(w->watch()->surface()->position() > 0.3, 6000);
        QTRY_VERIFY_WITH_TIMEOUT(!w->findChild<Hero *>(), 4000); // and gets out of the way
        shot(u"hero3"_s);
    }
    void timedComments()
    {
        auto *p = w->watch();
        QVERIFY(p);
        auto *c = p->findChild<CommentsPanel *>();
        QVERIFY(c);
        double at = -1;
        CommentItem *said = nullptr;
        const auto items = c->items();
        for (auto *i : items)
            for (double t : i->times())
                if (t > 3 && (at < 0 || t < at)) {
                    at = t;
                    said = i;
                }
        QVERIFY2(said, "no comment with a time");
        QToolButton *timed = nullptr;
        for (auto *b : c->findChildren<QToolButton *>())
            if (b->text() == u"Timed"_s)
                timed = b;
        QVERIFY(timed);
        QVERIFY(!timed->isHidden());
        timed->setChecked(true);
        for (auto *i : items)
            QCOMPARE(!i->isHidden(), !i->times().isEmpty());
        timed->setChecked(false);
        for (auto *i : items)
            QVERIFY(!i->isHidden());
        p->surface()->seek(at);
        QTRY_VERIFY(qAbs(p->surface()->position() - at) < 3);
        const QImage before = p->overlay()->grab().toImage();
        p->overlay()->toggleTimed();
        QTest::qWait(900);
        shot(u"timed"_s);
        p->overlay()->toggleTimed();
    }
    void pacing()
    {
        // While a card lifts and a list glides, how evenly do frames come?
        w->page()->goSection(u"Home"_s);
        QTRY_VERIFY(cards());
        auto *v = cards();
        QTest::qWait(1500);
        QObject owner;
        QList<double> gaps;
        FrameClock::self().run(&owner, [&gaps](double dt) {
            gaps << dt * 1000;
            return gaps.size() < 200;
        });
        const QPointF at = v->viewport()->rect().center();
        for (int k = 0; gaps.size() < 200 && k < 400; ++k) {
            if (k % 12 == 0) {
                QWheelEvent e(at, v->viewport()->mapToGlobal(at), {}, {0, (k / 100) % 2 ? 120 : -120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(v->viewport(), &e);
            }
            QTest::qWait(10);
        }
        std::sort(gaps.begin(), gaps.end());
        qInfo("frame gaps while scrolling: median %.1f ms, 95th %.1f ms, worst %.1f ms", gaps[gaps.size() / 2], gaps[gaps.size() * 95 / 100], gaps.last());
        QVERIFY(gaps[gaps.size() / 2] < 25);
    }
    void watchPanelPacing()
    {
        // The Next list beside a playing video: how evenly does it move, and how evenly is it painted?
        if (!w->watch()) { // run alone: open the first video on Home
            w->page()->goSection(u"Home"_s);
            QTRY_VERIFY(cards());
            auto *v = cards();
            QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, v->visualRect(v->model()->index(0, 0)).center());
            QTRY_VERIFY(w->watch());
            QTRY_VERIFY_WITH_TIMEOUT(w->watch()->surface()->position() > 0.3, 6000);
        }
        auto *p = w->watch();
        QVERIFY(p);
        QTest::qWait(1500);
        VideoView *list = nullptr;
        for (auto *v : p->findChildren<VideoView *>())
            if (v->isVisible() && v->verticalScrollBar()->maximum() > 300)
                list = v;
        QVERIFY2(list, "no scrollable list beside the video");
        struct Paints : QObject
        {
            QElapsedTimer clock;
            QList<qint64> at;
            QList<int> pos;
            QScrollBar *bar = nullptr;
            bool eventFilter(QObject *, QEvent *e) override
            {
                if (e->type() == QEvent::Paint) {
                    at << clock.nsecsElapsed();
                    pos << bar->value();
                }
                return false;
            }
        } paints;
        paints.bar = list->verticalScrollBar();
        list->viewport()->installEventFilter(&paints);
        const auto measure = [&](bool playing) {
            p->surface()->setPaused(!playing);
            QTest::qWait(600);
            auto *bar = list->verticalScrollBar();
            bar->setValue(0);
            QTest::qWait(200);
            QObject owner;
            QList<double> ticks;
            FrameClock::self().run(&owner, [&ticks](double dt) {
                ticks << dt * 1000;
                return ticks.size() < 240;
            });
            paints.at.clear();
            paints.pos.clear();
            paints.clock.start();
            const QPointF c = list->viewport()->rect().center();
            for (int k = 0; ticks.size() < 240 && k < 600; ++k) {
                if (k % 14 == 0) {
                    const int d = (k / 140) % 2 ? 120 : -120;
                    QWheelEvent e(c, list->viewport()->mapToGlobal(c), {}, {0, d}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                    QCoreApplication::sendEvent(list->viewport(), &e);
                }
                QTest::qWait(8);
            }
            QList<double> gaps;
            for (qsizetype i = 1; i < paints.at.size(); ++i)
                gaps << (paints.at[i] - paints.at[i - 1]) / 1e6;
            const auto stats = [](QList<double> v) {
                if (v.isEmpty())
                    return u"none"_s;
                std::sort(v.begin(), v.end());
                return u"median %1 ms, 95th %2 ms, worst %3 ms (%4)"_s.arg(v[v.size() / 2], 0, 'f', 1)
                    .arg(v[v.size() * 95 / 100], 0, 'f', 1).arg(v.last(), 0, 'f', 1).arg(v.size());
            };
            qInfo("%s: clock ticks %s", playing ? "playing" : "paused", qPrintable(stats(ticks)));
            qInfo("%s: list paints %s", playing ? "playing" : "paused", qPrintable(stats(gaps)));
            // how far it moves from one painted frame to the next: a jolt is a step far from its neighbours'
            int moving = 0, jolts = 0;
            for (qsizetype i = 2; i + 1 < paints.pos.size(); ++i) {
                const int a = paints.pos[i - 1] - paints.pos[i - 2], b = paints.pos[i] - paints.pos[i - 1], c = paints.pos[i + 1] - paints.pos[i];
                if (qAbs(b) < 3)
                    continue;
                ++moving;
                const double around = (a + c) / 2.0;
                if (qAbs(b - around) > qMax(3.0, qAbs(around) * 0.5))
                    ++jolts;
            }
            qInfo("%s: %d moving frames, %d jolts", playing ? "playing" : "paused", moving, jolts);
            QVERIFY2(moving > 50 && jolts * 10 < moving, "the list should glide evenly");
        };
        measure(true);
        measure(false);
        list->viewport()->removeEventFilter(&paints);
        p->surface()->setPaused(false);
    }
    void noMotion()
    {
        auto g = KSharedConfig::openConfig(u"kdeglobals"_s)->group(u"KDE"_s);
        g.writeEntry("AnimationDurationFactor", 0.0);
        QCOMPARE(FrameClock::speed(), 0.0);
        auto *v = cards();
        v->verticalScrollBar()->setValue(0);
        QTest::qWait(100);
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, v->visualRect(v->model()->index(3, 0)).center());
        QTRY_VERIFY(w->watch());
        QTest::qWait(60);
        QVERIFY(!w->findChild<Hero *>());
        g.deleteEntry("AnimationDurationFactor");
    }
    void animationsSetting()
    {
        // Settings, Animations off: nothing glides or grows, whatever Plasma says
        Settings::Look::animations.set(false);
        QCOMPARE(FrameClock::speed(), 0.0);
        QCOMPARE(Motion::ms(300), 0);
        w->page()->goSection(u"Home"_s);
        QTRY_VERIFY(cards());
        auto *v = cards();
        auto *bar = v->verticalScrollBar();
        QTRY_VERIFY(bar->maximum() > 600);
        bar->setValue(0);
        const QPointF at = v->viewport()->rect().center();
        QWheelEvent e(at, v->viewport()->mapToGlobal(at), {}, {0, -120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(v->viewport(), &e);
        const int jumped = bar->value();
        QVERIFY2(jumped > 0, "the wheel step should land at once");
        QVERIFY(!FrameClock::self().running(bar));
        QTest::qWait(150);
        QCOMPARE(bar->value(), jumped);
        // and Smooth scrolling off alone: the step jumps, other motion stays
        Settings::Look::animations.set(true);
        Settings::Look::smoothScrolling.set(false);
        bar->setValue(0);
        QCoreApplication::sendEvent(v->viewport(), &e);
        QVERIFY(bar->value() > 0);
        QVERIFY(!FrameClock::self().running(bar));
        QVERIFY(FrameClock::speed() > 0);
        Settings::Look::smoothScrolling.reset();
        Settings::Look::animations.reset();
    }
};

int main(int argc, char **argv)
{
    VideoSurface::useDesktopGL();
    QApplication app(argc, argv);
    Engine::setSampleMode(true);
    MotionTest t;
    return QTest::qExec(&t, argc, argv);
}
#include "motion_test.moc"
