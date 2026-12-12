// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "player/PlayerOverlay.h"

#include "media/Screenshot.h"
#include "media/Thumbnails.h"
#include "media/VideoSurface.h"
#include "model/Duration.h"
#include "player/OverlayButton.h"
#include "player/OverlaySlider.h"
#include "player/OverlayStyle.h"
#include "player/PicturePanel.h"
#include "player/PipWindow.h"
#include "player/SeekBar.h"
#include "settings/Settings.h"
#include "sponsorblock/SponsorBlock.h"
#include "theme/FrameClock.h"
#include "theme/Glyphs.h"
#include "theme/Motion.h"
#include "youtube/YouTube.h"

#include <QContextMenuEvent>
#include <QCursor>
#include <QDateTime>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWindow>

#include <cmath>
#include <utility>
using namespace Qt::StringLiterals;
using OverlayStyle::ink;
using OverlayStyle::pill;

PlayerOverlay::PlayerOverlay(VideoSurface *video)
    : QWidget(video)
    , m_video(video)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    createControls();
    createOffer();
    connectControls();
    connectSeekPreview();
    connect(m_video, &VideoSurface::positionChanged, this, &PlayerOverlay::followPosition);
    connect(m_video, &VideoSurface::stateChanged, this, &PlayerOverlay::sync);

    connect(&Thumbnails::self(), &Thumbnails::arrived, this, [this] {
        if (m_seek->hoverTime() >= 0)
            update();
    });
    for (QObject *o : std::initializer_list<QObject *> {m_mute, m_volume})
        o->installEventFilter(this);
    for (QWidget *w : {static_cast<QWidget *>(m_seek), static_cast<QWidget *>(m_volume)})
        w->installEventFilter(this);
    setUpTimers();
    setUpAnimations();
    m_showTimed = Settings::Player::timedComments.get();
    setAutoplay(Settings::Player::autoplay.get());
    setModes(false, false);
    setPip(false);
    sync();
    wake();
}

void PlayerOverlay::createControls()
{
    m_seek = new SeekBar(&m_fade, this);
    m_prev = button(tr("Previous (Shift+P)"), OverlayButton::themed([] { return Glyphs::theme("media-skip-backward"); }));
    m_play = button({}, OverlayButton::themed([this] {
                        return Glyphs::theme(m_video->ended() ? "view-refresh" : m_video->paused() ? "media-playback-start" : "media-playback-pause");
                    }));
    m_next = button(tr("Next (Shift+N)"), OverlayButton::themed([] { return Glyphs::theme("media-skip-forward"); }));
    m_mute
        = button({}, OverlayButton::themed([this] {
                     const int v = m_video->muted() ? 0 : m_video->volume();
                     return Glyphs::theme(v == 0 ? "audio-volume-muted" : v < 34 ? "audio-volume-low" : v < 67 ? "audio-volume-medium" : "audio-volume-high");
                 }));
    m_volume = new OverlaySlider(&m_fade, this);
    m_chapterButton = button(tr("Show Chapters"), [this](QPainter *p, const QRectF &r) {
        p->setPen(ink);
        const QString t = chapterAt(m_video->position());
        p->drawText(r.adjusted(12, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, p->fontMetrics().elidedText(t, Qt::ElideRight, int(r.width()) - 18));
    });
    m_auto = button({}, [this](QPainter *p, const QRectF &r) { paintAutoplaySwitch(p, r); });
    m_cc = button(tr("Captions (C)"), [this](QPainter *p, const QRectF &r) { paintCaptionsButton(p, r); });
    m_gear = button(tr("Settings"), OverlayButton::themed([] { return Glyphs::theme("configure"); }));
    m_theater = button({}, [this](QPainter *p, const QRectF &r) {
        Glyphs::paint(p, m_isTheater ? Glyphs::TheaterExit : Glyphs::Theater, QRectF(r.center() - QPointF(12, 12), QSizeF(24, 24)), ink, false);
    });
    m_full = button({}, OverlayButton::themed([this] { return Glyphs::theme(m_isFull ? "view-restore" : "view-fullscreen"); }));

    m_pip = button({}, [this](QPainter *p, const QRectF &r) {
        Glyphs::paint(p, m_isPip ? Glyphs::PipExit : Glyphs::Pip, QRectF(r.center() - QPointF(12, 12), QSizeF(24, 24)), ink, false);
    });
    m_close = button(tr("Close"), OverlayButton::themed([] { return Glyphs::theme("window-close"); }));
    m_shot = button(tr("Save a Screenshot (S)"), OverlayButton::themed([] { return Glyphs::theme("camera-photo", "insert-image"); }));
    m_lookButton = button(tr("Zoom and Colors (Z)"), OverlayButton::themed([] { return Glyphs::theme("adjustlevels", "color-management"); }));
    m_note = button(tr("Write a Note Here (N)"), OverlayButton::themed([] { return Glyphs::theme("document-edit"); }));
    connect(m_shot, &QAbstractButton::clicked, this, &PlayerOverlay::takeScreenshot);
    connect(m_lookButton, &QAbstractButton::clicked, this, &PlayerOverlay::togglePicture);
    connect(m_note, &QAbstractButton::clicked, this, &PlayerOverlay::noteRequested);
}

/// A small switch, as on youtube.com: a play sign in the knob when on, a pause sign when off.
void PlayerOverlay::paintAutoplaySwitch(QPainter *p, const QRectF &r)
{
    const QRectF track(r.center().x() - 16, r.center().y() - 7, 32, 14);
    p->setPen(Qt::NoPen);
    p->setBrush(QColor(255, 255, 255, m_autoplay ? 130 : 70));
    p->drawRoundedRect(track, 7, 7);
    const QPointF knob(m_autoplay ? track.right() - 8 : track.left() + 8, track.center().y());
    p->setBrush(ink);
    p->drawEllipse(knob, 9, 9);
    p->setBrush(QColor(20, 20, 20));
    if (m_autoplay)
        p->drawPolygon(QPolygonF({knob + QPointF(-2.5, -4), knob + QPointF(4, 0), knob + QPointF(-2.5, 4)}));
    else {
        p->drawRect(QRectF(knob.x() - 3.5, knob.y() - 4, 2.5, 8));
        p->drawRect(QRectF(knob.x() + 1, knob.y() - 4, 2.5, 8));
    }
}

/// The CC box, underlined while captions show.
void PlayerOverlay::paintCaptionsButton(QPainter *p, const QRectF &r)
{
    Glyphs::paint(p, Glyphs::Captions, QRectF(r.center() - QPointF(12, 12), QSizeF(24, 24)), ink, false);
    if (m_video->subtitles() && m_video->hasSubtitles()) {
        p->setPen(Qt::NoPen);
        p->setBrush(palette().color(QPalette::Highlight));
        p->drawRoundedRect(QRectF(r.center().x() - 10, r.bottom() - 9, 20, 3), 1.5, 1.5);
    }
}

/// The button above the bar for "Skip: Sponsor" and the like. It stays visible when the controls fade.
void PlayerOverlay::createOffer()
{
    static const qreal always = 1; // the offer stays visible when the controls fade
    m_offer = new OverlayButton(
        &always, {},
        [this](QPainter *p, const QRectF &r) {
            p->setPen(QPen(QColor(255, 255, 255, 90), 1));
            p->setBrush(QColor(0, 0, 0, 190));
            p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 18, 18);
            p->setPen(ink);
            p->drawText(r, Qt::AlignCenter, m_offerText);
        },
        this);
    m_offer->installEventFilter(this);
    m_offer->hide();
    m_offerTimer.setSingleShot(true);
    connect(&m_offerTimer, &QTimer::timeout, this, &PlayerOverlay::hideOffer);
    connect(m_offer, &QAbstractButton::clicked, this, &PlayerOverlay::takeOffer);
    connect(m_pip, &QAbstractButton::clicked, this, &PlayerOverlay::pipRequested);
    connect(m_close, &QAbstractButton::clicked, this, &PlayerOverlay::closeRequested);
    m_spin.setInterval(16);
    connect(&m_spin, &QTimer::timeout, this, qOverload<>(&QWidget::update));
}

