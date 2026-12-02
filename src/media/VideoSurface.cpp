// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "media/VideoSurface.h"

#include "media/MediaCache.h"
#include "settings/Settings.h"
#include "youtube/StreamResolver.h"
#include "youtube/YouTube.h"

#include <QBitmap>
#include <QCoreApplication>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QSet>
#include <QImage>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QPainter>
#include <QThreadPool>
#include <QTimer>
#include <QVarLengthArray>
#include <QVector2D>

#include <cmath>
#include <mpv/client.h>
#include <mpv/render_gl.h>
using namespace Qt::StringLiterals;

static void *getProc(void *, const char *name)
{
    auto *c = QOpenGLContext::currentContext();
    return c ? reinterpret_cast<void *>(c->getProcAddress(QByteArray(name))) : nullptr;
}

void VideoSurface::useDesktopGL()
{
    QSurfaceFormat f = QSurfaceFormat::defaultFormat();
    f.setRenderableType(QSurfaceFormat::OpenGL);
    f.setProfile(QSurfaceFormat::CoreProfile);
    f.setVersion(3, 3);
    QSurfaceFormat::setDefaultFormat(f);
    // Lets the surface move into the picture-in-picture window without losing its context.
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
}

// While a video plays on a surface that is shown, the desktop is asked not to lock the screen or turn it off
// (org.freedesktop.ScreenSaver.Inhibit). One inhibition for all surfaces; it is released when the last one pauses,
// ends, is hidden or goes away, and by the desktop if the app crashes.
namespace
{
class Awake : public QObject
{
public:
    static Awake &self()
    {
        static Awake a;
        return a;
    }
    void set(const VideoSurface *s, bool on)
    {
        if (on)
            m_on.insert(s);
        else
            m_on.remove(s);
        apply();
    }

private:
    void apply()
    {
        const bool want = !m_on.isEmpty();
        if (!want)
            m_refused = false; // nothing plays: the next video asks once more
        if (m_busy || want == (m_cookie != 0) || (want && m_refused))
            return;
        m_busy = true;
        auto msg = want ? QDBusMessage::createMethodCall(service, path, iface, u"Inhibit"_s)
                        : QDBusMessage::createMethodCall(service, path, iface, u"UnInhibit"_s);
        if (want)
            msg << u"GlassTube"_s << u"Playing a video"_s;
        else
            msg << std::exchange(m_cookie, 0u);
        auto *w = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg), this);
        connect(w, &QDBusPendingCallWatcher::finished, this, [this, want](QDBusPendingCallWatcher *w) {
            w->deleteLater();
            m_busy = false;
            if (want) {
                const QDBusPendingReply<uint> r = *w;
                if (r.isError()) {
                    // no such service (some desktops, test sessions): not asked again until playback stops,
                    // or it would be asked without end
                    m_refused = true;
                    qWarning("screen saver inhibit failed: %s", qPrintable(r.error().message()));
                } else
                    m_cookie = r.value();
            }
            apply(); // the wish may have changed meanwhile
        });
    }
    static constexpr auto service = "org.freedesktop.ScreenSaver";
    static constexpr auto path = "/org/freedesktop/ScreenSaver";
    static constexpr auto iface = "org.freedesktop.ScreenSaver";
    QSet<const VideoSurface *> m_on;
    uint m_cookie = 0;
    bool m_busy = false;
    bool m_refused = false; // the last Inhibit failed
};
}

VideoSurface::VideoSurface(QWidget *parent)
    : QOpenGLWidget(parent)
{
    setMinimumSize(160, 90);
    connect(this, &VideoSurface::stateChanged, this, &VideoSurface::updateAwake);
    m_maxHeight = qMax(0, Settings::Player::quality.get()); // the quality last chosen in the player's menu
}

void VideoSurface::updateAwake()
{
    // a card preview, or a video whose picture is not decoded (sound only), keeps nothing awake
    Awake::self().set(this, m_keepsAwake && playing() && isVisible() && m_decode);
}

void VideoSurface::showEvent(QShowEvent *e)
{
    QOpenGLWidget::showEvent(e);
    updateAwake();
}

void VideoSurface::hideEvent(QHideEvent *e)
{
    QOpenGLWidget::hideEvent(e);
    updateAwake();
}

VideoSurface::~VideoSurface()
{
    Awake::self().set(this, false);
    if (m_mpv)
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
    if (m_context)
        disconnect(m_context, &QOpenGLContext::aboutToBeDestroyed, this, &VideoSurface::releaseRenderContext);
    releaseRenderContext();
    if (m_mpv)
        mpv_terminate_destroy(m_mpv);
}

