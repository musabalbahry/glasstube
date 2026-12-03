// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "media/VideoSurface.h"

#include "media/HdrEglWindow.h"
#include "media/HdrScreen.h"
#include "media/MediaCache.h"
#include "settings/Settings.h"
#include "youtube/StreamResolver.h"
#include "youtube/YouTube.h"

#include <QBitmap>
#include <QColorSpace>
#include <QCoreApplication>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QImage>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWindow>
#include <QPainter>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QVarLengthArray>
#include <QVector2D>
#include <QWindow>

#include <cmath>
#include <mpv/client.h>
#include <mpv/render_gl.h>
using namespace Qt::StringLiterals;

#ifdef GLASSTUBE_OWN_EGL
extern "C" void (*eglGetProcAddress(const char *))(void);
static void *ownEglProc(const char *name)
{
    return reinterpret_cast<void *>(eglGetProcAddress(name));
}
#else
static void *ownEglProc(const char *)
{
    return nullptr;
}
#endif

static void *getProc(void *, const char *name)
{
    if (auto *c = QOpenGLContext::currentContext())
        return reinterpret_cast<void *>(c->getProcAddress(QByteArray(name)));
    return ownEglProc(name); // HdrEglWindow's context, which Qt does not know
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

static bool s_hdrBroken = false; // an HDR window was shown and still got no renderer: HDR is not tried again

/// The few OpenGL calls paintHdr() makes itself, looked up by name: the HDR window's context may be one Qt does not
/// know (HdrEglWindow), and then there is no QOpenGLFunctions to ask.
struct PlainGl
{
    using U = unsigned;
    void (*glClearColor)(float, float, float, float);
    void (*glClear)(U);
    void (*glDisable)(U);
    void (*glBindFramebuffer)(U, U);
    void (*glColorMask)(unsigned char, unsigned char, unsigned char, unsigned char);
    void (*glGenTextures)(int, U *);
    void (*glBindTexture)(U, U);
    void (*glTexImage2D)(U, int, int, int, int, int, U, U, const void *);
    void (*glGenFramebuffers)(int, U *);
    void (*glFramebufferTexture2D)(U, U, U, U, int);
    U (*glCheckFramebufferStatus)(U);
    void (*glReadPixels)(int, int, int, int, U, U, void *);
    void (*glDeleteTextures)(int, const U *);
    void (*glDeleteFramebuffers)(int, const U *);
    static const PlainGl *current()
    {
        static PlainGl qt, own; // the functions are the same for every context of one kind
        PlainGl &f = QOpenGLContext::currentContext() ? qt : own;
        if (!f.glClear)
            f.lookUp();
        return &f;
    }

private:
    template<typename F>
    static void get(F &to, const char *name)
    {
        to = reinterpret_cast<F>(getProc(nullptr, name));
    }
    void lookUp()
    {
        get(glClearColor, "glClearColor");
        get(glClear, "glClear");
        get(glDisable, "glDisable");
        get(glBindFramebuffer, "glBindFramebuffer");
        get(glColorMask, "glColorMask");
        get(glGenTextures, "glGenTextures");
        get(glBindTexture, "glBindTexture");
        get(glTexImage2D, "glTexImage2D");
        get(glGenFramebuffers, "glGenFramebuffers");
        get(glFramebufferTexture2D, "glFramebufferTexture2D");
        get(glCheckFramebufferStatus, "glCheckFramebufferStatus");
        get(glReadPixels, "glReadPixels");
        get(glDeleteTextures, "glDeleteTextures");
        get(glDeleteFramebuffers, "glDeleteFramebuffers");
    }
};

// The window an HDR video is drawn into: 10 bits a channel and tagged BT.2020/PQ. From the color space in the
// format, Qt on Wayland tells the compositor what the pixels mean (wp_color_management_v1), and the compositor shows
// them as HDR next to the sRGB windows around. VideoSurface gives it the three things to do: `init` once its OpenGL
// context exists, `paint` for every frame, `gone` just before the context is destroyed.
class HdrVideoWindow : public QOpenGLWindow, public HdrTarget
{
public:
    QWindow *win() override { return this; }
    bool ready() const override { return context() != nullptr; }
    void makeCurrent() override { QOpenGLWindow::makeCurrent(); }
    void doneCurrent() override { QOpenGLWindow::doneCurrent(); }
    int fboFormat() const override { return 0x8059; /* GL_RGB10_A2 */ }
    HdrVideoWindow()
    {
        QSurfaceFormat f = deepFormat();
        f.setColorSpace(QColorSpace(QColorSpace::Bt2100Pq));
        f.setSwapInterval(0); // repaints are paced by the compositor's frame callbacks; a blocking swap would stall the interface
        setFormat(f);
        setFlag(Qt::WindowTransparentForInput); // the pointer belongs to the overlay host above it
    }

    /// A surface format with at least 10 bits a channel that the graphics driver can really give, found by trying:
    /// 10 bits first, then 16. Not every driver has one: NVIDIA's has none for a Wayland window that Qt can ask for,
    /// and asking anyway leaves the window without an OpenGL context. Invalid (version 0) when there is none; then
    /// HdrEglWindow is the other way to an HDR window.
    static QSurfaceFormat deepFormat()
    {
        static const QSurfaceFormat found = [] {
            for (int bits : {10, 16}) {
                QSurfaceFormat f = QSurfaceFormat::defaultFormat();
                f.setRedBufferSize(bits);
                f.setGreenBufferSize(bits);
                f.setBlueBufferSize(bits);
                f.setAlphaBufferSize(bits == 10 ? 2 : 16);
                QOpenGLContext probe;
                probe.setFormat(f);
                if (probe.create() && probe.format().redBufferSize() >= 10)
                    return f;
            }
            QSurfaceFormat none;
            none.setVersion(0, 0);
            return none;
        }();
        return found;
    }
    static bool deepFormatExists() { return deepFormat().majorVersion() > 0; }

protected:
    void initializeGL() override
    {
        connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] { gone(); }, Qt::DirectConnection);
        init();
    }
    void paintGL() override
    {
        const qreal dpr = devicePixelRatio();
        paint(int(defaultFramebufferObject()), qRound(width() * dpr), qRound(height() * dpr));
    }
};