void PlayerOverlay::connectControls()
{
    connect(m_play, &QAbstractButton::clicked, this, [this] { m_video->setPaused(m_video->ended() ? false : !m_video->paused()); });
    connect(m_prev, &QAbstractButton::clicked, this, &PlayerOverlay::previousRequested);
    connect(m_next, &QAbstractButton::clicked, this, &PlayerOverlay::nextRequested);
    connect(m_mute, &QAbstractButton::clicked, this, [this] { m_video->setMuted(!m_video->muted()); });
    connect(m_volume, &OverlaySlider::moved, m_video, &VideoSurface::setVolume);
    connect(m_chapterButton, &QAbstractButton::clicked, this, &PlayerOverlay::chaptersRequested);
    connect(m_auto, &QAbstractButton::clicked, this, [this] {
        setAutoplay(!m_autoplay);
        Settings::Player::autoplay.set(m_autoplay);
    });
    connect(m_cc, &QAbstractButton::clicked, this, [this] { m_video->setSubtitles(!m_video->subtitles()); });
    connect(m_gear, &QAbstractButton::clicked, this, &PlayerOverlay::openSettings);
    connect(m_theater, &QAbstractButton::clicked, this, &PlayerOverlay::theaterRequested);
    connect(m_full, &QAbstractButton::clicked, this, [this] { Q_EMIT fullscreenRequested(); });
    connect(m_seek, &SeekBar::seeking, this, [this](double t, bool finished) { m_video->seek(t, finished); });
    connect(m_seek, &SeekBar::hoverChanged, this, [this] {
        wake();
        update();
    });
}

/// The moment a seek starts, the storyboard picture of that moment shows; the sharp picture follows.
/// Resting on the bar fetches the moment under the pointer, so that a click there starts at once.
void PlayerOverlay::connectSeekPreview()
{
    connect(m_video, &VideoSurface::seekStarted, this, [this](double t, bool ready) {
        m_seekFade.stop();
        m_seekFrame = ready || !m_board.valid() ? QPixmap() : m_board.frame(t);
        m_seekFrameAlpha = m_seekFrame.isNull() ? 0 : 1;
        update();
    });
    connect(m_video, &VideoSurface::restarted, this, [this] {
        if (m_seekFrame.isNull())
            return;
        m_seekFade.setStartValue(m_seekFrameAlpha);
        m_seekFade.setEndValue(0.0);
        m_seekFade.setDuration(Motion::ms(140));
        m_seekFade.start();
    });
    connect(&m_seekFade, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_seekFrameAlpha = v.toReal();
        update();
    });
    auto *rest = new QTimer(this); // the pointer resting on the bar: fetch that moment
    rest->setSingleShot(true);
    rest->setInterval(70);
    connect(m_seek, &SeekBar::hoverChanged, rest, [this, rest] { m_seek->hoverTime() >= 0 ? rest->start() : rest->stop(); });
    connect(rest, &QTimer::timeout, this, [this] {
        if (m_seek->hoverTime() >= 0)
            m_video->prepareSeek(m_seek->hoverTime());
    });
}

void PlayerOverlay::followPosition()
{
    if (m_showTimed && !m_timed.isEmpty())
        followTimedComments();
    if (m_video->subtitles() && !m_captions.empty())
        if (const int k = m_captions.key(m_video->position()); k != m_captionKey) {
            m_captionKey = k;
            update();
        }
    m_seek->setTimes(m_video->position(), m_video->duration(), m_video->buffered());
    if (const QString c = chapterAt(m_video->position()); c != m_lastChapter || m_lastDuration != m_video->duration()) {
        m_lastChapter = c;
        m_lastDuration = m_video->duration();
        layoutBar();
    }
    update(m_timeRect);
    m_chapterButton->update();
}

/// The comment about the moment playing now, shown over the video while it is fresh.
void PlayerOverlay::followTimedComments()
{
    const double pos = m_video->position();
    int at = -1;
    for (qsizetype i = 0; i < m_timed.size() && m_timed[i].time - 0.5 <= pos; ++i)
        at = int(i);
    m_timedAt = at;
    if (at >= 0 && pos - m_timed[at].time < 6.2)
        update(QRect(0, 0, qMin(width(), 420), height() * 2 / 3));
}

void PlayerOverlay::setUpTimers()
{
    m_hide.setSingleShot(true);
    m_hide.setInterval(2500);
    connect(&m_hide, &QTimer::timeout, this, [this] { setShown(false); });
    m_hold.setSingleShot(true);
    m_hold.setInterval(500);
    connect(&m_hold, &QTimer::timeout, this, [this] { // press and hold plays at 2x
        m_fast = true;
        m_speedBefore = m_video->speed();
        m_video->setSpeed(2);
        feedback(Top, tr("2× speed"));
    });
}