void VideoSurface::start()
{
    m_mpv = mpv_create();
    if (!m_mpv)
        qFatal("mpv_create failed (is LC_NUMERIC set to C?)");
    const std::pair<const char *, const char *> options[] = {
        {"vo", "libmpv"},
        {"hwdec", "nvdec,vaapi,nvdec-copy,vaapi-copy"},
        {"hwdec-codecs", "all"},
        {"keep-open", "yes"},
        {"keep-open-pause", "no"},
        {"background", "color"},
        {"background-color", "#000000"},
        {"sub-visibility", "no"},
        {"osd-level", "0"},
        {"ytdl", "yes"},
        {"sid", "no"},
        {"cache", "yes"},
        {"demuxer-max-bytes", "150MiB"},
        {"demuxer-max-back-bytes", "50MiB"},
        {"cache-secs", "90"},
        {"cache-pause-wait", "0.3"},
        {"demuxer-lavf-probe-info", "nostreams"},
    };
    for (const auto &[k, v] : options)
        mpv_set_option_string(m_mpv, k, v);
    // mpv's own yt-dlp (used when a video is handed over as a link) takes the same cookies
    // (one key=[value] list: libmpv refuses ytdl-raw-options-append; [] keeps commas in a value)
    const QStringList common = YouTube::commonArguments();
    QStringList raw;
    for (qsizetype i = 0; i + 1 < common.size(); i += 2)
        raw << common[i].mid(2) + u"=["_s + common[i + 1] + u']';
    if (!raw.isEmpty() && mpv_set_option_string(m_mpv, "ytdl-raw-options", raw.join(u',').toUtf8().constData()) < 0)
        qWarning("mpv refused ytdl-raw-options");
    if (qEnvironmentVariableIsSet("GLASSTUBE_MUTE"))
        mpv_set_option_string(m_mpv, "ao", "null");
    const auto extra = qgetenv("GLASSTUBE_MPV").split(','); // key=value,… for debugging
    for (const QByteArray &kv : extra)
        if (const int eq = kv.indexOf('='); eq > 0)
            mpv_set_option_string(m_mpv, kv.left(eq).constData(), kv.mid(eq + 1).constData());
    if (mpv_initialize(m_mpv) < 0)
        qFatal("mpv_initialize failed");
    MediaCache::attach(m_mpv);
    for (const char *d : {"time-pos", "duration", "demuxer-cache-time"})
        mpv_observe_property(m_mpv, 0, d, MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "eof-reached", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "dwidth", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 0, "dheight", MPV_FORMAT_INT64);
    mpv_set_wakeup_callback(
        m_mpv,
        [](void *self) {
            auto *s = static_cast<VideoSurface *>(self);
            QMetaObject::invokeMethod(s, &VideoSurface::drainEvents, Qt::QueuedConnection);
        },
        this);
    // Whatever was set before mpv existed.
    set("pause", m_paused ? "yes" : "no");
    set("volume", QByteArray::number(m_volume));
    set("mute", m_muted ? "yes" : "no");
    set("speed", QByteArray::number(m_speed));
    set("cache-secs", QByteArray::number(m_ahead));
    set("loop-file", m_loop ? "inf" : "no");
    applyLook();
}

void VideoSurface::set(const char *property, const QByteArray &value)
{
    if (!m_mpv)
        return;
    const char *v = value.constData();
    mpv_set_property_async(m_mpv, 0, property, MPV_FORMAT_STRING, &v);
}

void VideoSurface::command(std::initializer_list<QByteArray> args)
{
    if (!m_mpv)
        return;
    QVarLengthArray<const char *, 8> a;
    for (const QByteArray &s : args)
        a << s.constData();
    a << nullptr;
    mpv_command_async(m_mpv, 0, a.data());
}

QString VideoSurface::property(const char *name) const
{
    char *v = m_mpv ? mpv_get_property_string(m_mpv, name) : nullptr;
    const QString s = QString::fromUtf8(v);
    mpv_free(v);
    return s;
}

QString VideoSurface::gpuDecoder() const
{
    const QString s = property("hwdec-current");
    return s == "no"_L1 ? QString() : s;
}

QString VideoSurface::videoFacts() const
{
    return u"%1 %2x%3 %4 fps"_s.arg(property("video-format"), property("video-params/w"), property("video-params/h"),
                                    QString::number(property("container-fps").toDouble(), 'f', 0));
}

