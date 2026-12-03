// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "captions/Captions.h"
#include "comments/CommentsPanel.h"
#include "media/Storyboard.h"
#include "player/OverlayButton.h"
#include "player/OverlaySlider.h"
#include "sponsorblock/SponsorBlock.h"
#include "youtube/YouTube.h"

#include <QAbstractButton>
#include <QElapsedTimer>
#include <QHash>
#include <QPainterPath>
#include <QTimer>
#include <QVariantAnimation>

#include <functional>

class QMenu;
class SeekBar;
class VideoSurface;

/// The youtube.com-style control layer: bar, seek preview, feedback and mouse handling.
class PlayerOverlay : public QWidget
{
    Q_OBJECT
public:
    explicit PlayerOverlay(VideoSurface *video);

    void setVideo(const Video &v, const QList<Chapter> &chapters);
    void setModes(bool theater, bool fullscreen);
    void setPip(bool on);
    void setInfo(const VideoInfo &info); // chapters and qualities, once known
    /// The last picture stays until the next video has one.
    void hold(const QImage &frame);
    void setTimed(const QList<TimedComment> &list);
    void captionSize(int d);
    void captionOpacity(bool window);
    void toggleTimed(); // comments over the video
    void togglePicture(); // zoom, position, colors
    void takeScreenshot();
    class PicturePanel *picturePanel() const { return m_picture; }
    const QPainterPath &heatLine() const { return m_heatLine; }
    /// Where one wrote something, in its color.
    struct Mark
    {
        double time;
        QColor color;
        QString text;
    };
    void setMarks(const QList<Mark> &list);
    const QList<Mark> &marks() const { return m_marks; }
    void setStoryboard(const Storyboard &s) { m_board = s; }
    Captions &captions() { return m_captions; }
    /// Languages that can be chosen, and the one showing.
    void setCaptionTracks(const QMap<QString, QString> &tracks, const QString &current);
    void setSegments(const QList<Segment> &s);
    /// A button above the bar, such as "Skip: Sponsor". 0 ms keeps it until hidden.
    void offer(const QString &text, int ms, std::function<void()> action);
    void hideOffer();
    QString offerText() const { return m_offerText; }
    void takeOffer();
    bool scrubbing() const;
    bool autoplay() const { return m_autoplay; }
    void setAutoplay(bool on);

