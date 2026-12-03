// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include <QHash>
#include <QOpenGLWidget>
#include <QPointer>

#include <functional>
#include <memory>

class QOpenGLFramebufferObject;
class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;
struct mpv_handle;
struct mpv_render_context;
class HdrTarget;

/// libmpv drawn into a QOpenGLWidget. Always opaque, even in a translucent window.
/// mpv itself starts on first show, so background tabs cost nothing until visited.
///
/// HDR. A QOpenGLWidget is composited into its window's 8-bit sRGB picture, so through it an HDR video can only be
/// shown tone-mapped. To show it as HDR the surface puts two windows of its own on top of itself, both children of
/// the top-level window and placed by hand where the widget is:
///   1. the HDR window: 10 bits a channel, tagged BT.2020/PQ; mpv draws into it and the compositor shows it as HDR
///      next to the sRGB interface around it (Wayland color management);
///   2. the overlay host: a transparent sRGB window above the first. Whatever is drawn over the picture (the player's
///      controls, captions) has to live in it, see overlayHost(): a widget of the main window would be UNDER the picture.
/// The widget itself then paints nothing. This needs Wayland, and a top-level window with an alpha channel (Glass sees
/// to that), because Qt only gives the overlay host a transparent buffer inside such a window.
/// docs/playback.md has the whole story.
class VideoSurface : public QOpenGLWidget
{
    Q_OBJECT
public:
    explicit VideoSurface(QWidget *parent = nullptr);
    /// Call before QApplication: desktop OpenGL (Qt on Wayland may pick ES) and shared contexts.
    static void useDesktopGL();
    ~VideoSurface() override;

    /// A file, an address, or what StreamResolver gave; `start` in seconds.
    void open(const QString &file, double start = 0, const QString &userAgent = {}, const QString &sound = {});
    /// MediaCache keys behind the current source; lets seeks be prepared.
    void setStreams(const QString &video, const QString &audio);
    QSize videoSize() const { return m_size; }
    bool seekReady(double seconds) const;
    void beginLoading(); // shows the spinner while an address is looked up
    void fail(const QString &message);
    QString source() const { return m_file; }
    void setCaptionsAvailable(bool on); // drawn by the overlay
    void setVideoDecoding(bool on); // off keeps the sound only
    bool videoDecoding() const { return m_decode; }
    void setPaused(bool paused);
    void setKeepsAwake(bool on) { m_keepsAwake = on; updateAwake(); } // off for card previews
    bool loading() const { return m_loading; }
    /// Who decodes: "nvdec", "vaapi", … or empty for the processor. And what: "av1 1920x1080 60 fps".
    QString gpuDecoder() const;
    QString videoFacts() const;
    /// What is really happening, for the player's menu: "SDR", "HDR" (an HDR stream shown as HDR) or
    /// "HDR → SDR" (an HDR stream that mpv maps down, because it cannot be shown as HDR here).
    QString dynamicRange() const;
    QString property(const char *name) const;
    /// Whether a video in the window of `in` would be shown as HDR now: the "HDR videos" setting allows it
    /// (GLASSTUBE_HDR=1 or =0 overrides the setting), the platform can do it, and on "automatic" the screen the window
    /// is on is in HDR mode. Ask before choosing a stream: StreamResolver takes the HDR format only when this says yes.
    static bool hdrPossible(const QWidget *in);
    /// An HDR window that got no renderer turns HDR off until the app is started again; this turns it back on.
    /// For the tests, which share one process.
    static void forgetHdrFailure();
    /// Call before open(): the stream that follows is an HDR one and is to be shown as HDR (see the class comment),
    /// or it is not. Switching in the middle of a file works too.
    void setHdrOutput(bool on);
    bool hdrOutput() const { return m_hdrOut; }
    /// The parent for anything drawn over the picture: this widget, or the overlay host while HDR is shown.
    /// overlayHostChanged() says when to move there or back.
    QWidget *overlayHost();
    /// The picture as it is shown now, in sRGB: grabFramebuffer(), or what the HDR window shows, mapped down.
    QImage grab();
    QString error() const { return m_error; }
    void setMaxHeight(int h); // 0 = best; for links
    int maxHeight() const { return m_maxHeight; }
    bool paused() const { return m_paused; }
    bool ended() const { return m_ended; }
    bool playing() const { return m_render && !m_paused && !m_ended; }
    double position() const { return m_pos; }
    double duration() const { return m_duration; }
    double buffered() const { return m_buffered; }
    int volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    int m_ahead = 90;
    double speed() const { return m_speed; }
    bool looping() const { return m_loop; }
    bool hasSubtitles() const { return m_captions; }
    bool subtitles() const { return m_subs; }

