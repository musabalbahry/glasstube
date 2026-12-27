// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "widgets/PanelWindow.h"
#include "theme/Glass.h"
#include "theme/GlassPane.h"
#include "theme/Spring.h"
#include "youtube/YouTube.h"

#include <QPointer>

#include <memory>

class ChatPanel;
class ChipBar;
class Divider;
class CommentsPanel;
class PipWindow;
class RichText;
class QToolButton;
class PlayerOverlay;
class QLabel;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QStandardItemModel;
class QTabWidget;
class QueuePanel;
class EndScreen;
class FlowLayout;
class RatioBar;
class SponsorSkipper;
class TranscriptPanel;
class NotesPanel;
class VideoModel;
class VideoSurface;
class VideoView;
class QTimer;
class QJsonObject;

/// Video and info on the left, tabbed panel on the right. Theater widens the
/// video over both; full screen leaves only the video. Within the window the
/// surface is never reparented, so playback is not interrupted.
class WatchPage : public GlassPane
{
    Q_OBJECT
public:
    explicit WatchPage(QWidget *parent = nullptr);
    ~WatchPage() override;

    /// Continues when `v` is already loaded, unless `restart`.
    void play(const Video &v, bool restart = false);
    const Video &video() const { return m_info.video; }
    const VideoInfo &info() const { return m_info; }
    VideoSurface *surface() const { return m_video; }
    PlayerOverlay *overlay() const { return m_overlay; }
    SponsorSkipper *sponsors() const { return m_sponsors; }
    ChatPanel *chat() const { return m_chat; }
    const QList<Video> &related() const { return m_related; }
    QTabWidget *panel() const { return m_panel; }
    CommentsPanel *comments() const { return m_comments; }
    /// Opens the comments (or the live chat) next to the other panels, or closes them.
    void showComments(bool on);
    void showChat(bool on);
    bool commentsShown() const; // and to be seen
    QPushButton *commentsButton() const { return m_talkButton; }
    TranscriptPanel *transcript() const { return m_transcript; }
    NotesPanel *notes() const { return m_notes; }
    class SegmentPanel *segmentPanel() const { return m_segmentPanel; }
    void markSegment();
    /// A new note at the moment playing now, beside the video.
    void writeNote();
    QPushButton *dislikeButton() const { return m_dislike; }

