// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

// Every page and dialog at every size: nothing clipped, overlapping, cut off or unreachable.
#include "app/MainWindow.h"
#include "app/Shell.h"
#include "app/TabPage.h"
#include "downloads/DownloadDialog.h"
#include "media/VideoSurface.h"
#include "player/OverlayButton.h"
#include "player/PlayerOverlay.h"
#include "sample/Sample.h"
#include "settings/Settings.h"
#include "shorts/ShortsView.h"
#include "theme/FrameClock.h"
#include "theme/Glass.h"
#include "theme/Spring.h"
#include "watch/WatchPage.h"
#include "widgets/Divider.h"
#include "widgets/FlowLayout.h"
#include "widgets/RichText.h"
#include "youtube/Engine.h"

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QScrollBar>
#include <QTabWidget>
#include <QTabBar>
#include <QTest>
#include <QToolBar>

#include <KWindowEffects>

#include <clocale>
using namespace Qt::StringLiterals;

class LayoutTest : public QObject
{
    Q_OBJECT
    MainWindow *w = nullptr;
    QString shots = qEnvironmentVariable("GLASSTUBE_SHOTS");

    static QString describe(const QWidget *x)
    {
        QString t = QString::fromLatin1(x->metaObject()->className());
        if (auto *b = qobject_cast<const QAbstractButton *>(x))
            t += u"(“%1” %2)"_s.arg(b->text(), b->toolTip());
        if (auto *l = qobject_cast<const QLabel *>(x))
            t += u"(“%1”)"_s.arg(l->text().left(30));
        return t;
    }
    static bool insideScroll(const QWidget *x, const QWidget *top)
    {
        for (const QWidget *p = x->parentWidget(); p && p != top; p = p->parentWidget())
            if (qobject_cast<const QAbstractScrollArea *>(p))
                return true;
        return false;
    }
    /// Problems in everything visible under `top`.
    QStringList problems(QWidget *top)
    {
        QStringList out;
        const QRect all(top->mapToGlobal(QPoint()), top->size());
        const auto list = top->findChildren<QWidget *>();
        QList<QPair<QWidget *, QRect>> solid;
        for (QWidget *x : list) {
            if (!x->isVisible() || x->window() != top->window() || x->width() <= 1 || x->height() <= 1)
                continue;
            const QRect r(x->mapToGlobal(QPoint()), x->size());
            const bool control = qobject_cast<QAbstractButton *>(x) || qobject_cast<QLineEdit *>(x) || qobject_cast<QComboBox *>(x);
            if (control && !insideScroll(x, top)) {
                // Shown, but not where it can be seen and clicked?
                QRect seen = r;
                for (QWidget *p = x->parentWidget(); p && p != top->window()->parentWidget(); p = p->parentWidget()) {
                    seen &= QRect(p->mapToGlobal(QPoint()), p->size());
                    if (p == top)
                        break;
                }
                if (seen.width() < r.width() - 2 || seen.height() < r.height() - 2) {
                    if (!qobject_cast<QTabBar *>(x->parentWidget()) && !(x->parentWidget() && qobject_cast<QTabBar *>(x->parentWidget()->parentWidget())))
                        out << u"clipped: %1 shows %2x%3 of %4x%5"_s.arg(describe(x)).arg(seen.width()).arg(seen.height()).arg(r.width()).arg(r.height());
                }
                solid << qMakePair(x, r);
            }
            if (auto *l = qobject_cast<QLabel *>(x); l && !l->wordWrap() && !l->text().isEmpty() && l->textFormat() != Qt::RichText && !insideScroll(x, top)) {
                const int need = l->fontMetrics().horizontalAdvance(l->text().section('\n'_L1, 0, 0));
                if (!Qt::mightBeRichText(l->text()) && need > l->width() + 2 && !l->text().endsWith(u"…"_s))
                    out << u"cut off: %1 needs %2, has %3"_s.arg(describe(l)).arg(need).arg(l->width());
            }
            if (auto *s = qobject_cast<QAbstractScrollArea *>(x);
                s && s->horizontalScrollBar()->maximum() > 4 && s->horizontalScrollBarPolicy() != Qt::ScrollBarAlwaysOff)
                out << u"scrolls sideways: "_s + describe(x);
            bool passing = false; // Shorts before and after the one shown wait outside on purpose
            for (QWidget *p = x; p && p != top; p = p->parentWidget())
                passing |= p->inherits("ShortCell") != 0;
            if (!passing && !insideScroll(x, top) && !all.contains(r.center()))
                out << u"outside: "_s + describe(x);
        }
        for (qsizetype i = 0; i < solid.size(); ++i)
            for (qsizetype k = i + 1; k < solid.size(); ++k) {
                QWidget *a = solid[i].first, *b = solid[k].first;
                if (a->isAncestorOf(b) || b->isAncestorOf(a))
                    continue;
                const QRect o = solid[i].second & solid[k].second;
                const bool overlay = qobject_cast<OverlayButton *>(a) || qobject_cast<OverlayButton *>(b);
                const bool drawer = m_drawer;
                if (o.width() > 3 && o.height() > 3 && !drawer && (!overlay || (qobject_cast<OverlayButton *>(a) && qobject_cast<OverlayButton *>(b))))
                    out << u"overlap: %1 / %2 by %3x%4"_s.arg(describe(a), describe(b)).arg(o.width()).arg(o.height());
            }
        return out;
    }
    bool m_drawer = false;
    QStringList m_bad;
    /// Every page at the wide sizes, for looking at.
    void shoot(int W, int H, const QString &what)
    {
        const bool wide = (W == 3440 && H == 1370) || (W == 2560 && H == 1080) || (W == 1920 && H == 900);
        if (shots.isEmpty() || !wide)
            return;
        QTest::qWait(700); // pictures and springs
        QString name = what;
        name.replace(u':', u'-').replace(u' ', u'-');
        w->grab().save(shots + u"/%1x%2_%3.png"_s.arg(W).arg(H).arg(name));
    }
    void check(const QString &what, QWidget *top)
    {
        const auto p = problems(top);
        for (const QString &x : p)
            m_bad << what + u": "_s + x;
    }

private Q_SLOTS:
    void initTestCase()
    {
        std::setlocale(LC_NUMERIC, "C");
        w = new MainWindow(qEnvironmentVariable("GLASSTUBE_CLIP"), true);
        w->resize(1200, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowActive(w));
    }
    void cleanupTestCase() { delete w; }