void VideoSurface::beginLoading()
{
    m_file.clear();
    m_videoKey.clear();
    m_audioKey.clear();
    m_pos = m_buffered = m_duration = 0;
    m_ended = m_captions = false;
    m_error.clear();
    m_loading = true;
    command({"stop"});
    Q_EMIT positionChanged();
    Q_EMIT stateChanged();
}

void VideoSurface::fail(const QString &message)
{
    m_loading = false;
    m_error = message;
    Q_EMIT stateChanged();
}

void VideoSurface::open(const QString &file, double start, const QString &userAgent, const QString &sound)
{
    m_sound = sound;
    m_file = file;
    m_start = start;
    m_agent = userAgent;
    m_pos = start;
    m_buffered = m_duration = 0;
    m_ended = false;
    m_error.clear();
    m_loading = !file.isEmpty();
    if (m_render)
        load();
    Q_EMIT positionChanged();
    Q_EMIT stateChanged();
}

void VideoSurface::setStreams(const QString &video, const QString &audio)
{
    m_videoKey = video;
    m_audioKey = audio;
}

void VideoSurface::prepareSeek(double seconds)
{
    for (const QString &k : {m_videoKey, m_audioKey})
        if (!k.isEmpty())
            MediaCache::self().prepare(k, seconds);
}

bool VideoSurface::seekReady(double seconds) const
{
    return m_videoKey.isEmpty() || MediaCache::self().ready(m_videoKey, seconds);
}

void VideoSurface::load()
{
    if (m_file.isEmpty())
        return;
    set("ytdl-format", m_maxHeight ? QByteArray("bv*[height<=%]+ba/b[height<=%]/b").replace("%", QByteArray::number(m_maxHeight)) : QByteArray("bv*+ba/b"));
    set("start", m_start > 0 ? QByteArray::number(m_start, 'f', 2) : QByteArray("none"));
    set("pause", m_paused ? "yes" : "no"); // whatever the last file ended with
    set("user-agent", m_agent.isEmpty() ? QByteArray("libmpv") : m_agent.toUtf8());
    if (m_sound.isEmpty())
        command({"loadfile", m_file.toUtf8()});
    else // per-file option, so it cannot leak into the next video
        command({"loadfile", m_file.toUtf8(), "replace", "-1", "audio-file=%" + QByteArray::number(m_sound.toUtf8().size()) + "%" + m_sound.toUtf8()});
}

void VideoSurface::setMaxHeight(int h)
{
    if (h == m_maxHeight)
        return;
    m_maxHeight = h;
    Q_EMIT qualityRequested(h);
    Q_EMIT stateChanged();
}

void VideoSurface::setCaptionsAvailable(bool on)
{
    m_captions = on;
    if (on && m_subs)
        Q_EMIT subtitlesWanted();
    Q_EMIT stateChanged();
}

void VideoSurface::setVideoDecoding(bool on)
{
    if (on == m_decode)
        return;
    m_decode = on;
    set("vid", on ? "auto" : "no");
    updateAwake();
}

void VideoSurface::setPaused(bool paused, bool request)
{
    if (!paused && request && (m_paused || m_ended) && m_playRequest)
        m_playRequest();
    if (!paused && m_ended) { // play again
        m_ended = false;
        seek(0);
    } else if (m_paused == paused) {
        return;
    }
    m_paused = paused;
    set("pause", paused ? "yes" : "no");
    Q_EMIT stateChanged();
}

void VideoSurface::seek(double seconds, bool exact)
{
    m_pos = m_duration > 0 ? qBound(0.0, seconds, m_duration) : qMax(0.0, seconds);
    if (m_ended && m_pos < m_duration - 0.1) {
        if (!m_paused && m_playRequest)
            m_playRequest();
        m_ended = false;
        Q_EMIT stateChanged();
    }
    const bool ready = seekReady(m_pos);
    Q_EMIT seekStarted(m_pos, ready);
    command({"seek", QByteArray::number(m_pos, 'f', 3), exact ? "absolute+exact" : "absolute+keyframes"});
    Q_EMIT positionChanged();
}

void VideoSurface::stepFrame(bool forward)
{
    setPaused(true);
    command({forward ? "frame-step" : "frame-back-step"});
}

void VideoSurface::setVolume(int percent)
{
    m_volume = qBound(0, percent, 100);
    set("volume", QByteArray::number(m_volume));
    if (m_muted && m_volume > 0)
        setMuted(false);
    Q_EMIT stateChanged();
}