namespace
{
/// The second window, above the picture: the player's controls and captions are moved into it. Transparent wherever
/// they draw nothing; a QWidget would otherwise fill itself with the window color.
class OverlayHost : public QWidget
{
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(rect(), Qt::transparent);
    }
};
}

bool VideoSurface::hdrPossible(const QWidget *in)
{
    // Wayland for the color management, and a top-level with an alpha channel: only inside one does Qt give the
    // overlay host a transparent buffer (in an opaque one every buffer is XRGB, and the host would be a black sheet
    // over the picture). Glass::install() turns the attribute on.
    if (!in || QGuiApplication::platformName() != "wayland"_L1 || !in->window()->testAttribute(Qt::WA_TranslucentBackground))
        return false;
    // The setting decides ("auto", "on", "off"); GLASSTUBE_HDR=1 or =0 overrides it, for trying things out.
    QString mode = Settings::Player::hdr.get();
    if (qEnvironmentVariableIsSet("GLASSTUBE_HDR"))
        mode = qEnvironmentVariableIntValue("GLASSTUBE_HDR") > 0 ? u"on"_s : u"off"_s;
    if (mode == "off"_L1 || s_hdrBroken)
        return false;
    // GLASSTUBE_HDR_DRIVER=none stands in for a graphics driver without any deep surface (and =broken, in
    // createRender(), for one whose HDR window gets no renderer), so that the tests can see both ways back to SDR.
    const bool none = qEnvironmentVariable("GLASSTUBE_HDR_DRIVER") == "none"_L1;
    if (none || (!HdrVideoWindow::deepFormatExists() && !HdrEglWindow::possible())) {
        static bool said = false;
        if (!said)
            qInfo("HDR: the graphics driver has no window surface deeper than 8 bits; HDR videos are played as SDR");
        said = true;
        return false;
    }
    // "auto": only when the screen is in HDR mode. On an SDR screen the compositor would map the HDR picture down
    // itself; YouTube's own SDR version looks better than that.
    return mode == "on"_L1 || HdrScreen::of(in->window()->screen()).hdr();
}

