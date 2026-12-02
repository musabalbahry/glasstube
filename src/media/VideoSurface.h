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

/// libmpv drawn into a QOpenGLWidget. Always opaque, even in a translucent window.
/// mpv itself starts on first show, so background tabs cost nothing until visited.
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
    void setKeepsAwake(bool on) { m_keepsAwake = on; updateAwake(); } // off for card previews
    void setPaused(bool paused, bool request = true);
    void setPlayRequestHandler(std::function<void()> handler) { m_playRequest = std::move(handler); }
    bool loading() const { return m_loading; }
    /// Who decodes: "nvdec", "vaapi", … or empty for the processor. And what: "av1 1920x1080 60 fps".
    QString gpuDecoder() const;
    QString videoFacts() const;
    QString property(const char *name) const;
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

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    void updateAwake(); // keeps the screen on while a video plays where it can be seen
    bool m_keepsAwake = true;
    std::function<void()> m_playRequest;
    void start();
    void load();
    void drainEvents();
    void frameReady();
    void releaseRenderContext();
    void updateMask();

    void cutCorners(const QSize &pixels, qreal dpr);
    void set(const char *property, const QByteArray &value);
    void applyLook();
    Look m_look;
    QImage renderOnce(const QSize &size);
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