    void seek(double seconds, bool exact = true);
    /// The person may seek there next.
    void prepareSeek(double seconds);
    void stepFrame(bool forward);
    void setVolume(int percent);
    void setMuted(bool muted);
    /// How the picture is shown. Zoom doubles the size with every 1; pan is in parts of the zoomed picture.
    struct Look
    {
        double zoom = 0, panX = 0, panY = 0;
        int contrast = 0, brightness = 0, saturation = 0, gamma = 0, hue = 0;
        bool operator==(const Look &) const = default;
        bool plain() const { return *this == Look(); }
    };
    const Look &look() const { return m_look; }
    void setLook(Look l);
    static double mostPan(double zoom); // until its edge is at the edge
    /// Keeps the point under `at` (in this widget) where it is.
    void zoomAt(const QPointF &at, double by);
    void panBy(const QPointF &pixels);
    QRectF pictureRect() const; // of the whole picture without zoom
    /// The decoded picture itself, without what is drawn over it.
    void screenshot(const QString &file, std::function<void(bool ok)> done);
    void setSpeed(double speed);
    void setAhead(int seconds); // how much is read before it is needed
    void setLooping(bool loop);
    void setSubtitles(bool on);
    void setCornerRadius(int px);
    int cornerRadius() const { return m_radius; }
    QSize sizeHint() const override { return {960, 540}; }

Q_SIGNALS:
    void positionChanged();
    void stateChanged();
    void endReached();
    void seekStarted(double seconds, bool ready);
    void restarted(); // a seek or load has produced a picture
    void failed(const QString &message);
    void qualityRequested(int height);
    void subtitlesWanted();
    void lookChanged();
    void overlayHostChanged(); // what is drawn over the picture has to move into overlayHost() now

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    bool event(QEvent *e) override;

private:
    void updateAwake(); // keeps the screen on while a video plays where it can be seen
    bool m_keepsAwake = true;
    // HDR (see the class comment). mpv has one renderer (m_render), and it belongs to one OpenGL context: the
    // widget's, or the HDR window's while m_hdrOut. Changing over frees it in one and creates it in the other.
    bool m_hdrOut = false; // the picture is drawn by m_hdrWin, as HDR
    bool m_hdrWish = false; // setHdrOutput(true) came before mpv was started; initializeGL() acts on it
    bool m_revive = false; // the renderer was swapped in the middle of a file: mpv has to take up the picture again
    HdrTarget *m_hdrWin = nullptr; // both are made on first use and only hidden afterwards
    QWidget *m_overHost = nullptr;
    void enterHdr();
    void leaveHdr();
    void makeHdrWindows();
    void tellMpvTheTarget(); // BT.2020/PQ while HDR is shown, mpv's own choice otherwise
    void attachHdr(); // makes the two windows children of the top-level this widget is in now, and shows them
    void placeHdr(); // puts them where this widget is
    void createRender(); // mpv's renderer, in the context that is current
    bool renderCurrent(); // makes the context that owns m_render current; false if there is none
    void renderDone();
    void paintHdr(int fbo, int w, int h); // the HDR window's paintGL()
    void start();
    void load();
    void drainEvents();
    void frameReady();
    void releaseRenderContext();
    void updateMask();

    void cutCorners(const QSize &pixels, qreal dpr);
    void cutCornersWith(std::unique_ptr<QOpenGLShaderProgram> &cut, std::unique_ptr<QOpenGLVertexArrayObject> &vao, const QSize &pixels, qreal dpr);
    std::unique_ptr<QOpenGLShaderProgram> m_cutHdr; // the same, in the HDR window's context
    std::unique_ptr<QOpenGLVertexArrayObject> m_vaoHdr;
    void set(const char *property, const QByteArray &value);
    void applyLook();
    Look m_look;
    QImage renderOnce(const QSize &size);
    QImage renderOncePlain(const QSize &size);
    bool m_shooting = false;
    void command(std::initializer_list<QByteArray> args);

    mpv_handle *m_mpv = nullptr;
    mpv_render_context *m_render = nullptr;
    QPointer<QOpenGLContext> m_context;
    QString m_file, m_error, m_agent, m_sound, m_videoKey, m_audioKey;
    double m_start = 0;
    QSize m_size;
    bool m_decode = true, m_captions = false;
    int m_maxHeight = 1080;
    bool m_loading = false;
    bool m_paused = false, m_ended = false, m_muted = false, m_loop = false, m_subs = false;
    int m_volume = 100, m_radius = 0;
    std::unique_ptr<QOpenGLShaderProgram> m_cut;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
    double m_pos = 0, m_duration = 0, m_buffered = 0, m_speed = 1;
};