void VideoSurface::setMuted(bool muted)
{
    m_muted = muted;
    set("mute", muted ? "yes" : "no");
    Q_EMIT stateChanged();
}

double VideoSurface::mostPan(double zoom)
{
    return (1 - std::exp2(-zoom)) / 2;
}

QRectF VideoSurface::pictureRect() const
{
    const QSizeF s = m_size;
    if (s.isEmpty())
        return rect();
    const QSizeF f = s.scaled(size(), Qt::KeepAspectRatio);
    return {(width() - f.width()) / 2, (height() - f.height()) / 2, f.width(), f.height()};
}

void VideoSurface::setLook(Look l)
{
    l.zoom = qBound(0.0, l.zoom, 3.0);
    const double most = mostPan(l.zoom);
    l.panX = qBound(-most, l.panX, most);
    l.panY = qBound(-most, l.panY, most);
    for (int *v : {&l.contrast, &l.brightness, &l.saturation, &l.gamma, &l.hue})
        *v = qBound(-100, *v, 100);
    if (l == m_look)
        return;
    m_look = l;
    applyLook();
    Q_EMIT lookChanged();
}

void VideoSurface::applyLook()
{
    set("video-zoom", QByteArray::number(m_look.zoom, 'f', 4));
    set("video-pan-x", QByteArray::number(m_look.panX, 'f', 5));
    set("video-pan-y", QByteArray::number(m_look.panY, 'f', 5));
    set("contrast", QByteArray::number(m_look.contrast));
    set("brightness", QByteArray::number(m_look.brightness));
    set("saturation", QByteArray::number(m_look.saturation));
    set("gamma", QByteArray::number(m_look.gamma));
    set("hue", QByteArray::number(m_look.hue));
}

void VideoSurface::zoomAt(const QPointF &at, double by)
{
    const QRectF p = pictureRect();
    const QPointF c = at - p.center();
    const double s0 = std::exp2(m_look.zoom);
    Look l = m_look;
    l.zoom = qBound(0.0, l.zoom + by, 3.0);
    const double s1 = std::exp2(l.zoom);
    // The point of the picture there, as a part of it from its middle, stays there.
    l.panX = c.x() / (s1 * p.width()) - (c.x() / (s0 * p.width()) - m_look.panX);
    l.panY = c.y() / (s1 * p.height()) - (c.y() / (s0 * p.height()) - m_look.panY);
    setLook(l);
}

void VideoSurface::panBy(const QPointF &pixels)
{
    const QRectF p = pictureRect();
    const double s = std::exp2(m_look.zoom);
    Look l = m_look;
    l.panX += pixels.x() / (s * p.width());
    l.panY += pixels.y() / (s * p.height());
    setLook(l);
}

/// Drawn once more, off screen and at its own size: mpv's own command cannot read pictures
/// that a graphics card decoded.
void VideoSurface::screenshot(const QString &file, std::function<void(bool)> done)
{
    if (!m_mpv || !m_render || m_size.isEmpty() || m_loading || m_shooting) {
        done(false);
        return;
    }
    m_shooting = true;
    const bool plain = m_look.plain();
    if (!plain) { // without zoom and colors, and without showing that
        setUpdatesEnabled(false);
        const Look mine = std::exchange(m_look, Look());
        applyLook();
        m_look = mine;
    }
    QTimer::singleShot(plain ? 0 : 90, this, [this, file, done, plain] {
        const QImage img = renderOnce(m_size);
        m_shooting = false;
        if (!plain) {
            applyLook();
            QTimer::singleShot(60, this, [this] {
                setUpdatesEnabled(true);
                update();
            });
        }
        if (img.isNull()) {
            done(false);
            return;
        }
        QThreadPool::globalInstance()->start([guard = QPointer(this), img, file, done] { // a large PNG takes a moment
            const bool ok = img.save(file, "PNG", 60);
            QMetaObject::invokeMethod(
                qApp,
                [guard, done, ok] {
                    if (guard)
                        done(ok);
                },
                Qt::QueuedConnection);
        });
    });
}