void VideoSurface::forgetHdrFailure()
{
    s_hdrBroken = false;
}

QWidget *VideoSurface::overlayHost()
{
    return m_hdrOut && m_overHost ? m_overHost : this;
}

void VideoSurface::setHdrOutput(bool on)
{
    m_hdrWish = on;
    if (!m_mpv || on == m_hdrOut)
        return; // before the first show: initializeGL() looks at the wish
    on ? enterHdr() : leaveHdr();
}

// m_render lives in the HDR window's context while HDR is shown, and in the widget's otherwise. Everything that
// touches it outside paintGL()/paintHdr() goes through these two.
bool VideoSurface::renderCurrent()
{
    if (m_hdrOut) {
        if (!m_hdrWin || !m_hdrWin->ready())
            return false;
        m_hdrWin->makeCurrent();
        return true;
    }
    if (!context())
        return false;
    makeCurrent();
    return true;
}

void VideoSurface::renderDone()
{
    m_hdrOut ? m_hdrWin->doneCurrent() : doneCurrent();
}

// From the widget to the HDR window: mpv's renderer is freed in the widget's context and made anew in the window's
// (at once if that context exists already, else from the window's initializeGL()), the two windows are put in place,
// and mpv is told to write BT.2020/PQ instead of mapping the picture down to sRGB.
void VideoSurface::enterHdr()
{
    if (m_hdrOut)
        return;
    m_revive = m_render != nullptr;
    releaseRenderContext(); // the widget's
    m_hdrOut = true;
    if (!m_hdrWin) {
        makeHdrWindows();
    } else if (m_hdrWin->ready()) {
        m_hdrWin->makeCurrent();
        createRender();
        m_hdrWin->doneCurrent();
    }
    attachHdr();
    tellMpvTheTarget();
    Q_EMIT overlayHostChanged();
    update();
    // The probe in deepFormat() should have said no already, but a driver can also fail later, when the window's
    // surface is made. Then there is no renderer and the picture would wait forever: go back to the widget, where
    // mpv maps the picture down, and do not offer HDR again.
    QTimer::singleShot(3000, this, [this] {
        if (!m_hdrOut || m_render || !isVisible() || !m_hdrWin->win()->isExposed())
            return;
        qWarning("HDR: the HDR window got no OpenGL renderer; playing without HDR from now on");
        s_hdrBroken = true;
        leaveHdr();
    });
}