void PlayerOverlay::setUpAnimations()
{
    const auto run = [this](QVariantAnimation &a, qreal &target, bool relayout) {
        a.setEasingCurve(QEasingCurve::OutCubic);
        connect(&a, &QVariantAnimation::valueChanged, this, [this, &target, relayout](const QVariant &v) {
            target = v.toReal();
            if (relayout)
                layoutBar();
            update();
        });
    };
    run(m_fadeAnim, m_fade, false);
    run(m_volumeAnim, m_volumeOpen, true);
    run(m_feedbackAnim, m_feedbackT, false);
    m_feedbackAnim.setEasingCurve(QEasingCurve::Linear);
}

OverlayButton *PlayerOverlay::button(const QString &tip, OverlayButton::Paint glyph)
{
    auto *b = new OverlayButton(&m_fade, tip, std::move(glyph), this);
    b->installEventFilter(this);
    return b;
}

void PlayerOverlay::setVideo(const Video &v, const QList<Chapter> &chapters)
{
    m_info = v;
    m_board = {};
    m_heights.clear();
    hideOffer();
    m_chapters = chapters;
    m_seek->setChapters(chapters);
    m_feedback = None;
    m_feedbackText.clear();
    wake();
    layoutBar();
}

void PlayerOverlay::setModes(bool theater, bool fullscreen)
{
    m_isTheater = theater;
    m_isFull = fullscreen;
    m_theater->setToolTip(theater ? tr("Default view (T)") : tr("Theater mode (T)"));
    m_full->setToolTip(fullscreen ? tr("Exit full screen (F)") : tr("Full screen (F)"));
    layoutBar();
    update();
}

void PlayerOverlay::setPip(bool on)
{
    m_isPip = on;
    m_pip->setToolTip(on ? tr("Back to tab (P)") : tr("Picture in picture (P)"));
    layoutBar();
}

void PlayerOverlay::setInfo(const VideoInfo &info)
{
    m_info = info.video;
    m_chapters = info.chapters;
    m_heights = info.heights;
    m_seek->setChapters(info.chapters);
    m_full_ = info;
    m_heat = info.heat;
    m_heatLine.clear();
    layoutBar();
}

void PlayerOverlay::setCaptionTracks(const QMap<QString, QString> &tracks, const QString &current)
{
    m_tracks = tracks;
    m_track = current;
    update();
}

void PlayerOverlay::hold(const QImage &frame)
{
    m_held = frame;
    m_heldAlpha = 1;
    update();
    connect(
        m_video, &VideoSurface::restarted, this,
        [this] {
            FrameClock::self().run(m_video, [this](double dt) {
                m_heldAlpha = qMax(0.0, m_heldAlpha - dt / 0.22);
                if (m_heldAlpha <= 0)
                    m_held = {};
                update();
                return m_heldAlpha > 0;
            });
        },
        Qt::SingleShotConnection);
}

void PlayerOverlay::setTimed(const QList<TimedComment> &list)
{
    m_timed = list;
    m_timedAt = -1;
    QList<double> t;
    for (const TimedComment &c : list)
        t << c.time;
    m_seek->setDots(t);
    update();
}

void PlayerOverlay::toggleTimed()
{
    m_showTimed = !m_showTimed;
    Settings::Player::timedComments.set(m_showTimed);
    feedback(Top, m_showTimed ? tr("Comments Over the Video") : tr("Comments hidden"));
    update();
}

void PlayerOverlay::paintTimed(QPainter *p)
{
    if (!m_showTimed || m_isPip || m_timedAt < 0 || m_timedAt >= m_timed.size() || width() < 380)
        return;
    const TimedComment &c = m_timed[m_timedAt];
    const double age = m_video->position() - c.time;
    if (age < -0.5 || age > 6)
        return;
    const double a = qBound(0.0, qMin((age + 0.5) / 0.35, (6 - age) / 0.6), 1.0), ease = 1 - std::pow(1 - a, 3);
    const int w = qMin(360, width() - 40), tx = 52;
    const QString text = c.text.simplified().left(160) + (c.text.size() > 160 ? u"…"_s : QString());
    const QRect t = fontMetrics().boundingRect(QRect(0, 0, w - tx - 14, 400), Qt::TextWordWrap, text);
    const QRectF box(16 - (1 - ease) * 30, height() * 0.12, w, t.height() + fontMetrics().height() + 24);
    if (box.bottom() > height() * 0.6)
        return; // never down where captions are
    p->setOpacity(ease);
    p->setPen(QPen(QColor(255, 255, 255, 36), 1));
    p->setBrush(QColor(20, 21, 25, 205));
    p->drawRoundedRect(box, 12, 12);
    p->drawPixmap(box.topLeft() + QPointF(12, 12),
                  Thumbnails::self().avatar(c.photo, c.author.startsWith('@'_L1) ? c.author.mid(1) : c.author, 30, devicePixelRatioF()));
    QFont b = font();
    b.setBold(true);
    p->setFont(b);
    p->setPen(QColor(255, 255, 255, 190));
    p->drawText(box.topLeft() + QPointF(tx, 12 + fontMetrics().ascent()), c.author);
    p->setFont(font());
    p->setPen(ink);
    p->drawText(QRectF(box.left() + tx, box.top() + 14 + fontMetrics().height(), w - tx - 14, t.height() + 4), Qt::TextWordWrap, text);
    p->setOpacity(1);
}

/// Where the video itself is, without the bars beside it.
QRectF PlayerOverlay::picture() const
{
    const QSizeF s = m_video->videoSize();
    if (s.isEmpty())
        return rect();
    const QSizeF f = s.scaled(size(), Qt::KeepAspectRatio);
    return {(width() - f.width()) / 2, (height() - f.height()) / 2, f.width(), f.height()};
}

void PlayerOverlay::setSegments(const QList<Segment> &s)
{
    m_seek->setSegments(s);
}

bool PlayerOverlay::scrubbing() const
{
    return m_seek->dragging();
}

void PlayerOverlay::offer(const QString &text, int ms, std::function<void()> action)
{
    m_offerText = text;
    m_offerAction = std::move(action);
    m_offer->setAccessibleName(text);
    m_offer->setToolTip(tr("Enter"));
    m_offer->show();
    ms > 0 ? m_offerTimer.start(ms) : m_offerTimer.stop();
    layoutBar();
}

void PlayerOverlay::hideOffer()
{
    m_offerTimer.stop();
    m_offerText.clear();
    m_offerAction = {};
    m_offer->hide();
}

void PlayerOverlay::takeOffer()
{
    const auto f = m_offerAction; // the action may make a new offer
    hideOffer();
    if (f)
        f();
}