    // The same operations the shortcuts use; each shows its feedback.
    void togglePlay();
    void skip(double seconds);
    void seekFraction(double f);
    void changeVolume(int delta);
    void toggleMute();
    void changeSpeed(int direction);
    void toggleCaptions();
    void jumpChapter(int direction);
    void frame(bool forward);
    QString feedbackText() const { return m_feedbackText; }
    bool controlsShown() const { return m_shown; }
    void wake();

Q_SIGNALS:
    void nextRequested();
    void previousRequested();
    void theaterRequested();
    void fullscreenRequested();
    void pipRequested();
    void closeRequested(); // picture in picture
    void sponsorSettingsChanged();
    void panelRequested();
    void dislikeSettingChanged();
    void chaptersRequested();
    void captionTrackRequested(const QString &code);
    void menuRequested(const QPoint &globalPos);
    void noteRequested();
    void segmentsRequested(); // SponsorBlock: mark and vote
    void markRequested();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override { layoutBar(); }
    bool event(QEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void leaveEvent(QEvent *) override;

private:
    enum Feedback { None, Center, Left, Right, Top };
    void feedback(Feedback f, const QString &text, const QIcon &icon = {});
    void layoutBar();
    struct Bar
    {
        int margin, y, height;
    };
    int placeInBar(QWidget *b, int x, int width, const Bar &bar);
    int layoutLeft(const Bar &bar);
    int layoutRight(const Bar &bar);
    void layoutTop(const Bar &bar);
    void layoutChapterButton(const Bar &bar, int leftEnd, int rightStart);
    void createControls();
    void paintAutoplaySwitch(QPainter *p, const QRectF &r);
    void paintCaptionsButton(QPainter *p, const QRectF &r);
    void createOffer();
    void connectControls();
    void connectSeekPreview();
    void followPosition();
    void followTimedComments();
    void setUpTimers();
    void setUpAnimations();
    void sync();
    void setShown(bool on);
    void expandVolume(bool on);
    void openSettings();
    OverlayButton *button(const QString &tip, OverlayButton::Paint glyph);
    QString chapterAt(double t) const;
    void paintPreview(QPainter *p);
    QString previewWords(double t) const;
    QString segmentAt(double t) const;
    void paintPreviewLabel(QPainter *p, double t, const QString &said, const QString &chapter);
    void paintPreviewCard(QPainter *p, double t, const QStringList &lines);
    void paintPreviewFrame(QPainter *p, const QRect &r, double t);
    void paintStandIns(QPainter &p);
    void paintCaptions(QPainter &p);
    void paintControls(QPainter &p);
    void paintTitle(QPainter &p);
    void paintStatus(QPainter &p);
    void paintFeedback(QPainter &p);
    void paintCenterFeedback(QPainter &p, double t);
    void paintSideFeedback(QPainter &p, double t);
    void paintTopFeedback(QPainter &p);
    QRectF picture() const;
    void paintHeat(QPainter *p);
    QList<QPair<double, double>> m_heat;
    QPainterPath m_heatLine;
    double m_heatFor = 0;
    QSize m_heatSize;
    int heatHeight() const;
    class PicturePanel *m_picture = nullptr;
    OverlayButton *m_shot, *m_lookButton, *m_note;
    VideoInfo m_full_;
    QList<Mark> m_marks;
    bool m_panning = false;
    double m_flash = 0;
    void paintTimed(QPainter *p);
    // the gear menu: PlayerMenus.cpp
    void addHiddenButtons(QMenu *m);
    void addPlaybackItems(QMenu *m);
    void addSpeedMenu(QMenu *speed);
    void addQualityMenu(QMenu *quality);
    void addSponsorBlockMenu(QMenu *sb);
    void addSponsorActions(QMenu *menu, const QString &category);
    void addDislikesToggle(QMenu *m);
    void addCaptionLanguages(QMenu *lang);
    void addAutoTranslate(QMenu *menu);
    void addOwnCaptionLooks(QMenu *m);
    void addLookChoices(QMenu *m, const QString &title, const QList<QPair<QString, std::function<void(CaptionStyle &)>>> &list,
                        const std::function<bool(int)> &checked);
    void addLookToggle(QMenu *m, const QString &text, bool CaptionStyle::*field);
    using OverrideItems = QList<QPair<QString, std::function<void(CaptionOverrides &)>>>;
    void addOverrideChoices(QMenu *m, const QString &title, const OverrideItems &items, const std::function<bool(const CaptionOverrides &, int)> &checked);
    void addOverrideColor(QMenu *m, const QString &title, QColor CaptionOverrides::*field);
    void addOverrideOpacity(QMenu *m, const QString &title, double CaptionOverrides::*field);
    void addOverrideFonts(QMenu *m);
    void captionOptions(QMenu *m);
    void captionMenu(class QMenu *m);

    VideoSurface *m_video;
    Video m_info;
    QList<Chapter> m_chapters;
    qreal m_fade = 1, m_volumeOpen = 0, m_feedbackT = 1;
    QVariantAnimation m_fadeAnim, m_volumeAnim, m_feedbackAnim;
    QTimer m_hide, m_hold;
    SeekBar *m_seek;
    OverlayButton *m_prev, *m_play, *m_next, *m_mute, *m_auto, *m_cc, *m_gear, *m_theater, *m_full, *m_pip, *m_close, *m_offer, *m_chapterButton;
    OverlaySlider *m_volume;
    QList<QRect> m_pills;
    QRect m_timeRect;
    bool m_shown = true, m_isTheater = false, m_isFull = false, m_isPip = false, m_autoplay = true, m_remaining = false, m_menuOpen = false;
    bool m_pressed = false, m_fast = false, m_afterDouble = false;
    double m_speedBefore = 1, m_skipTotal = 0;
    QElapsedTimer m_skipClock;
    Feedback m_feedback = None;
    QString m_offerText;
    std::function<void()> m_offerAction;
    QTimer m_offerTimer, m_spin;
    QList<int> m_heights, m_hdrHeights;
    QHash<int, int> m_fps;
    Storyboard m_board;
    QImage m_held;
    double m_heldAlpha = 0;
    Captions m_captions;
    QList<TimedComment> m_timed;
    bool m_showTimed = false;
    int m_timedAt = -1;
    double m_timedIn = 0;
    QMap<QString, QString> m_tracks;
    QString m_track;
    QRectF m_captionBox;
    int m_captionKey = 0;
    bool m_captionDrag = false;
    QPixmap m_seekFrame;
    QVariantAnimation m_seekFade;
    qreal m_seekFrameAlpha = 0;
    QPointF m_dragFrom;
    QPoint m_pressAt;
    QString m_feedbackText, m_lastChapter;
    double m_lastDuration = 0;
    QIcon m_feedbackIcon;
};