// The two windows, made once and only hidden afterwards. The HDR window creates mpv's renderer itself, from its
// initializeGL(), since its OpenGL context only exists once it is shown.
void VideoSurface::makeHdrWindows()
{
    // Qt's own way where the driver has a 10-bit surface; else (NVIDIA) a window with its own float surface.
    // GLASSTUBE_HDR_EGL=1 picks the second everywhere, for trying it out.
    if (HdrVideoWindow::deepFormatExists() && !qEnvironmentVariableIntValue("GLASSTUBE_HDR_EGL"))
        m_hdrWin = new HdrVideoWindow;
    else
        m_hdrWin = new HdrEglWindow;
    m_hdrWin->init = [this] { createRender(); };
    m_hdrWin->paint = [this](int fbo, int w, int h) { paintHdr(fbo, w, h); };
    m_hdrWin->gone = [this] {
        if (m_hdrOut && m_render) {
            mpv_render_context_free(m_render);
            m_render = nullptr;
        }
    };
    m_overHost = new OverlayHost(nullptr, Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    m_overHost->setAttribute(Qt::WA_TranslucentBackground);
    m_overHost->setAttribute(Qt::WA_NoSystemBackground);
    m_overHost->setAttribute(Qt::WA_ShowWithoutActivating);
    m_overHost->setMouseTracking(true);
    m_overHost->winId();
    // The host is never the active window, and a style's colors for inactive windows are grey (the seek bar's
    // accent turned dark grey): it gets the main window's colors, with the active ones used for both.
    QPalette pal = window()->palette();
    for (int role = 0; role < QPalette::NColorRoles; ++role)
        pal.setBrush(QPalette::Inactive, QPalette::ColorRole(role), pal.brush(QPalette::Active, QPalette::ColorRole(role)));
    m_overHost->setPalette(pal);
    m_overHost->setFont(window()->font());
}

// What mpv renders for: BT.2020/PQ up to what the screen can show at its brightest (mpv maps brighter parts of the
// video down to that) while HDR is shown; otherwise its own choice, which is sRGB here.
void VideoSurface::tellMpvTheTarget()
{
    if (!m_hdrOut) {
        set("target-prim", "auto");
        set("target-trc", "auto");
        set("target-peak", "auto");
        set("dither-depth", "auto");
        return;
    }
    int peak = qEnvironmentVariableIntValue("GLASSTUBE_HDR_PEAK");
    if (peak <= 0) {
        const HdrScreen::Info screen = HdrScreen::of(window()->screen());
        peak = screen.hdr() ? qRound(screen.max) : 1000;
    }
    set("target-prim", "bt.2020");
    set("target-trc", "pq");
    set("target-peak", QByteArray::number(peak));
    // mpv cannot tell how deep a float surface is and would round the picture to 8 bits ("Dither to 8").
    set("dither-depth", m_hdrWin && m_hdrWin->fboFormat() == 0x881A ? "no" : "auto");
}

// And back: the renderer returns to the widget, the two windows are hidden (they are kept for the next time), and
// mpv maps an HDR picture down again.
void VideoSurface::leaveHdr()
{
    if (!m_hdrOut)
        return;
    if (m_render && m_hdrWin->ready()) {
        m_hdrWin->makeCurrent();
        mpv_render_context_free(m_render);
        m_render = nullptr;
        m_hdrWin->doneCurrent();
        m_revive = true;
    }
    m_hdrOut = false;
    m_hdrWish = false;
    Q_EMIT overlayHostChanged(); // while the host is still shown
    m_hdrWin->win()->hide();
    m_overHost->hide();
    tellMpvTheTarget();
    if (context()) { // contexts are shared, so the widget keeps its own when it moves to another top-level
        makeCurrent();
        createRender();
        doneCurrent();
    }
    update();
}

// The two windows are children of the top-level's QWindow, not of this widget: QWidget::createWindowContainer() would
// turn every ancestor of the picture into a native window too, and repainting all of those made playback stutter
// (the HDR window got 5 to 10 frames a second). So they do not follow the widget by themselves: this is called
// whenever it is shown, and placeHdr() whenever it may have moved.
void VideoSurface::attachHdr()
{
    QWindow *top = window()->windowHandle();
    if (!top || !isVisible())
        return; // showEvent() comes back here
    if (!window()->testAttribute(Qt::WA_TranslucentBackground)) { // nothing transparent could be drawn over the picture
        leaveHdr();
        return;
    }
    if (m_hdrWin->win()->parent() != top)
        m_hdrWin->win()->setParent(top);
    if (m_overHost->windowHandle()->parent() != top)
        m_overHost->windowHandle()->setParent(top);
    placeHdr();
    m_hdrWin->win()->show();
    m_overHost->show();
    m_overHost->windowHandle()->raise();
}

// Where the widget is inside its top-level. An ancestor can move it without any event reaching the widget (a
// layout, a scroll), so frameReady() calls this for every frame; it does nothing when the place is the same.
void VideoSurface::placeHdr()
{
    if (!m_hdrOut || !m_hdrWin)
        return;
    const QRect r(mapTo(window(), QPoint(0, 0)), size());
    if (m_hdrWin->win()->geometry() != r)
        m_hdrWin->win()->setGeometry(r);
    if (m_overHost->geometry() != r)
        m_overHost->setGeometry(r);
}

// What the HDR window paints: the frame, straight into the window's 10-bit framebuffer. The internal format is passed
// to mpv so that it renders at that depth instead of assuming 8 bits.
void VideoSurface::paintHdr(int fbo, int w, int h)
{
    const PlainGl *f = PlainGl::current();
    f->glClearColor(0, 0, 0, 1);
    f->glClear(GL_COLOR_BUFFER_BIT);
    f->glDisable(GL_BLEND);
    if (!m_render || !m_hdrOut)
        return;
    mpv_opengl_fbo target {fbo, w, h, m_hdrWin->fboFormat()};
    int flip = 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &target},
        {MPV_RENDER_PARAM_FLIP_Y, &flip},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    mpv_render_context_render(m_render, params);
    // Opaque, except for the rounded corners, as in the widget.
    f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    f->glDisable(GL_SCISSOR_TEST);
    f->glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    f->glClearColor(0, 0, 0, 1);
    f->glClear(GL_COLOR_BUFFER_BIT);
    f->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // No rounded corners here: Qt only gets 10-bit (and 16-bit) surfaces WITHOUT an alpha channel from EGL on
    // Wayland (XR30 / XB48, whatever alpha size is asked for; measured), so cut corners come out black, not clear.
    // cutCornersWith() stays for the day a surface with alpha can be had.
}