void PlayerOverlay::setAutoplay(bool on)
{
    m_autoplay = on;
    m_auto->setToolTip(on ? tr("Autoplay is on") : tr("Autoplay is off"));
    m_auto->update();
}

void PlayerOverlay::sync()
{
    if (m_video->loading() != m_spin.isActive())
        m_video->loading() ? m_spin.start() : m_spin.stop();
    update();
    const bool stopped = m_video->paused() || m_video->ended();
    m_play->setToolTip(m_video->ended() ? tr("Replay (K)") : m_video->paused() ? tr("Play (K)") : tr("Pause (K)"));
    m_mute->setToolTip(m_video->muted() ? tr("Unmute (M)") : tr("Mute (M)"));
    m_volume->setValue(m_video->muted() ? 0 : m_video->volume());
    m_cc->setEnabled(m_video->hasSubtitles());
    for (auto *b : {m_play, m_mute, m_cc})
        b->update();
    if (stopped) {
        m_hide.stop();
        setShown(true);
    } else if (!m_hide.isActive()) {
        m_hide.start();
    }
}

void PlayerOverlay::wake()
{
    setShown(true);
    if (!m_video->paused() && !m_video->ended())
        m_hide.start();
}

/// Whether the pointer rests on one of the controls. The seek bar does not count: it is as wide as the picture.
/// A control's own mark for it (underMouse()) is set when the pointer comes and cleared when it goes, and the going
/// can be missed: after a click on the full screen button the mark stayed on that button, with the pointer on another
/// screen, and the controls never went away again. So a mark counts only where the pointer was last seen, and one
/// found to be wrong is taken away, which also ends the lighter drawing of that button.
bool PlayerOverlay::pointerOnControl()
{
    const QPoint at = QCursor::pos();
    bool found = false;
    for (auto *w : findChildren<QWidget *>()) {
        if (!w->underMouse() || w == m_seek)
            continue;
        if (w->rect().contains(w->mapFromGlobal(at))) {
            found = true;
        } else {
            w->setAttribute(Qt::WA_UnderMouse, false);
            w->update();
        }
    }
    return found;
}

void PlayerOverlay::setShown(bool on)
{
    if (!on && (m_menuOpen || m_seek->dragging() || m_video->paused() || m_video->ended()))
        return;
    if (!on && pointerOnControl()) { // it rests on a control: keep them
        m_hide.start();
        return;
    }
    setCursor(on ? Qt::ArrowCursor : Qt::BlankCursor);
    if (m_shown == on)
        return;
    m_shown = on;
    if (!on)
        expandVolume(false);
    m_fadeAnim.stop();
    m_fadeAnim.setStartValue(m_fade);
    m_fadeAnim.setEndValue(on ? 1.0 : 0.0);
    m_fadeAnim.setDuration(Motion::ms(on ? 120 : 220));
    m_fadeAnim.start();
}

void PlayerOverlay::expandVolume(bool on)
{
    if (m_volumeAnim.endValue().toReal() == (on ? 1.0 : 0.0) && m_volumeAnim.endValue().isValid())
        return;
    m_volumeAnim.stop();
    m_volumeAnim.setStartValue(m_volumeOpen);
    m_volumeAnim.setEndValue(on ? 1.0 : 0.0);
    m_volumeAnim.setDuration(Motion::ms(160));
    m_volumeAnim.start();
}

void PlayerOverlay::layoutBar()
{
    const Bar bar {m_isFull ? 20 : 10, height() - 40 - (m_isFull ? 16 : 8), 40};
    m_seek->setGeometry(bar.margin - 4, bar.y - 24, width() - 2 * bar.margin + 8, 22);
    m_pills.clear();
    const int leftEnd = layoutLeft(bar);
    const int rightStart = layoutRight(bar);
    layoutTop(bar);
    layoutChapterButton(bar, leftEnd, rightStart);
    update();
}

/// Places `b` at `x` in the bar, `width` wide (hidden at 0); returns where the next one goes.
int PlayerOverlay::placeInBar(QWidget *b, int x, int width, const Bar &bar)
{
    b->setVisible(width > 0);
    b->setGeometry(x, bar.y, qMax(0, width), bar.height);
    return x + qMax(0, width);
}

/// Previous, play, next; the sound; the time. Each group on its own pill. Returns where they end.
int PlayerOverlay::layoutLeft(const Bar &bar)
{
    const int w = width(), h = bar.height;
    int x = bar.margin, start = x;
    x = placeInBar(m_prev, x, w >= 420 ? h : 0, bar);
    x = placeInBar(m_play, x, h, bar);
    x = placeInBar(m_next, x, w >= 300 ? h : 0, bar);
    m_pills << QRect(start, bar.y, x - start, h);
    start = x += 6;
    x = placeInBar(m_mute, x, h, bar);
    x = placeInBar(m_volume, x, int(m_volumeOpen * 76), bar);
    m_pills << QRect(start, bar.y, x - start, h);
    x += 6;
    const bool brief = w < 400; // only where we are, not how long it is
    const bool hours = m_video->duration() >= 3600;
    const int timeW = brief ? fontMetrics().horizontalAdvance(u"-00:00:00"_s.mid(hours ? 0 : 3)) + 16
                            : fontMetrics().horizontalAdvance(u"-00:00:00 / 00:00:00"_s.mid(hours ? 0 : 6)) + 30;
    m_timeRect = QRect(x, bar.y, timeW, h);
    m_pills << m_timeRect;
    return x + timeW + 6;
}

/// The buttons on the right, from the edge inward; the less needed ones only where there is room. Returns where they start.
int PlayerOverlay::layoutRight(const Bar &bar)
{
    const int w = width(), h = bar.height;
    int r = w - bar.margin;
    const int start = r;
    const auto placeRight = [&](QWidget *b, int bw) { r = placeInBar(b, r - qMax(0, bw), bw, bar) - qMax(0, bw); };
    placeRight(m_full, h);
    placeRight(m_theater, m_isFull || m_isPip || w < 480 ? 0 : h);
    placeRight(m_pip, m_isPip || w >= 420 ? h : 0);
    placeRight(m_gear, w >= 230 && !m_isPip ? h : 0);
    placeRight(m_cc, w >= 460 ? h : 0);
    placeRight(m_shot, w >= 760 && !m_isPip ? h : 0);
    placeRight(m_lookButton, w >= 820 && !m_isPip ? h : 0);
    placeRight(m_note, w >= 880 && !m_isPip ? h : 0);
    placeRight(m_auto, w >= 620 && !m_isPip ? 52 : 0);
    m_pills << QRect(r, bar.y, start - r, h);
    return r;
}

