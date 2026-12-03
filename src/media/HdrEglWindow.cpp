// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "media/HdrEglWindow.h"

#include <QColorSpace>
#include <QGuiApplication>
#include <QOpenGLContext>

#ifdef GLASSTUBE_OWN_EGL
#include <qpa/qplatformnativeinterface.h>

#include <EGL/egl.h>
#include <wayland-client.h>
#include <wayland-egl.h>

namespace
{
constexpr EGLint ComponentType = 0x3339, Float = 0x333B; // EGL_EXT_pixel_format_float

/// Qt's EGL display: the surface has to be made on the display the wl_surface belongs to.
EGLDisplay qtDisplay()
{
    static EGLDisplay display = [] {
        QOpenGLContext plain;
        auto *egl = plain.create() ? plain.nativeInterface<QNativeInterface::QEGLContext>() : nullptr;
        return egl ? egl->display() : EGL_NO_DISPLAY;
    }();
    return display;
}

/// A window config with 16-bit floats for desktop OpenGL, or null.
EGLConfig floatConfig()
{
    static EGLConfig config = [] {
        const EGLDisplay display = qtDisplay();
        const char *ext = display ? eglQueryString(display, EGL_EXTENSIONS) : nullptr;
        if (!ext || !strstr(ext, "EGL_EXT_pixel_format_float") || !strstr(ext, "EGL_KHR_surfaceless_context"))
            return EGLConfig(nullptr);
        const EGLint want[] = {EGL_SURFACE_TYPE,
                               EGL_WINDOW_BIT,
                               EGL_RENDERABLE_TYPE,
                               EGL_OPENGL_BIT,
                               ComponentType,
                               Float,
                               EGL_RED_SIZE,
                               16,
                               EGL_GREEN_SIZE,
                               16,
                               EGL_BLUE_SIZE,
                               16,
                               EGL_DEPTH_SIZE,
                               0,
                               EGL_NONE};
        EGLConfig found = nullptr;
        EGLint n = 0;
        return eglChooseConfig(display, want, &found, 1, &n) && n > 0 ? found : EGLConfig(nullptr);
    }();
    return config;
}

void frameDone(void *self, wl_callback *, uint32_t)
{
    static_cast<HdrEglWindow *>(self)->frameShown();
}
const wl_callback_listener frameListener = {frameDone};
}

bool HdrEglWindow::possible()
{
    return QGuiApplication::platformName() == QLatin1String("wayland") && floatConfig() != nullptr;
}

HdrEglWindow::HdrEglWindow()
{
    setSurfaceType(QSurface::OpenGLSurface);
    QSurfaceFormat f = QSurfaceFormat::defaultFormat();
    f.setColorSpace(QColorSpace(QColorSpace::Bt2100Pq)); // from this Qt tells the compositor what the pixels mean
    setFormat(f);
    setFlag(Qt::WindowTransparentForInput);
    m_display = qtDisplay();
    m_config = floatConfig();
}

HdrEglWindow::~HdrEglWindow()
{
    if (m_context) {
        makeCurrent();
        gone();
        doneCurrent();
    }
    dropSurface();
    if (m_context)
        eglDestroyContext(m_display, m_context);
}

bool HdrEglWindow::createContext()
{
    if (m_context || !m_config)
        return m_context != nullptr;
    eglBindAPI(EGL_OPENGL_API);
    const EGLint core[]
        = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    m_context = eglCreateContext(m_display, m_config, EGL_NO_CONTEXT, core);
    if (!m_context) {
        qWarning("HDR: no OpenGL context for the float surface (EGL error 0x%x)", eglGetError());
        return false;
    }
    makeCurrent();
    init();
    doneCurrent();
    return true;
}