    // KWin 6.8 tells the app it can blur a moment after the app connects; the window is built before that (#8).
    void glassWhereTheCompositorBlurs()
    {
        QTRY_VERIFY_WITH_TIMEOUT(KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind), 3000);
        QVERIFY(Glass::of(w) && Glass::of(w)->active());
        QVERIFY(w->testAttribute(Qt::WA_TranslucentBackground));
    }

    void matrix_data()
    {
        QTest::addColumn<int>("W");
        QTest::addColumn<int>("H");
        for (int width : {360, 480, 640, 840, 960, 1200, 1366, 1600, 1920, 2560, 3440})
            for (int height : {300, 420, 600, 900, 1440})
                QTest::addRow("%dx%d", width, height) << width << height;
        QTest::addRow("ultrawide") << 3440 << 1370;
        QTest::addRow("ultrawide-small") << 2560 << 1080;
        QTest::addRow("portrait") << 1080 << 1920;
        QTest::addRow("square") << 1000 << 1000;
    }
    void matrix()
    {
        QFETCH(int, W);
        QFETCH(int, H);
        m_bad.clear();
        w->resize(W, H);
        QTRY_COMPARE_WITH_TIMEOUT(w->size(), QSize(W, H), 3000);
        QTRY_VERIFY(!FrameClock::self().running(w->findChild<Shell *>())); // the sidebar has settled
        for (const char *s : {"Home", "Subscriptions", "Shorts", "Transcripts", "Comments", "Explore", "Channels", "Playlists",
                              "Playlist:Workshop ideas", "History", "Queue", "Downloads", "Search:lathe", "Channel:Field Notes"}) {
            w->page()->goSection(QString::fromLatin1(s));
            QTest::qWait(qstrcmp(s, "Shorts") == 0 ? 900 : W == 360 || W == 1920 ? 60 : 25);
            check(QString::fromLatin1(s), w);
            shoot(W, H, QString::fromLatin1(s));
        }
        w->page()->goSection(u"Settings"_s);
        QTest::qWait(150);
        shoot(W, H, u"Settings"_s);
        w->openVideo(Sample::section(u"Home"_s)[0], false);
        QTest::qWait(120);
        w->watch()->overlay()->wake();
        w->watch()->surface()->setPaused(true);
        QTest::qWait(120);
        const bool cramped = H < 420;
        for (int tab = 0; tab < w->watch()->panel()->count() && !cramped; ++tab) {
            w->watch()->panel()->setCurrentIndex(tab);
            QTest::qWait(20);
            check(u"watch tab %1"_s.arg(tab), w);
        }
        for (bool talk : {true, false}) {
            w->watch()->showComments(talk);
            QTest::qWait(25);
            if (!cramped)
                check(talk ? u"comments open"_s : u"comments closed"_s, w);
            shoot(W, H, talk ? u"watch-comments"_s : u"watch"_s);
        }
        // the whole picture with its controls is always visible
        const QRect v(w->watch()->surface()->mapTo(w, QPoint()), w->watch()->surface()->size());
        if (!w->rect().contains(v))
            m_bad << u"video outside the window"_s;
        if (v.width() < qMin(W, 280) || v.height() < qMin(H / 4, 90))
            m_bad << u"video too small: %1x%2"_s.arg(v.width()).arg(v.height());
        if (!shots.isEmpty())
            w->grab().save(shots + u"/l_%1x%2.png"_s.arg(W).arg(H));
        // theater too
        w->toggleTheater();
        QTest::qWait(60);
        if (w->watch()->pulled() >= 0) {
            w->watch()->revealPanels();
            QTRY_VERIFY(w->watch()->pulled() > 0.999 || !w->watch()->findChild<QTabWidget *>() || w->watch()->pulled() == 0);
            QTest::qWait(60);
        }
        check(u"theater"_s, w);
        shoot(W, H, u"theater"_s);
        w->toggleTheater();
        w->page()->back();
        m_bad.removeDuplicates();
        if (!m_bad.isEmpty())
            QFAIL(qPrintable(u"%1 problems\n"_s.arg(m_bad.size()) + m_bad.mid(0, 8).join('\n'_L1)));
    }
    // Ultrawide: the information sits exactly under the video, and the panels take what it leaves.
    void ultrawideWatch()
    {
        w->resize(3440, 1370);
        QTRY_COMPARE(w->size(), QSize(3440, 1370));
        w->openVideo(Sample::section(u"Home"_s)[0], false);
        auto *p = w->watch();
        p->surface()->setPaused(true);
        p->showComments(true);
        QTest::qWait(600);
        const QRect video = p->surface()->geometry();
        QWidget *info = p->description()->parentWidget();
        while (info && !qobject_cast<QAbstractScrollArea *>(info))
            info = info->parentWidget();
        QVERIFY(info);
        QCOMPARE(info->x(), video.x());
        QCOMPARE(info->width(), video.width());
        QVERIFY(video.height() > p->height() * 7 / 10);
        QVERIFY(p->panel()->width() > 500);
        w->page()->back();
    }
    // Dragging the edge of the panels changes their width; a double click gives the usual one back.
    void dividers()
    {
        w->resize(3440, 1370);
        QTRY_COMPARE(w->size(), QSize(3440, 1370));
        w->openVideo(Sample::section(u"Home"_s)[0], false);
        auto *p = w->watch();
        p->surface()->setPaused(true);
        p->showComments(true);
        QTest::qWait(600);
        const int usual = p->surface()->width();
        const int right = p->panel()->geometry().right();
        Divider *edge = nullptr;
        for (auto *d : p->findChildren<Divider *>())
            if (d->isVisible() && d->x() < p->panel()->x() && d->geometry().left() >= p->surface()->geometry().right())
                if (!edge || d->x() < edge->x())
                    edge = d;
        QVERIFY(edge);
        Q_EMIT edge->dragged(p->mapToGlobal(QPoint(right - 1700, 400)));
        QTest::qWait(100);
        QVERIFY(p->surface()->width() < usual);
        Q_EMIT edge->reset();
        QTest::qWait(100);
        QCOMPARE(p->surface()->width(), usual);
        w->page()->back();
    }
    // A panel goes to a window of its own and comes back, also when its tab is closed meanwhile.
    void popOutPanels()
    {
        w->resize(1600, 900);
        w->openVideo(Sample::section(u"Home"_s)[0], false);
        auto *p = w->watch();
        p->surface()->setPaused(true);
        p->showComments(true);
        QTest::qWait(300);
        QWidget *comments = reinterpret_cast<QWidget *>(p->comments());
        p->popOut(comments);
        QVERIFY(p->poppedOut(comments));
        QVERIFY(comments->window() != w);
        QVERIFY(comments->isVisible());
        QVERIFY(p->commentsShown());
        QTest::qWait(200);
        m_bad.clear();
        check(u"popped out"_s, w);
        QVERIFY2(m_bad.isEmpty(), qPrintable(m_bad.join('\n'_L1)));
        comments->window()->close();
        QVERIFY(!p->poppedOut(comments));
        QCOMPARE(comments->window(), w);
        p->popOut(comments);
        p->showComments(false);
        QVERIFY(!p->poppedOut(comments));
        w->page()->back();
    }
    void shortsArrows()
    {
        w->resize(1600, 900);
        w->page()->goSection(u"Shorts"_s);
        QTest::qWait(600);
        auto *s = w->page()->currentWidget()->findChild<ShortsView *>();
        QVERIFY(s);
        QAbstractButton *up = nullptr, *down = nullptr;
        for (auto *b : s->findChildren<QAbstractButton *>()) {
            if (b->toolTip() == u"Previous Short"_s)
                up = b;
            if (b->toolTip() == u"Next Short"_s)
                down = b;
        }
        QVERIFY(up && down && up->isVisible() && down->isVisible());
        QVERIFY(!up->isEnabled());
        down->click();
        QTRY_VERIFY(up->isEnabled());
        up->click();
        QTRY_VERIFY(!up->isEnabled());
    }
    void sidebar()
    {
        auto *sh = w->findChild<Shell *>();
        w->resize(1300, 800);
        QTRY_COMPARE(sh->size(), Metrics::Wide);
        QCOMPARE(sh->side(), Shell::Full);
        w->resize(1000, 800);
        QTRY_COMPARE(sh->size(), Metrics::Medium);
        QCOMPARE(sh->side(), Shell::Icons);
        w->resize(700, 800);
        QTRY_COMPARE(sh->size(), Metrics::Compact);
        QCOMPARE(sh->side(), Shell::Hidden);
        sh->toggle();
        QCOMPARE(sh->side(), Shell::Drawer);
        QTest::qWait(600);
        sh->closeDrawer();
        QCOMPARE(sh->side(), Shell::Hidden);
        w->resize(1300, 800); // and back, as it was
        QTRY_COMPARE(sh->side(), Shell::Full);
        sh->toggle(); // a choice at this size stays at this size
        QCOMPARE(sh->side(), Shell::Icons);
        w->resize(700, 800);
        QTRY_COMPARE(sh->side(), Shell::Hidden);
        w->resize(1300, 800);
        QTRY_COMPARE(sh->side(), Shell::Icons);
        sh->toggle();
        sh->toggle();
        QCOMPARE(sh->side(), Shell::Full);
    }
    void resizeWhilePlaying()
    {
        w->resize(1200, 800);
        w->openVideo(Sample::section(u"Home"_s)[1], false);
        auto *s = w->watch()->surface();
        s->setPaused(false);
        QTRY_VERIFY_WITH_TIMEOUT(s->position() > 0.5, 6000);
        QWindow *win = w->windowHandle();
        const double before = s->position();
        QElapsedTimer t;
        t.start();
        for (int k = 0; k <= 60; ++k) {
            w->resize(360 + k * 50, 400 + k * 12);
            QTest::qWait(16);
        }
        for (int k = 60; k >= 0; --k) {
            w->resize(360 + k * 50, 400 + k * 12);
            QTest::qWait(16);
        }
        const double real = t.elapsed() / 1000.0;
        qInfo("resized 122 times in %.1f s; the video moved %.1f s", real, s->position() - before);
        QCOMPARE(w->windowHandle(), win);
        QVERIFY(w->watch()->surface() == s);
        QVERIFY2(s->position() - before > real * 0.85, "playback stalled while resizing");
        w->page()->back();
    }
    void dialogs()
    {
        for (const QSize &s : {QSize(360, 400), QSize(640, 480), QSize(1400, 900)}) {
            w->resize(s);
            QTest::qWait(120);
            m_bad.clear();
            DownloadDialog::ask(Sample::section(u"Home"_s)[0], w);
            auto *d = w->findChild<DownloadDialog *>();
            QVERIFY(d);
            QTest::qWait(200);
            check(u"download"_s, d);
            QVERIFY2(m_bad.isEmpty(), qPrintable(m_bad.join('\n'_L1)));
            d->reject();
            QTest::qWait(50);
        }
    }
    void largeTextAndMirrored()
    {
        const QFont was = QApplication::font();
        QFont big = was;
        big.setPointSizeF(was.pointSizeF() * 1.5);
        QApplication::setFont(big);
        for (int W : {480, 960, 1600}) {
            w->resize(W, 800);
            QTest::qWait(1000);
            m_bad.clear();
            for (const char *s : {"Home", "Channels", "History", "Search:lathe"}) {
                w->page()->goSection(QString::fromLatin1(s));
                QTest::qWait(60);
                check(u"large text "_s + QString::fromLatin1(s), w);
            }
            if (!m_bad.isEmpty())
                qWarning("%d: %s", W, qPrintable(m_bad.mid(0, 5).join('\n'_L1)));
            QVERIFY(m_bad.isEmpty());
        }
        QApplication::setFont(was);
        QApplication::setLayoutDirection(Qt::RightToLeft);
        for (int W : {480, 1200}) {
            w->resize(W, 800);
            QTest::qWait(300);
            m_bad.clear();
            w->page()->goSection(u"Home"_s);
            QTest::qWait(100);
            check(u"mirrored"_s, w);
            if (!shots.isEmpty())
                w->grab().save(shots + u"/l_rtl%1.png"_s.arg(W));
            QVERIFY2(m_bad.isEmpty(), qPrintable(m_bad.join('\n'_L1)));
        }
        QApplication::setLayoutDirection(Qt::LeftToRight);
    }
};

int main(int argc, char **argv)
{
    VideoSurface::useDesktopGL();
    QApplication app(argc, argv);
    Engine::setSampleMode(true);
    LayoutTest t;
    return QTest::qExec(&t, argc, argv);
}
#include "layout_test.moc"