QImage VideoSurface::renderOnce(const QSize &size)
{
    if (!m_render || !context())
        return {};
    makeCurrent();
    QImage img;
    {
        auto *f = context()->functions();
        QOpenGLFramebufferObject target(size);
        if (target.isValid()) {
            f->glDisable(GL_BLEND);
            f->glBlendFunc(GL_ONE, GL_ZERO);
            mpv_opengl_fbo fbo {int(target.handle()), size.width(), size.height(), 0};
            int flip = 1, wait = 0;
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
                {MPV_RENDER_PARAM_FLIP_Y, &flip},
                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &wait},
                {MPV_RENDER_PARAM_INVALID, nullptr},
            };
            if (mpv_render_context_render(m_render, params) >= 0)
                img = target.toImage().convertToFormat(QImage::Format_RGB888);
        }
    }
    doneCurrent();
    update();
    return img;
}

void VideoSurface::setAhead(int seconds)
{
    m_ahead = seconds;
    set("cache-secs", QByteArray::number(m_ahead));
}

void VideoSurface::setSpeed(double speed)
{
    m_speed = qBound(0.25, speed, 2.0);
    set("speed", QByteArray::number(m_speed));
    Q_EMIT stateChanged();
}

void VideoSurface::setLooping(bool loop)
{
    m_loop = loop;
    set("loop-file", loop ? "inf" : "no");
    Q_EMIT stateChanged();
}

void VideoSurface::setSubtitles(bool on)
{
    m_subs = on;
    if (on && m_captions)
        Q_EMIT subtitlesWanted();
    Q_EMIT stateChanged();
}

void VideoSurface::setCornerRadius(int px)
{
    if (px == m_radius)
        return;
    m_radius = px;
    updateMask();
    update();
}

void VideoSurface::resizeEvent(QResizeEvent *e)
{
    updateMask();
    QOpenGLWidget::resizeEvent(e);
}

// Two halves: the mask lets the glass behind be painted in the corners, and
// cutCorners() makes the picture itself transparent there, with smooth edges.
void VideoSurface::updateMask()
{
    if (m_radius <= 0) {
        clearMask();
        return;
    }
    QBitmap b(size());
    b.clear();
    QPainter p(&b);
    p.setBrush(Qt::color1);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(rect(), m_radius, m_radius);
    p.end();
    setMask(b);
}

void VideoSurface::cutCorners(const QSize &pixels, qreal dpr)
{
    auto *f = context()->functions();
    if (!m_cut) {
        m_cut = std::make_unique<QOpenGLShaderProgram>();
        m_cut->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(#version 330 core
            void main() { vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); })");
        m_cut->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(#version 330 core
            uniform vec2 size; uniform float radius; out vec4 color;
            void main() {
                vec2 q = abs(gl_FragCoord.xy - size * 0.5) - size * 0.5 + radius;
                float d = length(max(q, 0.0)) - radius;
                color = vec4(clamp(0.5 - d, 0.0, 1.0));
            })");
        m_cut->link();
        m_vao = std::make_unique<QOpenGLVertexArrayObject>();
        m_vao->create();
    }
    m_vao->bind();
    m_cut->bind();
    m_cut->setUniformValue("size", QVector2D(pixels.width(), pixels.height()));
    m_cut->setUniformValue("radius", float(m_radius * dpr));
    f->glViewport(0, 0, pixels.width(), pixels.height());
    f->glEnable(GL_BLEND);
    f->glBlendFunc(GL_ZERO, GL_SRC_ALPHA); // multiply what is there by the coverage
    f->glDrawArrays(GL_TRIANGLES, 0, 3);
    f->glDisable(GL_BLEND);
    m_cut->release();
    m_vao->release();
}

