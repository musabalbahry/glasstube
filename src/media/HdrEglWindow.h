// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <QWindow>

#include <functional>

class QWindow;

/// What VideoSurface needs from the window an HDR picture is drawn into, however that window gets its OpenGL
/// surface. `init` is called once the OpenGL context exists (and is current), `paint` for every frame with the
/// framebuffer and its size in pixels, `gone` just before the context is destroyed.
class HdrTarget
{
public:
    virtual ~HdrTarget() = default;
    std::function<void()> init, gone;
    std::function<void(int, int, int)> paint;
    virtual QWindow *win() = 0;
    virtual bool ready() const = 0; ///< the OpenGL context exists
    virtual void makeCurrent() = 0;
    virtual void doneCurrent() = 0;
    virtual int fboFormat() const = 0; ///< the OpenGL name of the surface's pixel format, for mpv
};

/// The HDR window for graphics drivers on which Qt cannot get a deep enough surface. NVIDIA's has no window surface
/// with 10 bits a channel on Wayland, only one with 16-bit floats, and Qt's config chooser cannot ask for floats
/// (QSurfaceFormat has no word for them). So this window sets its own EGL surface up, on the wl_surface Qt made for
/// it: Qt still places it, tags it BT.2020/PQ and hands it input; only the OpenGL side is done here.
class HdrEglWindow : public QWindow, public HdrTarget
{
public:
    /// Whether the driver has such a surface at all (asked once).
    static bool possible();

    HdrEglWindow();
    ~HdrEglWindow() override;
    QWindow *win() override { return this; }
    bool ready() const override { return m_context != nullptr; }
    void makeCurrent() override;
    void doneCurrent() override;
    int fboFormat() const override { return 0x881A; /* GL_RGBA16F */ }
    void frameShown(); ///< the compositor has shown the last frame (from the frame callback)

protected:
    bool event(QEvent *e) override;
    void exposeEvent(QExposeEvent *) override;

private:
    bool createContext();
    bool createSurface();
    void dropSurface();
    void render();

    void *m_display = nullptr; // EGLDisplay, Qt's
    void *m_config = nullptr; // EGLConfig
    void *m_context = nullptr; // EGLContext
    void *m_surface = nullptr; // EGLSurface
    struct wl_egl_window *m_native = nullptr;
    struct wl_surface *m_wl = nullptr; // Qt's; a new one after every hide
    struct wl_callback *m_frame = nullptr;
    QSize m_pixels;
    bool m_waiting = false; // a frame is with the compositor; the next one is drawn when it says so
    bool m_dirty = false;
};