// For screenshots and thumbnails of an HDR video: a picture in BT.2020/PQ, 16 bits a channel, as sRGB.
// Each value goes through the PQ curve to light (a table, in multiples of plain white = 203 nits), the colors from
// BT.2020 to BT.709, and brightness above white is rolled off (Reinhard, up to `peakNits`) rather than cut, so that
// highlights keep their shape. Then the sRGB curve.
static QImage pqToSrgb(const QImage &in, double peakNits)
{
    const QImage src = in.convertToFormat(QImage::Format_RGBA64);
    QImage out(src.size(), QImage::Format_RGB888);
    static std::vector<float> linear; // PQ code value -> multiples of plain white (203 nits)
    if (linear.empty()) {
        linear.resize(65536);
        const double m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
        for (int i = 0; i < 65536; ++i) {
            const double p = std::pow(i / 65535.0, 1 / m2);
            linear[i] = float(10000.0 * std::pow(qMax(p - c1, 0.0) / (c2 - c3 * p), 1 / m1) / 203.0);
        }
    }
    const float white = float(qMax(1.0, peakNits / 203.0)), w2 = white * white;
    const auto toByte = [](float v) {
        v = qBound(0.0f, v, 1.0f);
        v = v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f;
        return uchar(v * 255.0f + 0.5f);
    };
    for (int y = 0; y < src.height(); ++y) {
        const auto *from = reinterpret_cast<const quint16 *>(src.constScanLine(y));
        uchar *to = out.scanLine(y);
        for (int x = 0; x < src.width(); ++x, from += 4, to += 3) {
            const float r2 = linear[from[0]], g2 = linear[from[1]], b2 = linear[from[2]];
            float c[3] = {1.6605f * r2 - 0.5876f * g2 - 0.0728f * b2, -0.1246f * r2 + 1.1329f * g2 - 0.0083f * b2, -0.0182f * r2 - 0.1006f * g2 + 1.1187f * b2};
            const float most = qMax(c[0], qMax(c[1], c[2]));
            const float scale = most > 0 ? (most * (1 + most / w2) / (1 + most)) / most : 1; // Reinhard, on the brightest channel
            for (int k = 0; k < 3; ++k)
                to[k] = toByte(c[k] * scale);
        }
    }
    return out;
}

QImage VideoSurface::grab()
{
    if (!m_hdrOut)
        return grabFramebuffer();
    return renderOnce(size() * devicePixelRatioF());
}

bool VideoSurface::event(QEvent *e)
{
    // Moving to another top-level (picture-in-picture and back): the two windows are taken out of the old one,
    // which may be destroyed, and attachHdr() puts them into the new one when this widget is shown there.
    if (e->type() == QEvent::ParentAboutToChange && m_hdrOut && m_hdrWin) {
        m_hdrWin->win()->hide();
        m_overHost->hide();
        m_hdrWin->win()->setParent(nullptr);
        m_overHost->windowHandle()->setParent(nullptr);
    }
    return QOpenGLWidget::event(e);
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
    if (m_hdrOut && m_hdrWin)
        attachHdr();
    updateAwake();
}

