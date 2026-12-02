// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "shorts/ShortCell.h"

#include "comments/CommentsDialog.h"
#include "media/Thumbnails.h"
#include "media/VideoSurface.h"
#include "settings/Settings.h"
#include "shorts/ShortFace.h"
#include "shorts/ShortsPool.h"
#include "shorts/ShortsView.h"
#include "theme/FrameClock.h"
#include "theme/Hero.h"
#include "theme/Metrics.h"
#include "transcripts/TranscriptMenu.h"
#include "youtube/StreamResolver.h"
#include "youtube/YouTube.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

using namespace Qt::StringLiterals;

/// Timings of one Short, printed when GLASSTUBE_SHORTS_TRACE is set.
static void trace(const QString &id, const char *what)
{
    static QElapsedTimer t;
    if (!t.isValid())
        t.start();
    if (qEnvironmentVariableIsSet("GLASSTUBE_SHORTS_TRACE"))
        qInfo("short %6lld ms %s %s", t.elapsed(), qPrintable(id), what);
}

ShortCell::ShortCell(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    m_surface = new VideoSurface(this);
    m_surface->setMinimumSize(40, 70);
    m_surface->setAhead(3);
    m_surface->setLooping(true);
    m_surface->setPaused(true);
    m_surface->setCornerRadius(14);
    m_surface->setVolume(Settings::Player::volume.get());
    m_face = new ShortFace(this);
    connect(m_surface, &VideoSurface::positionChanged, m_face, qOverload<>(&QWidget::update));
    connect(m_surface, &VideoSurface::restarted, this, [this] {
        if (m_ready)
            return;
        m_ready = true;
        trace(m_video.id, "picture");
        Q_EMIT pictured();
        FrameClock::self().run(m_face, [this](double dt) {
            m_poster = qMax(0.0, m_poster - dt / 0.12);
            m_face->update();
            return m_poster > 0;
        });
    });
    connect(m_surface, &VideoSurface::endReached, this, &ShortCell::finished);
    connect(m_surface, &VideoSurface::failed, this, [this](const QString &e) {
        if (m_retries++ < 1 && YouTube::isReal(m_video.id)) {
            StreamResolver::self().forget(m_video.id);
            QTimer::singleShot(0, this, &ShortCell::load);
        } else {
            m_error = e;
            m_face->update();
            Q_EMIT unplayable();
        }
    });
    connect(&Thumbnails::self(), &Thumbnails::arrived, m_face, [this] {
        if (m_poster > 0)
            m_face->update();
    });
}

void ShortCell::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    m_surface->setGeometry(rect());
    m_face->setGeometry(rect());
    m_face->raise();
}

void ShortCell::assign(int index, const Video &v)
{
    if (index == m_index && v.id == m_video.id)
        return;
    trace(v.id, "assigned");
    m_index = index;
    m_video = v;
    m_ready = false;
    m_poster = 1;
    m_retries = 0;
    m_error.clear();
    m_surface->setPaused(true);
    m_surface->beginLoading();
    m_face->update();
    load();
    QTimer::singleShot(12000, this, [this, id = v.id] { // an answer that never came: once more, from the start
        if (id == m_video.id && !m_ready && m_error.isEmpty() && m_retries++ < 1) {
            StreamResolver::self().forget(id);
            m_surface->beginLoading();
            load();
        }
    });
}

void ShortCell::load()
{
    const QString id = m_video.id;
    if (!YouTube::isReal(id)) {
        m_surface->open(ShortsView::sampleClip());
        return;
    }
    StreamResolver::self().get(id, this, [this, id](const QJsonObject &o, const QString &error) {
        if (id != m_video.id)
            return;
        trace(id, error.isEmpty() ? "resolved" : "refused");
        const auto s = error.isEmpty() ? StreamResolver::streams(o, -ShortsPool::width()) : StreamResolver::Streams();
        if (!s.address.isEmpty()) {
            m_surface->setStreams(s.video, s.audio);
            m_surface->open(s.address, 0, StreamResolver::userAgent(o), s.sound);
        } else if (error.isEmpty()) {
            m_surface->open(YouTube::url(id));
        } else {
            m_error = QString(error).remove(QRegularExpression(u"^\\[youtube\\] \\S+: "_s));
            m_face->update();
            Q_EMIT unplayable();
        }
    });
}

void ShortCell::setActive(bool on)
{
    m_active = on;
    m_surface->setAhead(on ? 25 : 3); // the line belongs to what is watched, then to the beginnings of the others
    if (!on) {
        m_surface->setPaused(true);
        if (m_surface->position() > 0.05 && m_ready)
            m_surface->seek(0);
    } else {
        m_surface->setPaused(false, false);
    }
}

void ShortCell::setSpeedNow(double s)
{
    m_surface->setSpeed(s);
}

void ShortCell::flash()
{
    m_flash = 1;
    FrameClock::self().run(this, [this](double dt) {
        m_flash = m_surface->paused() ? qMax(0.55, m_flash - dt * 2) : qMax(0.0, m_flash - dt * 2.2); // stays while paused
        m_face->update();
        return m_flash > (m_surface->paused() ? 0.551 : 0.0);
    });
}