/// Picture in picture's close button, and the offer ("Skip: Sponsor") above the bar.
void PlayerOverlay::layoutTop(const Bar &bar)
{
    const int w = width(), h = bar.height;
    m_close->setVisible(m_isPip);
    m_close->setGeometry(w - h - 4, 4, h, h);
    if (m_isPip)
        m_pills << m_close->geometry();
    if (m_offer->isVisibleTo(this)) {
        const int ow = qMin(w - 20, fontMetrics().horizontalAdvance(m_offerText) + 36);
        m_offer->setGeometry(w - bar.margin - ow, qMax(4, bar.y - 24 - 46), ow, 38);
    }
}

/// The current chapter's name, in the room left between the two groups.
void PlayerOverlay::layoutChapterButton(const Bar &bar, int leftEnd, int rightStart)
{
    const int room = rightStart - 6 - leftEnd;
    const int want = m_chapters.isEmpty() ? 0 : fontMetrics().horizontalAdvance(chapterAt(m_video->position())) + 30;
    const int cw = room >= 90 ? qMin(qMax(want, 90), qMin(room, 240)) : 0;
    placeInBar(m_chapterButton, leftEnd, m_chapters.isEmpty() ? 0 : cw, bar);
    if (m_chapterButton->isVisibleTo(this))
        m_pills << QRect(leftEnd, bar.y, cw, bar.height);
}
QString PlayerOverlay::chapterAt(double t) const
{
    QString name;
    for (const Chapter &c : m_chapters)
        if (c.start <= t)
            name = c.title;
    return name;
}

void PlayerOverlay::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (const int r = m_video->cornerRadius()) {
        QPainterPath round;
        round.addRoundedRect(rect(), r, r);
        p.setClipPath(round);
    }
    paintStandIns(p);
    paintCaptions(p);
    paintTimed(&p);
    if (m_fade > 0.01)
        paintControls(p);
    paintStatus(p);
    if (m_flash > 0.01) {
        p.setOpacity(1);
        p.fillRect(rect(), QColor(255, 255, 255, int(150 * m_flash * m_flash)));
    }
    if (m_feedback != None && m_feedbackT < 1)
        paintFeedback(p);
}

/// Pictures shown in place of the video for a moment: the last frame of the previous video, or the storyboard while seeking.
void PlayerOverlay::paintStandIns(QPainter &p)
{
    if (m_heldAlpha > 0.01 && !m_held.isNull()) {
        p.setOpacity(m_heldAlpha);
        p.drawImage(rect(), m_held);
        p.setOpacity(1);
    }
    if (m_seekFrameAlpha > 0.01 && !m_seekFrame.isNull()) {
        p.setOpacity(m_seekFrameAlpha);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawPixmap(picture().toRect(), m_seekFrame);
        p.setOpacity(1);
    }
}

void PlayerOverlay::paintCaptions(QPainter &p)
{
    if (m_video->subtitles() && !m_captions.empty()) {
        const double floor = height() - 10 - m_fade * 84;
        m_captionBox = m_captions.paint(&p, picture(), floor, m_video->position());
    } else {
        m_captionBox = {};
    }
}

void PlayerOverlay::paintControls(QPainter &p)
{
    p.setOpacity(m_fade);
    QLinearGradient g(0, height() - 150, 0, height());
    g.setColorAt(0, Qt::transparent);
    g.setColorAt(1, QColor(0, 0, 0, 170));
    p.fillRect(QRect(0, height() - 150, width(), 150), g);
    if (m_isFull)
        paintTitle(p);
    paintHeat(&p);
    p.setPen(Qt::NoPen);
    p.setBrush(pill);
    for (const QRect &r : std::as_const(m_pills))
        p.drawRoundedRect(r, 20, 20);
    p.setPen(ink);
    const double pos = m_video->position(), dur = m_video->duration();
    p.drawText(m_timeRect, Qt::AlignCenter,
               (m_remaining ? u"-"_s + Duration::clock(dur - pos) : Duration::clock(pos)) + (width() < 400 ? QString() : u" / "_s + Duration::clock(dur)));
    if (m_seek->hoverTime() >= 0)
        paintPreview(&p);
}

/// In full screen, the title at the top, as on youtube.com.
void PlayerOverlay::paintTitle(QPainter &p)
{
    QLinearGradient top(0, 0, 0, 110);
    top.setColorAt(0, QColor(0, 0, 0, 160));
    top.setColorAt(1, Qt::transparent);
    p.fillRect(QRect(0, 0, width(), 110), top);
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 1.4);
    p.setFont(f);
    p.setPen(ink);
    p.drawText(QRect(24, 18, width() - 48, 40), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(m_info.title, Qt::ElideRight, width() - 48));
    p.setFont(font());
}

