// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "cards/CardPreview.h"

#include "app/TabPage.h"
#include "cards/CardMenu.h"
#include "cards/PreviewFace.h"
#include "cards/VideoDelegate.h"
#include "cards/VideoModel.h"
#include "cards/VideoView.h"
#include "folders/Folder.h"
#include "media/Thumbnails.h"
#include "media/VideoSurface.h"
#include "settings/Settings.h"
#include "shorts/ShortsView.h"
#include "theme/FrameClock.h"
#include "youtube/StreamResolver.h"
#include "youtube/YouTube.h"

#include <QNetworkInformation>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QTimer>
using namespace Qt::StringLiterals;

PreviewFace *CardPreview::face() const
{
    return static_cast<PreviewFace *>(m_faceWidget.data());
}

VideoView *CardPreview::view() const
{
    return qobject_cast<VideoView *>(m_viewWidget.data());
}

CardPreview &CardPreview::self()
{
    static auto *c = new CardPreview;
    return *c;
}

bool CardPreview::wanted()
{
    return Settings::Look::previews.get();
}

void CardPreview::setWanted(bool on)
{
    Settings::Look::previews.set(on);
    if (!on)
        self().stop();
}

bool CardPreview::enabled()
{
    if (!wanted())
        return false;
    static const bool known = QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Metered);
    return !known || !QNetworkInformation::instance()->isMetered();
}

bool CardPreview::showing() const
{
    return m_surface && m_surface->isVisible();
}

double CardPreview::position(const QString &id) const
{
    return showing() && m_video.id == id && face() && face()->veil < 0.5 ? m_surface->position() : 0;
}

void CardPreview::start(VideoView *on, const QModelIndex &i)
{
    const Video v = i.data(VideoModel::VideoRole).value<Video>();
    if (!enabled() || v.kind != Video::Video_ || v.id.isEmpty() || v.live || v.upcoming || (m_index == i && showing()))
        return;
    if (const auto *f = Folder::in(Folder::hostOf(on)); f && !f->isAncestorOf(on)) // there is a window over it
        return;
    stop();
    m_viewWidget = on;
    m_index = i;
    m_video = v;
    const int request = ++m_request;
    const auto play = [this, request, v](const QString &address, const QString &agent, const QString &sound, const QString &a, const QString &b) {
        if (request != m_request || !view() || !m_index.isValid())
            return;
        if (const auto *f = Folder::in(Folder::hostOf(view())); f && !f->isAncestorOf(view()))
            return;
        if (!m_surface) {
            m_surface = new VideoSurface(view()->viewport());
            m_surface->setMinimumSize(40, 24);
            m_surface->setAttribute(Qt::WA_TransparentForMouseEvents);
            m_surface->setLooping(true);
            m_surface->setKeepsAwake(false); // a preview under the pointer does not hold off the screen lock
            m_surface->setMaxHeight(480);
            m_faceWidget = new PreviewFace(m_surface);
            face()->video = m_surface;
            connect(m_surface, &VideoSurface::positionChanged, face(), qOverload<>(&QWidget::update));
            connect(m_surface, &VideoSurface::restarted, this, [this] {
                if (!face() || face()->veil < 1)
                    return;
                FrameClock::self().run(face(), [this](double dt) {
                    if (!face())
                        return false;
                    face()->veil = qMax(0.0, face()->veil - dt / 0.18);
                    face()->update();
                    return face()->veil > 0;
                });
            });
            connect(m_surface, &VideoSurface::failed, this, &CardPreview::stop);
        } else if (m_surface->parentWidget() != view()->viewport()) {
            m_surface->setParent(view()->viewport());
        }
        connect(view()->verticalScrollBar(), &QScrollBar::valueChanged, this, &CardPreview::stop, Qt::UniqueConnection);
        connect(view()->horizontalScrollBar(), &QScrollBar::valueChanged, this, &CardPreview::stop, Qt::UniqueConnection);
        m_surface->setMuted(true);
        m_surface->setPaused(false);
        face()->veil = 1;
        place();
        face()->poster = Thumbnails::self().get(v, m_surface->size(), m_surface->devicePixelRatioF());
        m_surface->show();
        m_surface->raise();
        face()->show();
        if (auto *m = view()->cardMenu())
            m->raise();
        m_surface->setStreams(a, b);
        m_surface->open(address, v.startSeconds > 10 ? v.startSeconds : v.seconds > 240 ? 12 : 0, agent, sound); // past the greeting
    };
    if (!YouTube::isReal(v.id)) {
        play(ShortsView::sampleClip(), {}, {}, {}, {});
        return;
    }
    StreamResolver::self().get(v.id, this, [play](const QJsonObject &o, const QString &error) {
        if (!error.isEmpty())
            return;
        const auto s = StreamResolver::streams(o, 480); // small, so it starts at once and costs little
        if (!s.address.isEmpty())
            play(s.address, StreamResolver::userAgent(o), s.sound, s.video, s.audio);
    });
}

void CardPreview::place()
{
    if (!m_surface || !view() || !m_index.isValid())
        return;
    const QRect r
        = VideoDelegate::liftedThumbRect(view()->layout(), view()->visualRect(m_index), view()->viewport()->rect()); // Where the grown card's picture is
    m_surface->setCornerRadius(8);
    m_surface->setGeometry(r);
    face()->setGeometry(QRect(QPoint(), r.size()));
}

void CardPreview::stop()
{
    ++m_request;
    if (m_surface && m_surface->isVisible()) {
        m_surface->hide();
        m_surface->setPaused(true);
        m_surface->beginLoading();
    }
    m_index = QPersistentModelIndex();
    m_video = {};
}

void CardPreview::hover(const QPoint &at)
{
    if (!showing() || !view() || !face() || face()->veil > 0.5)
        return;
    const QRect r = m_surface->geometry();
    if (r.contains(at) && at.y() > r.bottom() - 14)
        m_surface->seek(m_surface->duration() * qBound(0.0, double(at.x() - r.left()) / r.width(), 0.98), false);
}

bool CardPreview::click(const QPoint &at)
{
    if (!showing() || !face() || face()->veil > 0.5 || !face()->speaker().translated(m_surface->pos()).contains(at))
        return false;
    m_surface->setMuted(!m_surface->muted());
    face()->update();
    return true;
}