// The wl_surface is Qt's and lives from show to hide, so the EGL surface on it does too.
bool HdrEglWindow::createSurface()
{
    if (m_surface)
        return true;
    m_wl = static_cast<wl_surface *>(QGuiApplication::platformNativeInterface()->nativeResourceForWindow("surface", this));
    m_pixels = size() * devicePixelRatio();
    if (!m_wl || m_pixels.isEmpty())
        return false;
    m_native = wl_egl_window_create(m_wl, m_pixels.width(), m_pixels.height());
    m_surface = m_native ? eglCreateWindowSurface(m_display, m_config, reinterpret_cast<EGLNativeWindowType>(m_native), nullptr) : nullptr;
    if (!m_surface) {
        qWarning("HDR: no float window surface (EGL error 0x%x)", eglGetError());
        dropSurface();
        return false;
    }
    return true;
}

void HdrEglWindow::dropSurface()
{
    if (m_frame)
        wl_callback_destroy(m_frame);
    m_frame = nullptr;
    m_waiting = false;
    if (m_surface) {
        eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(m_display, m_surface);
    }
    m_surface = nullptr;
    if (m_native)
        wl_egl_window_destroy(m_native);
    m_native = nullptr;
    m_wl = nullptr;
}

// Qt does not know this context. Whatever it had current is given up first, so that it makes its own current again
// before it next draws, and does not take ours for its own.
void HdrEglWindow::makeCurrent()
{
    if (auto *qt = QOpenGLContext::currentContext())
        qt->doneCurrent();
    eglBindAPI(EGL_OPENGL_API);
    const EGLSurface to = m_surface ? m_surface : EGL_NO_SURFACE; // without a surface: enough to create and free things
    eglMakeCurrent(m_display, to, to, m_context);
}

void HdrEglWindow::doneCurrent()
{
    eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}

// One frame. The swap does not wait (interval 0): the next frame is drawn when the compositor's frame callback
// says this one was shown, which also stops the drawing while the window is covered.
void HdrEglWindow::render()
{
    m_dirty = false;
    if (!isExposed() || !createSurface() || !createContext())
        return;
    const QSize pixels = size() * devicePixelRatio();
    if (pixels != m_pixels && !pixels.isEmpty()) {
        m_pixels = pixels;
        wl_egl_window_resize(m_native, pixels.width(), pixels.height(), 0, 0);
    }
    makeCurrent();
    eglSwapInterval(m_display, 0);
    paint(0, m_pixels.width(), m_pixels.height());
    if (m_frame)
        wl_callback_destroy(m_frame);
    m_frame = wl_surface_frame(m_wl);
    wl_callback_add_listener(m_frame, &frameListener, this);
    m_waiting = true;
    eglSwapBuffers(m_display, m_surface);
    doneCurrent();
}

void HdrEglWindow::frameShown()
{
    if (m_frame)
        wl_callback_destroy(m_frame);
    m_frame = nullptr;
    m_waiting = false;
    if (m_dirty)
        render();
}

bool HdrEglWindow::event(QEvent *e)
{
    if (e->type() == QEvent::UpdateRequest) {
        QWindow::event(e); // Qt notes that the request was delivered, or it would send no further one
        m_dirty = true;
        if (!m_waiting)
            render();
        return true;
    }
    if (e->type() == QEvent::Hide || e->type() == QEvent::PlatformSurface)
        dropSurface(); // Qt destroys the wl_surface next
    return QWindow::event(e);
}

void HdrEglWindow::exposeEvent(QExposeEvent *)
{
    if (isExposed())
        render(); // at once, also while a frame is out: a new size must not wait for a covered window
    else
        dropSurface();
}

#else // no EGL or Wayland headers when this was built

bool HdrEglWindow::possible()
{
    return false;
}
HdrEglWindow::HdrEglWindow() = default;
HdrEglWindow::~HdrEglWindow() = default;
bool HdrEglWindow::createContext()
{
    return false;
}
bool HdrEglWindow::createSurface()
{
    return false;
}
void HdrEglWindow::dropSurface() { }
void HdrEglWindow::render() { }
void HdrEglWindow::makeCurrent() { }
void HdrEglWindow::doneCurrent() { }
void HdrEglWindow::frameShown() { }
bool HdrEglWindow::event(QEvent *e)
{
    return QWindow::event(e);
}
void HdrEglWindow::exposeEvent(QExposeEvent *) { }
#endif