/// A spinning ring while loading; why not, if it cannot be played.
void PlayerOverlay::paintStatus(QPainter &p)
{
    if (m_video->loading()) {
        p.setOpacity(1);
        const int a = int(QDateTime::currentMSecsSinceEpoch() % 1000 * 360 / 1000);
        p.setPen(QPen(QColor(255, 255, 255, 60), 4));
        p.setBrush(Qt::NoBrush);
        const QRectF ring(rect().center() - QPoint(22, 22), QSizeF(44, 44));
        p.drawEllipse(ring);
        p.setPen(QPen(ink, 4, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(ring, -a * 16, 90 * 16);
    } else if (!m_video->error().isEmpty()) {
        p.setOpacity(1);
        p.setPen(ink);
        p.drawText(rect().adjusted(30, 30, -30, -80), Qt::AlignCenter | Qt::TextWordWrap, tr("This video can’t be played\n%1").arg(m_video->error()));
    }
}

/// What a key or a click just did: a ring in the middle, the side that was double-clicked, or words at the top.
void PlayerOverlay::paintFeedback(QPainter &p)
{
    const double t = m_feedbackT, a = t < 0.5 ? 1 : 1 - (t - 0.5) * 2; // whole, then fading
    p.setOpacity(a);
    p.setPen(Qt::NoPen);
    if (m_feedback == Center)
        paintCenterFeedback(p, t);
    else if (m_feedback == Left || m_feedback == Right)
        paintSideFeedback(p, t);
    else
        paintTopFeedback(p);
}

void PlayerOverlay::paintCenterFeedback(QPainter &p, double t)
{
    const double r = 30 + 14 * t;
    p.setBrush(QColor(0, 0, 0, 140));
    p.drawEllipse(QRectF(rect()).center(), r, r);
    p.drawPixmap(QRectF(rect()).center() - QPointF(16, 16), Glyphs::tinted(m_feedbackIcon, 32, devicePixelRatioF(), ink));
}

/// Seeking by double-clicking a side: that side lights up, its chevrons one after another.
void PlayerOverlay::paintSideFeedback(QPainter &p, double t)
{
    const bool left = m_feedback == Left;
    QPainterPath side;
    const double ew = width() * 0.9, eh = height() * 1.6;
    side.addEllipse(QRectF(left ? -ew * 0.68 : width() - ew * 0.32, (height() - eh) / 2, ew, eh));
    p.setBrush(QColor(255, 255, 255, 34));
    p.drawPath(side);
    const QPointF c(left ? width() * 0.14 : width() * 0.86, height() / 2.0);
    for (int i = 0; i < 3; ++i) { // chevrons light up one after another
        const double phase = std::fmod(t * 3 + (left ? i : 2 - i) * 0.33, 1.0);
        p.setBrush(QColor(255, 255, 255, int(90 + 165 * phase)));
        const double x = c.x() + (i - 1) * 16, d = left ? -1 : 1;
        p.drawPolygon(QPolygonF({QPointF(x - 5 * d, c.y() - 18), QPointF(x + 6 * d, c.y() - 10), QPointF(x - 5 * d, c.y() - 2)}));
    }
    p.setPen(ink);
    p.drawText(QRectF(c.x() - 90, c.y() + 4, 180, 26), Qt::AlignCenter, m_feedbackText);
}

void PlayerOverlay::paintTopFeedback(QPainter &p)
{
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 1.2);
    p.setFont(f);
    const int tw = p.fontMetrics().horizontalAdvance(m_feedbackText) + 32;
    const QRectF r((width() - tw) / 2.0, height() * 0.1, tw, 36);
    p.setBrush(QColor(0, 0, 0, 150));
    p.drawRoundedRect(r, 18, 18);
    p.setPen(ink);
    p.drawText(r, Qt::AlignCenter, m_feedbackText);
}

int PlayerOverlay::heatHeight() const
{
    return m_heat.isEmpty() || m_isPip || height() < 220 || width() < 320 || !Settings::Player::replayHeat.get() ? 0 : qBound(20, height() / 14, 46);
}

/// How often each part is replayed, as a soft hill above the bar.
void PlayerOverlay::paintHeat(QPainter *p)
{
    const int h = heatHeight();
    if (!h || m_video->duration() <= 0)
        return;
    const QSize size(m_seek->width(), h);
    if (m_heatLine.isEmpty() || m_heatSize != size || m_heatFor != m_video->duration()) {
        m_heatSize = size;
        m_heatFor = m_video->duration();
        QList<QPointF> at {{m_seek->xOf(0), double(h)}};
        double least = 1;
        for (const auto &[t, v] : std::as_const(m_heat))
            least = qMin(least, v);
        for (const auto &[t, v] : std::as_const(m_heat))
            at << QPointF(m_seek->xOf(t), h - 2 - (h - 4) * (least < 0.95 ? (v - least) / (1 - least) : v) * 0.94);
        at << QPointF(m_seek->xOf(m_video->duration()), h);
        QPainterPath path(at.first());
        for (qsizetype i = 1; i < at.size(); ++i) {
            const double mid = (at[i - 1].x() + at[i].x()) / 2;
            path.cubicTo({mid, at[i - 1].y()}, {mid, at[i].y()}, at[i]);
        }
        path.closeSubpath();
        m_heatLine = path;
    }
    const double near = m_seek->hoverTime() >= 0 ? 1 : 0.62;
    p->save();
    p->translate(m_seek->x(), m_seek->y() + 9 - h);
    p->setPen(Qt::NoPen);
    QLinearGradient g(0, 0, 0, h);
    g.setColorAt(0, QColor(255, 255, 255, int(150 * near)));
    g.setColorAt(1, QColor(255, 255, 255, int(45 * near)));
    p->setBrush(g);
    p->drawPath(m_heatLine);
    p->setClipRect(QRectF(0, 0, m_seek->xOf(m_video->position()), h)); // what was played, in the color of the bar
    QColor a = palette().color(QPalette::Highlight);
    a.setAlpha(int(150 * near));
    p->setBrush(a);
    p->drawPath(m_heatLine);
    p->restore();
}

void PlayerOverlay::setMarks(const QList<Mark> &list)
{
    m_marks = list;
    QList<QPair<double, QColor>> l;
    for (const Mark &m : list)
        l << qMakePair(m.time, m.color);
    m_seek->setMarks(l);
}

void PlayerOverlay::togglePicture()
{
    if (!m_picture)
        m_picture = new PicturePanel(m_video, this);
    m_picture->isVisible() ? m_picture->hide() : m_picture->open();
    wake();
}

void PlayerOverlay::takeScreenshot()
{
    if (m_video->videoSize().isEmpty())
        return;
    Screenshot::take(m_video, m_full_);
    m_flash = 1;
    FrameClock::self().run(this, [this](double dt) {
        m_flash = qMax(0.0, m_flash - dt / 0.28);
        update();
        return m_flash > 0;
    });
}

/// What is known about the moment `t`, in a word: one's own note, else a comment about it, else "Most replayed".
QString PlayerOverlay::previewWords(double t) const
{
    const auto near = [&](double at) { return m_video->duration() > 0 && qAbs(at - t) / m_video->duration() * m_seek->width() < 5; };
    QString said;
    for (const TimedComment &c : std::as_const(m_timed))
        if (near(c.time)) {
            said = c.author + u": "_s + c.text.simplified();
            break;
        }
    for (const Mark &n : std::as_const(m_marks))
        if (near(n.time))
            said = n.text.simplified();
    if (said.isEmpty() && !m_heat.isEmpty() && heatHeight())
        for (const auto &[at, v] : std::as_const(m_heat))
            if (v > 0.985 && qAbs(at - t) / qMax(1.0, m_video->duration()) < 0.006)
                said = tr("Most replayed");
    return said;
}

QString PlayerOverlay::segmentAt(double t) const
{
    QString name;
    for (const Segment &g : m_seek->segments())
        if (t >= g.start && t <= qMax(g.end, g.start + 1))
            name = SponsorBlock::category(g.category).name;
    return name;
}

/// Over the pointer resting on the seek bar: the picture of that moment and what is known about it.
void PlayerOverlay::paintPreview(QPainter *p)
{
    const double t = m_seek->hoverTime();
    const QString said = previewWords(t), chapter = chapterAt(t);
    if (YouTube::isReal(m_info.id) && !m_board.valid()) // no frames known: a small label only
        paintPreviewLabel(p, t, said, chapter);
    else
        paintPreviewCard(p, t, {said, segmentAt(t), chapter});
}

void PlayerOverlay::paintPreviewLabel(QPainter *p, double t, const QString &said, const QString &chapter)
{
    const QString text = (said.isEmpty() ? QString() : fontMetrics().elidedText(said, Qt::ElideRight, 260) + u" · "_s)
        + (chapter.isEmpty() ? QString() : chapter + u" · "_s) + Duration::clock(t);
    const int w = fontMetrics().horizontalAdvance(text) + 24, h = fontMetrics().height() + 10;
    const QRect r(qBound(6, m_seek->hoverX() - w / 2, qMax(6, width() - w - 6)), m_seek->y() - h - 6 - qMax(0, heatHeight() - 10), w, h);
    p->setPen(Qt::NoPen);
    p->setBrush(QColor(0, 0, 0, 190));
    p->drawRoundedRect(r, 8, 8);
    p->setPen(ink);
    p->drawText(r, Qt::AlignCenter, text);
}

/// The picture, then each line that is not empty, then the time.
void PlayerOverlay::paintPreviewCard(QPainter *p, double t, const QStringList &lines)
{
    const int tw = qMin(200, width() / 3), th = tw * 9 / 16, fh = fontMetrics().height();
    QStringList shown;
    for (const QString &l : lines)
        if (!l.isEmpty())
            shown << fontMetrics().elidedText(l, Qt::ElideRight, tw);
    shown << Duration::clock(t);
    const int x = qBound(8, m_seek->hoverX() - tw / 2, qMax(8, width() - tw - 8));
    const QRect card(x, m_seek->y() - th - int(shown.size()) * fh - 18 - qMax(0, heatHeight() - 10), tw, th + int(shown.size()) * fh + 12);
    p->setPen(Qt::NoPen);
    p->setBrush(QColor(0, 0, 0, 190));
    p->drawRoundedRect(card.adjusted(-4, -4, 4, 4), 10, 10);
    paintPreviewFrame(p, QRect(card.topLeft(), QSize(tw, th)), t);
    p->setPen(ink);
    int y = card.top() + th + 6;
    for (const QString &l : std::as_const(shown)) {
        p->drawText(QRect(card.left(), y, tw, fh), Qt::AlignCenter, l);
        y += fh;
    }
}

void PlayerOverlay::paintPreviewFrame(QPainter *p, const QRect &r, double t)
{
    QPainterPath clip;
    clip.addRoundedRect(r, 7, 7);
    p->save();
    p->setClipPath(clip);
    if (!YouTube::isReal(m_info.id)) {
        p->drawPixmap(r.topLeft(), Thumbnails::self().get(m_info.id, r.size(), devicePixelRatioF(), int(t / 4)));
    } else if (const QPixmap f = m_board.frame(t); !f.isNull()) {
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        p->drawPixmap(r, f);
    }
    p->restore();
}
void PlayerOverlay::feedback(Feedback f, const QString &text, const QIcon &icon)
{
    m_feedback = f;
    m_feedbackText = text;
    m_feedbackIcon = icon;
    m_feedbackAnim.stop();
    const int d = Motion::ms(f == Center ? 500 : 800);
    if (d == 0)
        return;
    m_feedbackAnim.setStartValue(0.0);
    m_feedbackAnim.setEndValue(1.0);
    m_feedbackAnim.setDuration(d);
    m_feedbackAnim.start();
}

void PlayerOverlay::togglePlay()
{
    const bool pause = !m_video->paused() && !m_video->ended();
    m_video->setPaused(pause);
    feedback(Center, pause ? tr("Paused") : tr("Playing"), Glyphs::theme(pause ? "media-playback-pause" : "media-playback-start"));
}

void PlayerOverlay::skip(double seconds)
{
    // Repeated presses add up, as on the site: 10, 20, 30…
    const bool chain = m_skipClock.isValid() && m_skipClock.elapsed() < 800 && (m_skipTotal < 0) == (seconds < 0);
    m_skipTotal = chain ? m_skipTotal + seconds : seconds;
    m_skipClock.start();
    m_video->seek(m_video->position() + seconds);
    feedback(seconds < 0 ? Left : Right, tr("%n seconds", nullptr, int(std::abs(m_skipTotal))).replace("%n"_L1, QString::number(int(std::abs(m_skipTotal)))));
}

void PlayerOverlay::seekFraction(double f)
{
    if (m_video->duration() <= 0)
        return;
    m_video->seek(m_video->duration() * f);
    wake();
}

void PlayerOverlay::changeVolume(int delta)
{
    m_video->setVolume(m_video->volume() + delta);
    feedback(Top, u"%1%"_s.arg(m_video->volume()));
}

void PlayerOverlay::toggleMute()
{
    m_video->setMuted(!m_video->muted());
    feedback(Top, m_video->muted() ? tr("Muted") : u"%1%"_s.arg(m_video->volume()));
}

void PlayerOverlay::changeSpeed(int direction)
{
    m_video->setSpeed(m_video->speed() + 0.25 * direction);
    feedback(Top, u"%1×"_s.arg(m_video->speed()));
}

void PlayerOverlay::toggleCaptions()
{
    if (!m_video->hasSubtitles()) {
        feedback(Top, tr("No captions"));
        return;
    }
    m_video->setSubtitles(!m_video->subtitles());
    feedback(Top, m_video->subtitles() ? tr("Captions on") : tr("Captions off"));
}

void PlayerOverlay::jumpChapter(int direction)
{
    const double pos = m_video->position();
    double target = -1;
    for (const Chapter &c : std::as_const(m_chapters)) {
        if (direction > 0 && c.start > pos + 0.5) {
            target = c.start;
            break;
        }
        if (direction < 0 && c.start < pos - 2)
            target = c.start;
    }
    if (target < 0)
        return;
    m_video->seek(target);
    feedback(Top, chapterAt(target));
}

void PlayerOverlay::frame(bool forward)
{
    m_video->stepFrame(forward);
}

/// "+" and "-": the next of YouTube's sizes. Plain captions follow their own size.
void PlayerOverlay::captionSize(int d)
{
    if (!m_video->subtitles())
        return;
    static const double s[] = {0.5, 0.75, 1, 1.5, 2, 3, 4};
    double &v = m_captions.asYouTube() ? m_captions.overrides().size : m_captions.style().scale;
    const double was = v;
    if (m_captions.asYouTube()) {
        int at = 0;
        while (at < 6 && s[at] < was - 0.01)
            ++at;
        v = s[qBound(0, at + d, 6)];
        m_captions.overridesChanged();
    } else {
        v = qBound(0.5, was * (d > 0 ? 1.15 : 1 / 1.15), 2.5);
        m_captions.style().save();
    }
    feedback(Top, tr("Captions %1 %").arg(qRound(v * 100)));
    update();
}

/// "o" and "w": text and window opacity in steps, as on youtube.com.
void PlayerOverlay::captionOpacity(bool window)
{
    if (!m_video->subtitles())
        return;
    double &v = window ? m_captions.overrides().windowAlpha : m_captions.overrides().inkAlpha;
    v = v < 0 ? (window ? 0.25 : 0.25) : v >= 0.99 ? (window ? 0 : 0.25) : v + 0.25;
    m_captions.overridesChanged();
    feedback(Top, (window ? tr("Caption window %1 %") : tr("Caption text %1 %")).arg(qRound(v * 100)));
    update();
}

bool PlayerOverlay::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip && m_fade < 0.5)
        return true;
    return QWidget::event(e);
}