void VideoSurface::initializeGL()
{
    // Moving to another top-level destroys the context; drop mpv's renderer with it.
    m_context = context();
    connect(m_context, &QOpenGLContext::aboutToBeDestroyed, this, &VideoSurface::releaseRenderContext,
            Qt::ConnectionType(Qt::DirectConnection | Qt::UniqueConnection));
    const bool first = !m_mpv;
    if (first)
        start();
    mpv_opengl_init_params gl {getProc, nullptr};
    // mpv's VA-API interop opens its VA display from the native one; without it direct vaapi never starts
    // and mpv falls back to vaapi-copy or the processor (issue #2).
    mpv_render_param display {MPV_RENDER_PARAM_INVALID, nullptr};
#if QT_CONFIG(wayland)
    if (auto *wl = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        display = {MPV_RENDER_PARAM_WL_DISPLAY, wl->display()};
#endif
#if QT_CONFIG(xcb)
    if (auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>(); x11 && !display.data)
        display = {MPV_RENDER_PARAM_X11_DISPLAY, x11->display()};
#endif
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
        display,
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    if (mpv_render_context_create(&m_render, m_mpv, params) < 0) {
        qWarning("mpv: no OpenGL renderer");
        m_render = nullptr;
        return;
    }
    mpv_render_context_set_update_callback(
        m_render,
        [](void *self) {
            auto *s = static_cast<VideoSurface *>(self);
            QMetaObject::invokeMethod(s, &VideoSurface::frameReady, Qt::QueuedConnection);
        },
        this);
    if (first)
        load();
}

void VideoSurface::frameReady()
{
    if (isVisible()) {
        update();
        return;
    }
    // In a hidden tab: consume the frame without drawing it, or mpv stalls waiting for us.
    if (!m_render || !(mpv_render_context_update(m_render) & MPV_RENDER_UPDATE_FRAME))
        return;
    makeCurrent();
    int skip = 1;
    mpv_render_param params[] = {{MPV_RENDER_PARAM_SKIP_RENDERING, &skip}, {MPV_RENDER_PARAM_INVALID, nullptr}};
    mpv_render_context_render(m_render, params);
    doneCurrent();
}

void VideoSurface::releaseRenderContext()
{
    if (!m_render)
        return;
    makeCurrent();
    mpv_render_context_free(m_render);
    m_render = nullptr;
    m_cut.reset();
    m_vao.reset();
    doneCurrent();
}

void VideoSurface::paintGL()
{
    auto *f = context()->functions();
    f->glClearColor(0, 0, 0, 1);
    f->glClear(GL_COLOR_BUFFER_BIT);
    // Qt enters paintGL with blending on; mpv assumes it is off, and its video passes
    // turn to noise as soon as any blend mode has been set (subtitles, rounded corners).
    f->glDisable(GL_BLEND);
    f->glBlendFunc(GL_ONE, GL_ZERO);
    if (m_render) {
        const qreal dpr = devicePixelRatioF();
        mpv_opengl_fbo fbo {int(defaultFramebufferObject()), qRound(width() * dpr), qRound(height() * dpr), 0};
        int flip = 1;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
            {MPV_RENDER_PARAM_FLIP_Y, &flip},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        mpv_render_context_render(m_render, params);
    }
    // Force alpha to 1: otherwise the desktop can show through the video.
    f->glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    f->glDisable(GL_SCISSOR_TEST);
    f->glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    f->glClearColor(0, 0, 0, 1);
    f->glClear(GL_COLOR_BUFFER_BIT);
    f->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (m_radius > 0)
        cutCorners(size() * devicePixelRatioF(), devicePixelRatioF());
}

void VideoSurface::drainEvents()
{
    while (mpv_event *e = mpv_wait_event(m_mpv, 0)) {
        if (e->event_id == MPV_EVENT_NONE)
            break;
        if (e->event_id == MPV_EVENT_PLAYBACK_RESTART) {
            Q_EMIT restarted();
            if (m_loading) {
                m_loading = false;
                Trace::mark("picture");
                Q_EMIT stateChanged();
            }
            continue;
        }
        if (e->event_id == MPV_EVENT_END_FILE) {
            const auto *end = static_cast<mpv_event_end_file *>(e->data);
            if (end->reason == MPV_END_FILE_REASON_ERROR) {
                m_loading = false;
                m_error = QString::fromUtf8(mpv_error_string(end->error));
                Q_EMIT failed(m_error);
                Q_EMIT stateChanged();
            }
            continue;
        }
        if (e->event_id != MPV_EVENT_PROPERTY_CHANGE)
            continue;
        auto *p = static_cast<mpv_event_property *>(e->data);
        const QByteArrayView name(p->name);
        if (p->format == MPV_FORMAT_DOUBLE) {
            (name == "duration" ? m_duration : name == "time-pos" ? m_pos : m_buffered) = *static_cast<double *>(p->data);
            Q_EMIT positionChanged();
        } else if (p->format == MPV_FORMAT_FLAG && name == "eof-reached") {
            const bool end = *static_cast<int *>(p->data);
            if (end != m_ended) {
                m_ended = end;
                // keep-open pauses mpv at the end; keep our own flag in step
                set("pause", m_paused ? "yes" : "no");
                Q_EMIT stateChanged();
                if (end)
                    Q_EMIT endReached();
            }
        } else if (p->format == MPV_FORMAT_INT64) {
            const int v = int(*static_cast<int64_t *>(p->data));
            name == "dwidth" ? m_size.setWidth(v) : m_size.setHeight(v);
        }
    }
}