void VideoSurface::hideEvent(QHideEvent *e)
{
    QOpenGLWidget::hideEvent(e);
    if (m_hdrOut && m_hdrWin) {
        m_hdrWin->win()->hide();
        m_overHost->hide();
    }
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
    if (m_hdrWin) {
        if (m_hdrWin->ready()) {
            m_hdrWin->makeCurrent();
            m_cutHdr.reset();
            m_vaoHdr.reset();
            m_hdrWin->doneCurrent();
        }
        m_hdrWin->gone = [] { };
        delete m_hdrWin;
    }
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
    return u"%1 %2x%3 %4 fps \u00b7 %5"_s.arg(property("video-format"), property("video-params/w"), property("video-params/h"),
                                              QString::number(property("container-fps").toDouble(), 'f', 0), dynamicRange());
}

// What is really happening, not what a setting says. The stream is HDR when mpv decodes PQ or HLG;
// this surface always hands the desktop an sRGB picture, so an HDR stream is shown tone-mapped ("HDR -> SDR").
QString VideoSurface::dynamicRange() const
{
    const QString gamma = property("video-params/gamma");
    const bool hdrStream = gamma == "pq"_L1 || gamma == "hlg"_L1;
    return !hdrStream ? u"SDR"_s : m_hdrOut ? u"HDR"_s : u"HDR \u2192 SDR"_s;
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

void VideoSurface::setPaused(bool paused)
{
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

// renderOnce() in a context Qt does not know (HdrEglWindow's): the same, with OpenGL called by hand. One picture in
// BT.2020/PQ into a 16-bit texture, read back and mapped to sRGB.
QImage VideoSurface::renderOncePlain(const QSize &size)
{
    const PlainGl *f = PlainGl::current();
    if (!f->glReadPixels || !f->glCheckFramebufferStatus || size.isEmpty())
        return {};
    unsigned texture = 0, fbo = 0;
    f->glGenTextures(1, &texture);
    f->glBindTexture(GL_TEXTURE_2D, texture);
    f->glTexImage2D(GL_TEXTURE_2D, 0, 0x805B /* GL_RGBA16 */, size.width(), size.height(), 0, GL_RGBA, GL_UNSIGNED_SHORT, nullptr);
    f->glGenFramebuffers(1, &fbo);
    f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    QImage img;
    mpv_opengl_fbo target {int(fbo), size.width(), size.height(), 0x805B};
    int flip = 0, wait = 0; // not flipped: read back, OpenGL's first row is the picture's last, which turns it over
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &target},
        {MPV_RENDER_PARAM_FLIP_Y, &flip},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &wait},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    if (f->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && mpv_render_context_render(m_render, params) >= 0) {
        QImage deep(size, QImage::Format_RGBA64);
        f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        f->glReadPixels(0, 0, size.width(), size.height(), GL_RGBA, GL_UNSIGNED_SHORT, deep.bits());
        img = pqToSrgb(deep, property("target-peak").toDouble());
    }
    f->glBindFramebuffer(GL_FRAMEBUFFER, 0);
    f->glDeleteFramebuffers(1, &fbo);
    f->glDeleteTextures(1, &texture);
    return img;
}

QImage VideoSurface::renderOnce(const QSize &size)
{
    if (!m_render || !renderCurrent())
        return {};
    QImage img;
    if (!QOpenGLContext::currentContext()) {
        img = renderOncePlain(size); // HdrEglWindow's context: Qt's OpenGL classes do not work in it
    } else {
        auto *f = QOpenGLContext::currentContext()->functions();
        // As HDR, mpv writes BT.2020/PQ: 16 bits a channel keep the steps fine, and it is mapped to sRGB afterwards.
        QOpenGLFramebufferObjectFormat format;
        if (m_hdrOut)
            format.setInternalTextureFormat(0x805B /* GL_RGBA16 */);
        QOpenGLFramebufferObject target(size, format);
        if (target.isValid()) {
            f->glDisable(GL_BLEND);
            f->glBlendFunc(GL_ONE, GL_ZERO);
            mpv_opengl_fbo fbo {int(target.handle()), size.width(), size.height(), m_hdrOut ? 0x805B : 0};
            int flip = 1, wait = 0;
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
                {MPV_RENDER_PARAM_FLIP_Y, &flip},
                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &wait},
                {MPV_RENDER_PARAM_INVALID, nullptr},
            };
            if (mpv_render_context_render(m_render, params) >= 0)
                img = m_hdrOut ? pqToSrgb(target.toImage(), property("target-peak").toDouble()) : target.toImage().convertToFormat(QImage::Format_RGB888);
        }
    }
    renderDone();
    m_hdrOut ? m_hdrWin->win()->requestUpdate() : update();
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
    placeHdr();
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
    cutCornersWith(m_cut, m_vao, pixels, dpr);
}