bool PlayerOverlay::eventFilter(QObject *o, QEvent *e)
{
    switch (e->type()) {
    case QEvent::Enter:
    case QEvent::MouseMove:
        wake();
        if (o == m_mute || o == m_volume)
            expandVolume(true);
        break;
    case QEvent::Leave:
        if (o == m_mute || o == m_volume)
            QTimer::singleShot(250, this, [this] {
                if (!m_mute->underMouse() && !m_volume->underMouse())
                    expandVolume(false);
            });
        break;
    case QEvent::FocusIn:
        wake();
        break;
    default:
        break;
    }
    return QWidget::eventFilter(o, e);
}

void PlayerOverlay::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    if (m_fade > 0.5 && m_timeRect.contains(e->position().toPoint())) {
        m_remaining = !m_remaining;
        update();
        return;
    }
    if (!m_isPip && m_captionBox.contains(e->position())) {
        m_captionDrag = true;
        m_dragFrom = e->position();
        return;
    }
    m_pressed = true;
    m_afterDouble = false;
    m_pressAt = e->position().toPoint();
    m_dragFrom = e->globalPosition();
    if (m_isPip) {
        if (const auto edges = PipWindow::edgesAt(m_pressAt, size())) {
            m_pressed = false;
            window()->windowHandle()->startSystemResize(edges);
        }
        return; // dragging moves the window; no hold-for-2x here
    }
    m_hold.start();
}