    EndScreen *endScreen() const { return m_end; }
    bool panelShown() const { return m_panelShown; }
    void setPanelShown(bool on);
    bool theater() const { return m_theater; }
    void setTheater(bool on);
    /// Theater: the video makes room for what is below it.
    void revealPanels();
    /// How much of that room is given, 0 to 1.
    double pulled() const { return m_pullMax > 0 ? m_pull.value / m_pullMax : 0; }
    void setFullscreen(bool on);
    /// Moves a side panel (the widget of one of the tabs) into a window of its own, and back.
    void popOut(QWidget *panel);
    void putBack(QWidget *panel);
    bool poppedOut(const QWidget *panel) const { return windowOf(panel); }
    bool pip() const { return bool(m_pip); }
    bool outside() const { return pip(); }
    bool leftBehind() const { return m_leftBehind; } // it floats because its page was left
    RichText *description() const { return m_desc; }
    void seekTo(double seconds);
    QWidget *pipWindow() const;
    void setPip(bool on, bool byLeaving = false);
    void playNext();
    void setClip(const QString &file) { m_clip = file; }

Q_SIGNALS:
    void openVideo(const Video &v, bool newTab);
    void openSection(const QString &section);
    void previousRequested();
    void fullscreenRequested();
    void theaterRequested();
    void playbackChanged();
    void infoChanged();
    void pipReturned(); // "back to tab"

protected:
    void resizeEvent(QResizeEvent *) override { relayout(); }
    void showEvent(QShowEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QWidget *buildInfo();
    void resetFor(const Video &v, bool restart);
    void startPicture(const Video &v, bool restart);
    void setUpAround(const Video &v);
    void fetchDetails(const Video &v);
    void fetchMetadata(const Video &v);
    void fetchInfo(const Video &v);
    void fetchDislikes(const Video &v);
    void useSampleDetails(const Video &v);
    QWidget *buildChannelBox();
    void subscribe(bool on);
    QWidget *buildActionBox();
    class QLayout *buildRating();
    QWidget *buildTalkBox();
    void addDescription(class QVBoxLayout *col);
    void returnFromPip();
    void connectWindowModes();
    void connectStream();
    void connectOverlayPanels();
    void connectEndScreen();
    void connectHistoryReports();
    void buildPanel();
    QWidget *buildNextTab();
    void buildChapterTab();
    void buildNotesTab();
    VideoInfo infoFromMetadata(const QJsonObject &o) const;
    void applyAccountState(const QJsonObject &o);
    void takeSuggestions(const QJsonObject &o);
    void relayout();
    void placeVideo(const QRect &r, int radius);
    int videoHeight(int width, int keep) const;
    void layoutStacked(bool talk, bool tabInfo);
    void layoutBeside(bool two);
    void layoutUltrawide(bool two);
    void buildDividers();
    void buildPopButtons();
    PanelWindow *windowOf(const QWidget *panel) const;
    /// Height kept below the video for the title, buttons and description.
    int infoRoom() const;
    int panelWidthFor(bool two) const;
    int placeTheaterVideo(bool low, int &below);
    int placeDefaultVideo(int left, bool low);
    void placePanels(int x, int top, int width, int height, bool two);
    bool wheelBelow(QWidget *at, class QWheelEvent *e);
    void pullTo(double px, bool animate);
    void arrangePanels(bool infoInPanel, bool two);
    /// The tabs there is something in, in the column they belong in.
    void arrangeTabs();
    void talkButtons();
    bool m_talkOpen = false, m_chatOpen = true, m_hasChat = false; // comments wanted; chat wanted; there is a chat
    QPointer<QWidget> m_wanted; // the tab that was chosen, for when it is there again
    QPushButton *m_talkButton = nullptr, *m_chatButton = nullptr;
    void tabLabels();
    void popupMenu(const QPoint &global);
    void applyInfo(const VideoInfo &info);
    void showVotes();
    void showSubscribed();
    void filterNext();
    void followPosition();
    void applyMetadata(const QJsonObject &o);
    void rate(const QString &value);
    void reportHistory();
    void startStream(double at);
    void showDescription();
    void loadSubtitles();
    void prefetchNext();

    VideoInfo m_info;
    QString m_clip;
    VideoSurface *m_video;
    PlayerOverlay *m_overlay;
    SponsorSkipper *m_sponsors;
    std::unique_ptr<PipWindow> m_pip;
    QLabel *m_away;
    QScrollArea *m_infoArea;
    QTabWidget *m_panel, *m_panel2;
    QRect m_place;
    bool m_panelShown = true, m_infoInPanel = false, m_two = false;
    QWidget *m_infoBox = nullptr;
    Divider *m_grip, *m_columnGrip, *m_infoGrip; // panels | video, panel | panel, video | info
    QWidget *m_split;
    QList<QPointer<PanelWindow>> m_windows;
    Spring m_pull {0, 210, 28};
    double m_pullMax = 0, m_pullShare = -1; // less than 0: not chosen yet
    QPoint m_splitFrom;
    double m_splitAt = 0;
    bool m_splitDrag = false;
    QTimer *m_saveShare;
    VideoView *m_next, *m_chapterView;
    QStackedWidget *m_nextStack, *m_chapterStack;
    ChipBar *m_nextChips;
    QueuePanel *m_queue;
    VideoModel *m_nextModel;
    QList<Video> m_related;
    CommentsPanel *m_comments;
    TranscriptPanel *m_transcript;
    NotesPanel *m_notes;
    class SegmentPanel *m_segmentPanel;
    bool m_notesOpen = false, m_pausedForNote = false;
    void showMarks();
    ChatPanel *m_chat;
    QTimer *m_report;
    QString m_likesText, m_authorImage, m_captionCode, m_captionLoaded;
    bool m_accountSubscribed = false, m_resumed = false;
    QStandardItemModel *m_chapterModel;
    QLabel *m_title, *m_channel, *m_avatar, *m_facts;
    RichText *m_desc;
    QToolButton *m_descMore;
    bool m_descOpen = false;
    bool m_leftBehind = false;
    int m_retries = 0;
    QPushButton *m_like, *m_dislike, *m_subscribe, *m_save;
    RatioBar *m_ratio;
    EndScreen *m_end;
    void ended();
    bool m_prepared = false;
    Spring m_morph;
    double m_resumeAt = 0, m_marked = 0;
    int m_panelWidth = 400, m_chapterAt = -1;
    qint64 m_rydLikes = -1, m_rydDislikes = -1;
    bool m_theater = false, m_full = false;
};