// The same for whichever context is current, each with a program of its own
void VideoSurface::cutCornersWith(std::unique_ptr<QOpenGLShaderProgram> &m_cut, std::unique_ptr<QOpenGLVertexArrayObject> &m_vao, const QSize &pixels,
                                  qreal dpr)
{
    auto *f = QOpenGLContext::currentContext()->functions();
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
    if (m_hdrWish)
        enterHdr();
    else
        createRender();
    if (first)
        load();
}

// mpv's VA-API interop opens its VA display from the native one; without it direct vaapi never starts
// and mpv falls back to vaapi-copy or the processor (issue #2).
static mpv_render_param nativeDisplay()
{
#if QT_CONFIG(wayland)
    if (auto *wl = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        return {MPV_RENDER_PARAM_WL_DISPLAY, wl->display()};
#endif
#if QT_CONFIG(xcb)
    if (auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
        return {MPV_RENDER_PARAM_X11_DISPLAY, x11->display()};
#endif
    return {MPV_RENDER_PARAM_INVALID, nullptr};
}

// mpv's OpenGL renderer, for the context that is current. Called from the widget's initializeGL(), from the HDR
// window's, and when the picture changes over between the two.
void VideoSurface::createRender()
{
    if (m_render || (m_hdrOut && qEnvironmentVariable("GLASSTUBE_HDR_DRIVER") == "broken"_L1))
        return;
    mpv_opengl_init_params gl {getProc, nullptr};
    const mpv_render_param display = nativeDisplay();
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
    // mpv gives the picture up ("Video: no video") when its renderer goes away in the middle of a file;
    // choosing the track again brings it back.
    if (m_revive && !m_file.isEmpty() && m_decode) {
        set("vid", "no");
        set("vid", "auto");
    }
    m_revive = false;
}

void VideoSurface::frameReady()
{
    if (isVisible()) {
        if (m_hdrOut) {
            placeHdr(); // an ancestor may have moved it
            m_hdrWin->win()->requestUpdate();
        } else {
            update();
        }
        return;
    }
    // In a hidden tab: consume the frame without drawing it, or mpv stalls waiting for us.
    if (!m_render || !(mpv_render_context_update(m_render) & MPV_RENDER_UPDATE_FRAME))
        return;
    if (!renderCurrent())
        return;
    int skip = 1;
    mpv_render_param params[] = {{MPV_RENDER_PARAM_SKIP_RENDERING, &skip}, {MPV_RENDER_PARAM_INVALID, nullptr}};
    mpv_render_context_render(m_render, params);
    renderDone();
}

void VideoSurface::releaseRenderContext()
{
    if (!m_render)
        return;
    if (m_hdrOut) { // it lives in the HDR window's context
        if (renderCurrent()) {
            mpv_render_context_free(m_render);
            m_render = nullptr;
            renderDone();
        }
        return;
    }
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
    // As HDR the picture is drawn by the window above this widget. The widget itself is left
    // clear: painted black, it showed as a dark rim where that window's rounded corners fade out.
    if (m_hdrOut) {
        f->glClearColor(0, 0, 0, 0);
        f->glClear(GL_COLOR_BUFFER_BIT);
        return;
    }
    f->glClearColor(0, 0, 0, 1);
    f->glClear(GL_COLOR_BUFFER_BIT);
    // Qt enters paintGL with blending on; mpv assumes it is off, and its video passes
    // turn to noise as soon as any blend mode has been set (subtitles, rounded corners).
    f->glDisable(GL_BLEND);
    f->glBlendFunc(GL_ONE, GL_ZERO);
    if (m_render && !m_hdrOut) { // as HDR it is drawn by the window above this widget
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