void PlayerOverlay::mouseMoveEvent(QMouseEvent *e)
{
    wake();
    if (m_pressed && !m_isPip && m_video->look().zoom > 0.001 && (m_panning || (e->position().toPoint() - m_pressAt).manhattanLength() > 5)) {
        m_hold.stop();
        if (!m_panning)
            m_dragFrom = e->globalPosition();
        m_panning = true;
        m_video->panBy(e->globalPosition() - m_dragFrom);
        m_dragFrom = e->globalPosition();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (m_captionDrag) {
        const QRectF pic = picture();
        auto &place = m_captions.style().place;
        const QPointF d = e->position() - m_dragFrom;
        m_dragFrom = e->position();
        place.setX(qBound(0.1, place.x() + d.x() / pic.width(), 0.9));
        place.setY(qBound(0.12, place.y() + d.y() / pic.height(), 0.98));
        if (qAbs(place.x() - 0.5) < 0.02) // likes the middle
            place.setX(0.5);
        update();
        return;
    }
    if (!e->buttons())
        setCursor(m_captionBox.contains(e->position()) ? Qt::SizeAllCursor : Qt::ArrowCursor);
    if (!m_isPip)
        return;
    const QPoint p = e->position().toPoint();
    if (m_pressed && (p - m_pressAt).manhattanLength() > 6) {
        m_pressed = false;
        window()->windowHandle()->startSystemMove();
        return;
    }
    const auto ed = PipWindow::edgesAt(p, size());
    const bool h = ed & (Qt::LeftEdge | Qt::RightEdge), v = ed & (Qt::TopEdge | Qt::BottomEdge);
    const bool slash = ed == (Qt::LeftEdge | Qt::BottomEdge) || ed == (Qt::RightEdge | Qt::TopEdge);
    setCursor(h && v ? (slash ? Qt::SizeBDiagCursor : Qt::SizeFDiagCursor) : h ? Qt::SizeHorCursor : v ? Qt::SizeVerCursor : Qt::ArrowCursor);
}

void PlayerOverlay::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && m_captionDrag) {
        m_captionDrag = false;
        m_captions.style().save();
        return;
    }
    if (e->button() != Qt::LeftButton || !m_pressed)
        return;
    m_pressed = false;
    m_hold.stop();
    if (m_panning) { // it was moved, not clicked
        m_panning = false;
        setCursor(Qt::ArrowCursor);
        return;
    }
    if (m_fast) {
        m_fast = false;
        m_video->setSpeed(m_speedBefore);
        return;
    }
    if (m_afterDouble) { // undo the first click's pause quietly
        m_afterDouble = false;
        m_video->setPaused(!m_video->paused());
        return;
    }
    togglePlay();
}

void PlayerOverlay::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    m_pressed = true;
    m_afterDouble = true;
    m_feedbackAnim.stop();
    m_feedbackT = 1;
    Q_EMIT fullscreenRequested();
}

void PlayerOverlay::wheelEvent(QWheelEvent *e)
{
    if (e->modifiers() & Qt::ControlModifier && !m_isPip) { // closer, to what is under the pointer
        if (e->angleDelta().y())
            m_video->zoomAt(e->position(), e->angleDelta().y() / 120.0 * 0.18);
        const double z = std::exp2(m_video->look().zoom);
        feedback(Top, u"%1%"_s.arg(qRound(z * 100)));
        e->accept();
        return;
    }
    if (e->angleDelta().y())
        changeVolume(e->angleDelta().y() > 0 ? 5 : -5);
    e->accept();
}

void PlayerOverlay::contextMenuEvent(QContextMenuEvent *e)
{
    Q_EMIT menuRequested(e->globalPos());
}

void PlayerOverlay::leaveEvent(QEvent *)
{
    QTimer::singleShot(400, this, [this] {
        if (!underMouse())
            setShown(false);
    });
}
