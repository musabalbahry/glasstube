// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "watch/WatchPage.h"

#include "app/SignInDialog.h"
#include "widgets/ActionButton.h"
#include "cards/VideoModel.h"
#include "cards/VideoView.h"
#include "comments/CommentsDialog.h"
#include "comments/CommentsPanel.h"
#include "downloads/DownloadDialog.h"
#include "folders/PictureFolder.h"
#include "library/Library.h"
#include "library/SaveMenu.h"
#include "media/Screenshot.h"
#include "media/Thumbnails.h"
#include "media/VideoSurface.h"
#include "model/Duration.h"
#include "notes/Notes.h"
#include "notes/NotesPanel.h"
#include "player/EndScreen.h"
#include "player/PipWindow.h"
#include "player/PlayerOverlay.h"
#include "settings/Settings.h"
#include "shorts/ShortsPool.h"
#include "sponsorblock/SegmentPanel.h"
#include "sponsorblock/SponsorBlock.h"
#include "sponsorblock/SponsorSkipper.h"
#include "theme/FrameClock.h"
#include "theme/Glyphs.h"
#include "theme/Hero.h"
#include "theme/Metrics.h"
#include "transcripts/TranscriptPanel.h"
#include "watch/ChatPanel.h"
#include "watch/QueuePanel.h"
#include "watch/RatioBar.h"
#include "watch/SplitBar.h"
#include "widgets/ChipBar.h"
#include "widgets/Divider.h"
#include "widgets/EmptyState.h"
#include "widgets/FlatButton.h"
#include "widgets/FlowLayout.h"
#include "widgets/Links.h"
#include "widgets/PanelWindow.h"
#include "widgets/RichText.h"
#include "widgets/SeeThrough.h"
#include "youtube/Engine.h"
#include "youtube/StreamResolver.h"

#include <QAbstractScrollArea>
#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
using namespace Qt::StringLiterals;

/// How the local list knows a channel: by id for real videos, by name for the rest.
static QString localKey(const Video &v)
{
    return Engine::live() && YouTube::isReal(v.id) && !v.channelId.isEmpty() ? v.channelId : v.channel;
}

WatchPage::WatchPage(QWidget *parent)
    : GlassPane(QPalette::Base, 0.35, parent)
{
    m_away = new QLabel(tr("Playing in picture-in-picture"), this);
    m_away->setAlignment(Qt::AlignCenter);
    m_away->setAutoFillBackground(false);
    m_away->hide();
    m_video = new VideoSurface(this);
    m_overlay = new PlayerOverlay(m_video);
    m_sponsors = new SponsorSkipper(m_video, m_overlay);
    m_segmentPanel = new SegmentPanel(m_video, m_sponsors, m_overlay);
    m_video->installEventFilter(this); // keeps the overlay the size of the video
    m_infoArea = new QScrollArea(this);
    seeThrough(m_infoArea);
    m_infoArea->setWidgetResizable(true);
    m_infoArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_infoArea->setWidget(buildInfo());
    m_infoArea->widget()->setAutoFillBackground(false);
    buildPanel();
    buildDividers();
    buildPopButtons();
    m_split = new SplitBar(this);
    m_split->installEventFilter(this);
    m_split->hide();
    m_saveShare = new QTimer(this);
    m_saveShare->setSingleShot(true);
    m_saveShare->setInterval(600);
    connect(m_saveShare, &QTimer::timeout, this, [this] { Settings::Player::theaterShare.set(m_pullShare); });
    m_pullShare = Settings::Player::theaterShare.get();
    m_panelWidth = Settings::Player::panelWidth.get();
    qApp->installEventFilter(this); // the wheel, before the lists get it
    for (QTabWidget *t : {m_panel, m_panel2})
        connect(t, &QTabWidget::tabBarClicked, this, &WatchPage::revealPanels);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) { // about to write or search
        if (now && (qobject_cast<QLineEdit *>(now) || qobject_cast<QPlainTextEdit *>(now)) && (m_panel->isAncestorOf(now) || m_panel2->isAncestorOf(now)))
            revealPanels();
    });
    connect(m_overlay, &PlayerOverlay::nextRequested, this, &WatchPage::playNext);
    connect(m_overlay, &PlayerOverlay::previousRequested, this, &WatchPage::previousRequested);
    connect(m_overlay, &PlayerOverlay::theaterRequested, this, &WatchPage::theaterRequested);
    connectWindowModes();
    connectStream();
    connectOverlayPanels();
    connectEndScreen();
    connectHistoryReports();
    connect(&Library::self(), &Library::subscriptionsChanged, this, &WatchPage::showSubscribed);
    connect(&Thumbnails::self(), &Thumbnails::arrived, this, [this](const QString &u) {
        if (u == m_authorImage)
            m_avatar->setPixmap(Thumbnails::self().avatar(u, video().channel, 40, devicePixelRatioF()));
    });
}

/// Back from picture in picture to this page, as "back to tab" does.
void WatchPage::returnFromPip()
{
    if (!pip())
        return;
    setPip(false);
    Q_EMIT pipReturned();
}

/// Full screen, picture in picture and closing it, asked for from the player's controls.
void WatchPage::connectWindowModes()
{
    connect(m_overlay, &PlayerOverlay::fullscreenRequested, this, [this] {
        returnFromPip();
        Q_EMIT fullscreenRequested();
    });
    connect(
        m_overlay, &PlayerOverlay::pipRequested, this,
        [this] {
            const bool back = pip();
            if (!back && m_full) // as the P key does
                Q_EMIT fullscreenRequested();
            setPip(!back);
            if (back)
                Q_EMIT pipReturned();
        },
        Qt::QueuedConnection); // the button lives inside what is about to move
    connect(
        m_overlay, &PlayerOverlay::closeRequested, this,
        [this] {
            m_video->setPaused(true);
            setPip(false);
        },
        Qt::QueuedConnection);
}

/// Picking another quality, captions, and getting the video back when its address stops working.
void WatchPage::connectStream()
{
    connect(m_video, &VideoSurface::qualityRequested, this, [this] {
        if (YouTube::isReal(video().id))
            startStream(m_video->position());
    });
    connect(m_video, &VideoSurface::subtitlesWanted, this, &WatchPage::loadSubtitles);
    connect(m_overlay, &PlayerOverlay::captionTrackRequested, this, [this](const QString &code) {
        m_captionCode = code;
        m_video->setSubtitles(true);
        loadSubtitles();
    });
    connect(m_video, &VideoSurface::failed, this, [this] {
        // Addresses can be refused or expire: look them up again (formats YouTube refused are left out), then let mpv's own yt-dlp try.
        if (!YouTube::isReal(video().id) || m_retries >= 3)
            return;
        ++m_retries;
        StreamResolver::self().forget(video().id);
        QTimer::singleShot(0, this, [this, at = m_video->position()] { startStream(at); });
    });
}

/// What the player's controls open around it: the menu, notes, SponsorBlock, the side panel.
void WatchPage::connectOverlayPanels()
{
    connect(m_overlay, &PlayerOverlay::menuRequested, this, &WatchPage::popupMenu);
    connect(m_overlay, &PlayerOverlay::noteRequested, this, &WatchPage::writeNote, Qt::QueuedConnection);
    connect(m_overlay, &PlayerOverlay::markRequested, this, &WatchPage::markSegment, Qt::QueuedConnection);
    connect(
        m_overlay, &PlayerOverlay::segmentsRequested, this,
        [this] {
            returnFromPip();
            m_segmentPanel->setVideo(video().id);
            m_segmentPanel->open();
        },
        Qt::QueuedConnection);
    connect(m_overlay, &PlayerOverlay::sponsorSettingsChanged, this, [this] {
        if (SponsorBlock::enabled() && m_sponsors->segments().isEmpty())
            m_sponsors->setVideo(video().id);
        m_sponsors->settingsChanged();
    });
    connect(m_overlay, &PlayerOverlay::dislikeSettingChanged, this, &WatchPage::showVotes);
    connect(m_overlay, &PlayerOverlay::chaptersRequested, this, [this] {
        if (m_full)
            Q_EMIT fullscreenRequested();
        setPanelShown(true);
        m_panel->setCurrentWidget(m_chapterStack);
    });
    connect(m_overlay, &PlayerOverlay::panelRequested, this, [this] { setPanelShown(!m_panelShown); });
}

/// What comes next when a video ends.
void WatchPage::connectEndScreen()
{
    connect(m_video, &VideoSurface::stateChanged, this, &WatchPage::playbackChanged);
    connect(m_video, &VideoSurface::positionChanged, this, &WatchPage::followPosition);
    connect(m_video, &VideoSurface::endReached, this, [this] { ended(); });
    m_end = new EndScreen(m_overlay);
    connect(m_end, &EndScreen::play, this, [this](const Video &v) {
        m_overlay->hold(m_video->grabFramebuffer());
        Q_EMIT openVideo(v, false);
    });
    connect(m_end, &EndScreen::replay, this, [this] { m_video->setPaused(false); });
    connect(m_video, &VideoSurface::stateChanged, m_end, [this] { // seeking back, or another video
        if (m_end->isVisible() && !m_video->ended())
            m_end->end();
    });
}

/// Keeps the account's history and resume position current while playing, and once more on pause.
void WatchPage::connectHistoryReports()
{
    m_report = new QTimer(this);
    m_report->setInterval(25000);
    connect(m_report, &QTimer::timeout, this, &WatchPage::reportHistory);
    connect(m_video, &VideoSurface::stateChanged, this, [this] {
        if (m_video->playing()) {
            if (!m_report->isActive())
                m_report->start();
        } else if (m_report->isActive()) {
            m_report->stop();
            reportHistory();
        }
    });
}

WatchPage::~WatchPage()
{
    reportHistory();
    if (outside()) // the surface belongs to us, not to what it floats in
        m_video->setParent(this);
}

QWidget *WatchPage::pipWindow() const
{
    return m_pip.get();
}

void WatchPage::showMarks()
{
    QList<PlayerOverlay::Mark> marks;
    for (const Note &n : Notes::self().of(video().id))
        marks << PlayerOverlay::Mark {n.time, Notes::color(n.color), n.text.isEmpty() ? u"#"_s + n.tags.join(u" #"_s) : n.text};
    m_overlay->setMarks(marks);
}

void WatchPage::markSegment()
{
    if (!YouTube::isReal(video().id) && Engine::live())
        return;
    m_segmentPanel->setVideo(video().id);
    m_segmentPanel->mark();
    m_overlay->wake();
    if (!m_segmentPanel->isVisible())
        m_overlay->offer(m_segmentPanel->status(), 4000, [this] { m_segmentPanel->open(); });
    else if (m_overlay->offerText().contains(u';'))
        m_overlay->hideOffer(); // it is done; the panel says what next
}

void WatchPage::writeNote()
{
    returnFromPip();
    if (m_full)
        Q_EMIT fullscreenRequested();
    const double at = m_video->position();
    m_notesOpen = true;
    setPanelShown(true);
    arrangeTabs();
    m_wanted = m_notes;
    if (QTabWidget *t = m_panel->indexOf(m_notes) >= 0 ? m_panel : m_panel2; t->indexOf(m_notes) >= 0)
        t->setCurrentWidget(m_notes);
    revealPanels();
    if (!m_notes->writing() && Settings::Notes::pauseWhileWriting.get() && !m_video->paused() && !m_video->ended()) {
        m_video->setPaused(true);
        m_pausedForNote = true;
    }
    m_notes->write(at);
}

void WatchPage::seekTo(double seconds)
{
    m_video->seek(seconds);
    m_video->setPaused(false);
    m_overlay->wake();
    m_infoArea->ensureVisible(0, 0); // the video is above the text that was clicked
}

void WatchPage::setPip(bool on, bool byLeaving)
{
    if (on == pip())
        return;
    m_leftBehind = on && byLeaving;
    if (on) {
        m_pip = std::make_unique<PipWindow>(m_video, m_overlay, byLeaving);
        m_overlay->setPip(true);
        m_overlay->setModes(m_theater, false);
        connect(
            m_pip.get(), &PipWindow::closed, this,
            [this] {
                m_video->setPaused(true);
                setPip(false);
            },
            Qt::QueuedConnection);
        m_away->setPixmap({});
        m_away->setText(tr("Playing in picture-in-picture"));
        m_away->show();
        m_pip->show();
    } else {
        m_video->setParent(this);
        m_video->lower();
        m_video->show();
        m_pip->hide();
        m_pip.release()->deleteLater(); // may be inside one of its own events
        m_away->hide();
        m_overlay->setPip(false);
        m_overlay->setModes(m_theater, m_full);
    }
    relayout();
}

QWidget *WatchPage::buildInfo()
{
    auto *box = new QWidget;
    auto *col = new QVBoxLayout(box);
    col->setContentsMargins(0, 4, 4, 4);
    m_title = new QLabel;
    QFont f = m_title->font();
    f.setPointSizeF(f.pointSizeF() * 1.35);
    f.setBold(true);
    m_title->setFont(f);
    m_title->setWordWrap(true);
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    col->addWidget(m_title);
    // Who on the left, what to do on the right; the buttons move below when there is no room.
    auto *lines = new FlowLayout(nullptr, 8);
    lines->addWidget(buildChannelBox());
    lines->addWidget(buildActionBox());
    lines->addWidget(buildTalkBox());
    col->addLayout(lines);
    addDescription(col);
    col->addStretch(1);
    for (QLabel *l : {m_title, m_facts, static_cast<QLabel *>(m_desc)})
        l->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    return box;
}

/// The channel's picture and name, and subscribing to it.
QWidget *WatchPage::buildChannelBox()
{
    auto *whoBox = new QWidget;
    auto *who = new QHBoxLayout(whoBox);
    who->setContentsMargins(0, 0, 0, 0);
    m_avatar = new QLabel;
    PictureFolder::attach(m_avatar, [this] { return PictureFolder::Person {m_authorImage, video().channel, video().channelId}; });
    who->addWidget(m_avatar);
    m_channel = new QLabel;
    m_channel->setMinimumWidth(60);
    m_channel->setCursor(Qt::PointingHandCursor);
    m_channel->setToolTip(tr("Open Channel"));
    m_channel->installEventFilter(this);
    who->addWidget(m_channel);
    auto *subscribe = new ActionButton({}, tr("Subscribe"), ActionButton::Beside);
    subscribe->setStrong(true);
    subscribe->setCheckable(true);
    m_subscribe = subscribe;
    connect(m_subscribe, &QPushButton::clicked, this, &WatchPage::subscribe);
    who->addWidget(m_subscribe);
    who->addSpacing(8);
    return whoBox;
}

/// Without the engine, or for made-up videos, subscriptions are kept here; with it, the account's change.
void WatchPage::subscribe(bool on)
{
    if (!Engine::live() || !YouTube::isReal(video().id)) {
        Library::self().setSubscribed(video().channel, on);
        return;
    }
    if (!Engine::self().signedIn()) { // a local profile: kept on this computer, by channel id
        Library::self().setSubscribed(localKey(video()), on, video().channel);
        showSubscribed();
        return;
    }
    if (video().channelId.isEmpty()) {
        showSubscribed();
        return;
    }
    m_accountSubscribed = on;
    showSubscribed();
    if (on)
        Hero::burst(m_subscribe, palette().color(QPalette::Highlight));
    Engine::self().act(u"subscribe"_s, {{u"channelId"_s, video().channelId}, {u"on"_s, on}},
                       [self = QPointer(this), on, id = video().id](const QString &error) {
                           ShortsPool::self().forgetChannels();
                           if (self && !error.isEmpty() && self->video().id == id) {
                               self->m_accountSubscribed = !on;
                               self->showSubscribed();
                           }
                       });
}

/// Like and dislike with their ratio, save and download.
QWidget *WatchPage::buildActionBox()
{
    auto *doBox = new QWidget;
    auto *row = new QHBoxLayout(doBox);
    row->setContentsMargins(0, 0, 0, 0);
    row->addLayout(buildRating());
    m_save = new ActionButton(Glyphs::theme("bookmark-new"), tr("Save"), ActionButton::Beside);
    connect(m_save, &QPushButton::clicked, this, [this] {
        auto *m = new QMenu(this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        SaveMenu::fill(m, video());
        m->popup(m_save->mapToGlobal(QPoint(0, m_save->height())));
    });
    row->addWidget(m_save);
    auto *dl = new ActionButton(Glyphs::theme("folder-download"), tr("Download"), ActionButton::Beside);
    dl->setToolTip(tr("Download…"));
    connect(dl, &QPushButton::clicked, this, [this] { DownloadDialog::ask(video(), window(), &m_info); });
    row->addWidget(dl);
    return doBox;
}

QLayout *WatchPage::buildRating()
{
    auto *rateBox = new QVBoxLayout;
    rateBox->setSpacing(3);
    auto *rate = new QHBoxLayout;
    rate->setSpacing(6);
    m_like = new ActionButton(Glyphs::icon(Glyphs::ThumbUp), {}, ActionButton::Beside);
    m_dislike = new ActionButton(Glyphs::icon(Glyphs::ThumbDown), {}, ActionButton::Beside);
    m_like->setToolTip(tr("I like this"));
    for (auto *b : {m_like, m_dislike}) {
        b->setCheckable(true);
        b->setIconSize({20, 20});
        rate->addWidget(b);
    }
    connect(m_like, &QPushButton::clicked, this, [this](bool on) {
        if (on)
            m_dislike->setChecked(false);
        this->rate(on ? u"like"_s : u"unlike"_s);
    });
    connect(m_dislike, &QPushButton::clicked, this, [this](bool on) {
        if (on)
            m_like->setChecked(false);
        this->rate(on ? u"dislike"_s : u"undislike"_s);
    });
    rateBox->setContentsMargins(0, 6, 0, 0); // keeps the buttons in line with their neighbors
    rateBox->addLayout(rate);
    rateBox->addWidget(m_ratio = new RatioBar);
    return rateBox;
}

/// Buttons that open the comments, or the live chat, beside the video.
QWidget *WatchPage::buildTalkBox()
{
    auto *talkBox = new QWidget;
    auto *talkRow = new QHBoxLayout(talkBox);
    talkRow->setContentsMargins(0, 0, 0, 0);
    m_talkButton = new ActionButton(Glyphs::theme("dialog-messages"), tr("Comments"), ActionButton::Beside);
    m_chatButton = new ActionButton(Glyphs::theme("im-user"), tr("Live chat"), ActionButton::Beside);
    for (auto *b : {m_talkButton, m_chatButton}) {
        b->setCheckable(true);
        talkRow->addWidget(b);
    }
    m_chatButton->hide();
    connect(m_talkButton, &QPushButton::clicked, this, [this] { showComments(!commentsShown()); }); // open but behind another tab: comes to the front
    connect(m_chatButton, &QPushButton::clicked, this,
            [this] { showChat(!(m_chatOpen && m_panelShown && (m_two ? m_panel2 : m_panel)->currentWidget() == m_chat)); });
    return talkBox;
}

/// Views and age, then the description, folded until "more".
void WatchPage::addDescription(QVBoxLayout *col)
{
    m_facts = new QLabel;
    QFont bold = m_facts->font();
    bold.setBold(true);
    m_facts->setFont(bold);
    m_facts->setWordWrap(true);
    col->addWidget(m_facts);
    m_desc = new RichText;
    connect(m_desc, &RichText::seek, this, &WatchPage::seekTo);
    connect(m_desc, &RichText::seekLikely, m_video, &VideoSurface::prepareSeek);
    col->addWidget(m_desc);
    m_descMore = flatButton(nullptr, {});
    connect(m_descMore, &QToolButton::clicked, this, [this] {
        m_descOpen = !m_descOpen;
        showDescription();
    });
    col->addWidget(m_descMore, 0, Qt::AlignLeft);
}

void WatchPage::buildPanel()
{
    m_panel = new QTabWidget(this);
    m_panel->setDocumentMode(true);
    m_panel->setUsesScrollButtons(true);
    m_panel2 = new QTabWidget(this); // the second column, on very wide windows
    m_panel2->setDocumentMode(true);
    m_panel2->hide();

    QWidget *nextBox = buildNextTab();
    m_queue = new QueuePanel;
    connect(m_queue, &QueuePanel::openVideo, this, &WatchPage::openVideo);

    buildChapterTab();
    m_comments = new CommentsPanel;
    connect(m_comments, &CommentsPanel::seek, this, &WatchPage::seekTo);
    connect(m_comments, &CommentsPanel::timedChanged, m_overlay, &PlayerOverlay::setTimed);
    connect(m_comments, &CommentsPanel::seekLikely, m_video, &VideoSurface::prepareSeek);
    m_transcript = new TranscriptPanel;
    connect(m_transcript, &TranscriptPanel::seek, this, [this](double s) { m_video->seek(s); });

    buildNotesTab();
    m_panel->addTab(nextBox, tr("Next"));
    for (QWidget *w : std::initializer_list<QWidget *> {m_comments, m_queue, m_chapterStack, m_transcript, m_notes}) {
        w->setParent(this); // their tabs come when there is something in them
        w->hide();
    }
    connect(m_panel, &QTabWidget::tabBarClicked, this, [this](int i) { m_wanted = m_panel->widget(i); });
    connect(&Library::self(), &Library::queueChanged, this, [this] {
        if (Library::self().queue().isEmpty() != (m_panel->indexOf(m_queue) < 0) && isVisible())
            arrangeTabs();
    });
    m_chat = new ChatPanel;
    connect(m_chat, &ChatPanel::openSection, this, &WatchPage::openSection);
    connect(m_chat, &ChatPanel::seek, this, &WatchPage::seekTo); // its tab appears for live videos
    m_chat->setParent(this);
    m_chat->hide();
}

/// What to watch next, with chips to narrow it down.
QWidget *WatchPage::buildNextTab()
{
    auto *nextBox = new QWidget;
    auto *nc = new QVBoxLayout(nextBox);
    nc->setContentsMargins(0, 4, 0, 0);
    nc->setSpacing(2);
    m_nextChips = new ChipBar({});
    nc->addWidget(m_nextChips);
    m_nextModel = new VideoModel(this);
    m_next = new VideoView(VideoView::Compact);
    m_next->setModel(m_nextModel);
    m_nextStack = new QStackedWidget;
    m_nextStack->addWidget(m_next);
    m_nextStack->addWidget(new EmptyState(u"view-media-playlist"_s, tr("Nothing here"), {}));
    nc->addWidget(m_nextStack, 1);
    connect(m_nextChips, &ChipBar::picked, this, &WatchPage::filterNext);
    connect(m_next, &VideoView::openVideo, this, &WatchPage::openVideo);
    connect(m_next, &VideoView::openSection, this, &WatchPage::openSection);
    return nextBox;
}

void WatchPage::buildChapterTab()
{
    m_chapterModel = new QStandardItemModel(this);
    m_chapterView = new VideoView(VideoView::Compact);
    m_chapterView->setModel(m_chapterModel);
    m_chapterView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    const auto jump = [this](const QModelIndex &i) { m_video->seek(i.data(VideoModel::StartRole).toDouble()); };
    connect(m_chapterView, &QListView::clicked, this, jump);
    connect(m_chapterView, &QListView::activated, this, jump);
    m_chapterStack = new QStackedWidget;
    m_chapterStack->addWidget(m_chapterView);
    m_chapterStack->addWidget(new EmptyState(u"view-list-details"_s, tr("No chapters"), tr("This video is not divided into chapters.")));
    connect(m_chapterView, &QListView::entered, this, [this](const QModelIndex &i) { m_video->prepareSeek(i.data(VideoModel::StartRole).toDouble()); });
}

/// Notes on this video. Writing one may pause the video; its tab closes with its last note.
void WatchPage::buildNotesTab()
{
    m_notes = new NotesPanel;
    connect(m_notes, &NotesPanel::seek, this, [this](double s) {
        m_video->seek(s);
        m_overlay->wake();
    });
    connect(m_notes, &NotesPanel::openSection, this, &WatchPage::openSection);
    connect(m_notes, &NotesPanel::writingChanged, this, [this](bool on) {
        if (!on && m_pausedForNote) {
            m_pausedForNote = false;
            m_video->setPaused(false);
        }
        if (!on && Notes::self().count(video().id) == 0) {
            m_notesOpen = false;
            arrangeTabs();
        }
    });
    connect(&Notes::self(), &Notes::changed, this, [this] {
        showMarks();
        if (!m_notes->writing() && Notes::self().count(video().id) == 0)
            m_notesOpen = false; // the last one was deleted
        if (isVisible())
            arrangeTabs();
    });
}

void WatchPage::play(const Video &v, bool restart)
{
    if (!restart && v.id == video().id && m_video->error().isEmpty() && !m_video->ended()) { // already here: it goes on
        if (v.linkSeconds >= 0)
            seekTo(v.linkSeconds);
        m_video->setPaused(false);
        return;
    }
    reportHistory(); // for the video that ends here
    resetFor(v, restart);
    startPicture(v, restart);
    setUpAround(v);
    if (YouTube::isReal(v.id))
        fetchDetails(v);
    else
        useSampleDetails(v);
    relayout();
}

/// Forgets everything about the previous video.
void WatchPage::resetFor(const Video &v, bool restart)
{
    const bool real = YouTube::isReal(v.id);
    m_likesText.clear();
    m_authorImage.clear();
    m_accountSubscribed = false;
    m_resumed = restart;
    m_chat->setKey({});
    m_hasChat = false;
    m_talkOpen = Settings::Player::commentsOpen.get(); // as it was left, in whichever tab
    m_chatOpen = Settings::Player::chatOpen.get();
    VideoInfo first;
    first.video = v;
    m_rydLikes = m_rydDislikes = -1;
    m_like->setChecked(false);
    m_dislike->setChecked(false);
    m_overlay->setVideo(v, {});
    applyInfo(real ? first : YouTube::sample(v));
    m_descOpen = false;
    m_captionCode.clear();
    m_captionLoaded.clear();
    m_overlay->captions().setCues({});
    m_retries = 0;
    m_prepared = false;
    m_end->end();
    VideoSurface::Look look = m_video->look(); // the colors stay, the place in the picture does not
    look.zoom = look.panX = look.panY = 0;
    m_video->setLook(look);
    m_video->setPaused(false);
}

/// From a downloaded copy if there is one, else from YouTube, else the sample clip; where it was left, or where a link says.
void WatchPage::startPicture(const Video &v, bool restart)
{
    const bool real = YouTube::isReal(v.id);
    Trace::begin(v.id);
    const QString copy = !v.file.isEmpty() ? v.file : real ? Library::self().downloaded(v.id) : QString();
    const double resume = v.startSeconds > 10 ? v.startSeconds : real ? Library::self().position(v.id) : 0;
    m_resumeAt = v.linkSeconds >= 0 || restart ? 0 : resume;
    if (!copy.isEmpty() && QFileInfo::exists(copy)) // a downloaded copy needs no network
        m_video->open(copy, v.linkSeconds >= 0 ? v.linkSeconds : m_resumeAt);
    else if (real)
        startStream(v.linkSeconds >= 0 ? v.linkSeconds : m_resumeAt);
    else
        m_video->open(m_clip, qMax(0.0, v.linkSeconds));
}

/// SponsorBlock, what comes next, comments and notes for this video.
void WatchPage::setUpAround(const Video &v)
{
    const bool real = YouTube::isReal(v.id);
    m_sponsors->setVideo(v.id);
    m_segmentPanel->setVideo(v.id);
    m_segmentPanel->hide();
    QTimer::singleShot(0, this, [this, id = v.id] { // once the page is in place
        if (isVisible() && id == video().id && !outside())
            Hero::enter(id, this, m_place, m_video);
    });

    m_related = real ? QList<Video>() : Sample::related(v);
    const QSignalBlocker b(m_nextChips);
    m_nextChips->setNames(real ? QStringList {} : QStringList {tr("All"), tr("From %1").arg(v.channel), tr("Related"), tr("Live")});
    m_nextChips->setVisible(!real);
    filterNext();
    m_comments->setVideo(v);
    m_notesOpen = false;
    m_pausedForNote = false;
    m_notes->setVideo(v, [this] { return m_video->position(); });
    showMarks();
}

void WatchPage::fetchDetails(const Video &v)
{
    if (Engine::live())
        fetchMetadata(v);
    fetchInfo(v);
    fetchDislikes(v);
}

/// The engine: likes, the channel, comments, what comes next.
void WatchPage::fetchMetadata(const Video &v)
{
    Engine::self().call(u"metadata"_s,
                        v.listId.isEmpty() ? QJsonObject {{u"videoId"_s, v.id}} : QJsonObject {{u"videoId"_s, v.id}, {u"playlistId"_s, v.listId}}, this,
                        [this, id = v.id](const QJsonObject &o, const QString &error) {
                            if (id != video().id)
                                return;
                            if (error.isEmpty()) {
                                applyMetadata(o);
                            } else {
                                m_comments->setLive({});
                                filterNext();
                            }
                        });
}

/// yt-dlp: formats, captions, chapters. What the engine knew already is kept.
void WatchPage::fetchInfo(const Video &v)
{
    YouTube::info(v.id, this, [this, id = v.id](VideoInfo i, const QString &error) {
        if (id != video().id)
            return;
        if (error.isEmpty()) {
            const Video known = video();
            i.video.channelId = known.channelId.isEmpty() ? i.video.channelId : known.channelId;
            i.video.handle = known.handle;
            i.video.startSeconds = known.startSeconds;
            i.video.linkSeconds = known.linkSeconds;
            if (!m_info.chapters.isEmpty())
                i.chapters = m_info.chapters;
            applyInfo(i);
            Library::self().watched(i.video);
            Q_EMIT infoChanged();
        } else {
            m_facts->setText(error);
        }
    });
}

void WatchPage::fetchDislikes(const Video &v)
{
    YouTube::dislikes(v.id, this, [this, id = v.id](qint64 likes, qint64 dislikes) {
        if (id != video().id)
            return;
        m_rydLikes = likes;
        m_rydDislikes = dislikes;
        showVotes();
    });
}

void WatchPage::useSampleDetails(const Video &v)
{
    m_rydLikes = m_info.likes;
    m_rydDislikes = m_info.dislikes;
    showVotes();
    Library::self().watched(v);
}

/// What the engine says about the playing video: its details, the account's like and subscription, what comes next, comments and chat.
void WatchPage::applyMetadata(const QJsonObject &o)
{
    const VideoInfo i = infoFromMetadata(o);
    applyAccountState(o);
    Thumbnails::self().rememberChannel(i.video.channelId, m_authorImage);
    applyInfo(i);
    Library::self().watched(i.video);
    takeSuggestions(o);
    const QSignalBlocker b(m_nextChips);
    m_nextChips->setNames({tr("All"), tr("From %1").arg(i.video.channel)});
    m_nextChips->setVisible(true);
    filterNext();
    m_comments->setDuration(i.video.live ? 0 : i.video.seconds);
    m_comments->setLive(o["commentsKey"_L1].toString());
    QTimer::singleShot(2500, this, [this, id = i.video.id] { // once this video is under way
        if (id == video().id)
            prefetchNext();
    });
    if (const QString chat = o["chatKey"_L1].toString(); !chat.isEmpty()) {
        m_chat->setKey(chat);
        m_hasChat = true;
        relayout();
        if (m_chatOpen && m_panelShown)
            (m_two ? m_panel2 : m_panel)->setCurrentWidget(m_chat);
    }
    Engine::self().call(u"storyboard"_s, {{u"videoId"_s, i.video.id}}, this, [this, id = i.video.id](const QJsonObject &s, const QString &error) {
        if (id == video().id && error.isEmpty())
            m_overlay->setStoryboard(Storyboard::parse(s));
    });
    Q_EMIT infoChanged();
}

/// The video's details as the engine has them, over what was known.
VideoInfo WatchPage::infoFromMetadata(const QJsonObject &o) const
{
    VideoInfo i = m_info;
    const auto set = [&](QString &to, const char *key) {
        if (const QString v = o[QLatin1String(key)].toString(); !v.isEmpty())
            to = v;
    };
    set(i.video.title, "title");
    set(i.video.channel, "author");
    set(i.video.channelId, "channelId");
    set(i.description, "description");
    set(i.subscribers, "subscribers");
    set(i.video.views, "views");
    if (!i.video.views.isEmpty() && i.video.views.at(i.video.views.size() - 1).isLetterOrNumber() && !i.video.views.contains(' '_L1))
        i.video.views = tr("%1 views").arg(i.video.views);
    set(i.video.age, "published");
    i.video.live = o["live"_L1].toBool();
    const auto chapters = o["chapters"_L1].toArray();
    if (!chapters.isEmpty()) {
        i.chapters.clear();
        for (const auto &c : chapters)
            i.chapters << Chapter {c.toObject()["startMs"_L1].toDouble() / 1000, c.toObject()["title"_L1].toString(), c.toObject()["image"_L1].toString()};
    }
    if (const double ms = o["durationMs"_L1].toDouble(); ms > 0)
        i.video.seconds = int(ms / 1000);
    return i;
}

void WatchPage::applyAccountState(const QJsonObject &o)
{
    m_likesText = o["likes"_L1].toString();
    m_accountSubscribed = o["subscribed"_L1].toBool();
    const int status = o["likeStatus"_L1].toInt(); // 1 liked, 2 disliked
    m_like->setChecked(status == 1);
    m_dislike->setChecked(status == 2);
    m_authorImage = o["authorImage"_L1].toString();
}

/// What comes next. If the video was opened from a mix or playlist, its list becomes the queue instead.
void WatchPage::takeSuggestions(const QJsonObject &o)
{
    m_related.clear();
    QSet<QString> seen {video().id};
    const auto groups = Engine::parseGroups(o["suggestions"_L1]);
    for (qsizetype n = 0; n < groups.size(); ++n) {
        const FeedGroup &g = groups[n];
        if (n == 0 && !video().listId.isEmpty() && o.contains("playlist"_L1)) { // a mix or playlist: it becomes the queue
            Library::self().playList(o["playlist"_L1].toObject()["title"_L1].toString(), video().listId, g, video().id);
            m_wanted = m_queue;
            relayout();
            m_panel->setCurrentWidget(m_queue);
            continue;
        }
        for (const Video &v : g.items) {
            const QString key = v.id.isEmpty() ? v.handle : v.id;
            if (!seen.contains(key)) {
                seen.insert(key);
                m_related << v;
            }
        }
    }
    if (const QJsonObject next = o["next"_L1].toObject(); !next.isEmpty()) // what YouTube would play
        if (const Video v = Engine::parseVideo(next); !v.id.isEmpty()) {
            m_related.removeIf([&](const Video &x) { return x.id == v.id; });
            m_related.prepend(v);
        }
}

void WatchPage::rate(const QString &value)
{
    if (Engine::live() && YouTube::isReal(video().id)) {
        if (!Engine::self().signedIn()) {
            m_like->setChecked(false);
            m_dislike->setChecked(false);
            (new SignInDialog(window()))->open();
        } else {
            Engine::self().act(u"rate"_s, {{u"videoId"_s, video().id}, {u"value"_s, value}}, [self = QPointer(this), id = video().id](const QString &error) {
                if (self && !error.isEmpty() && self->video().id == id) {
                    self->m_like->setChecked(false);
                    self->m_dislike->setChecked(false);
                    self->showVotes();
                }
            });
        }
    }
    showVotes();
}

void WatchPage::reportHistory()
{
    if (!Engine::live() || !YouTube::isReal(video().id) || !Engine::self().signedIn() || Library::self().historyPaused() || m_video->position() < 3)
        return;
    Engine::self().call(u"historyPosition"_s, {{u"videoId"_s, video().id}, {u"seconds"_s, QString::number(m_video->position(), 'f', 1)}}, nullptr, {});
}

/// "0:00 Intro / 1:20 The fix / …" in a description, when it really is a list of chapters.
static QList<Chapter> chaptersFrom(const QString &text, double duration)
{
    static const QRegularExpression line(
        u"^\\W{0,6}((?:\\d{1,2}:)?\\d{1,2}:\\d{2})\\W{0,5}\\s+(\\S.*)$|^(\\S.{1,80}?)\\W{1,5}((?:\\d{1,2}:)?\\d{1,2}:\\d{2})\\W{0,3}$"_s,
        QRegularExpression::UseUnicodePropertiesOption);
    QList<Chapter> out;
    const auto lines = text.split('\n'_L1);
    for (const QString &l : lines) {
        const auto m = line.match(l.trimmed());
        if (!m.hasMatch())
            continue;
        const bool first = !m.captured(1).isEmpty();
        const double at = Link::parseTime(m.captured(first ? 1 : 4));
        if (at < 0 || (duration > 0 && at >= duration) || (!out.isEmpty() && at <= out.last().start))
            continue;
        out << Chapter {at, m.captured(first ? 2 : 3).trimmed().left(100)};
    }
    return out.size() >= 3 && out.first().start < 1 ? out : QList<Chapter>(); // YouTube's own rule
}

void WatchPage::showDescription()
{
    const QString all = m_info.description.trimmed();
    QString part = all.section('\n'_L1, 0, 3);
    if (part.size() > 320)
        part = part.left(320);
    const bool folded = part.size() < all.size();
    m_desc->setDuration(m_info.video.seconds);
    m_desc->setPlain(folded && !m_descOpen ? part.trimmed() + u"…"_s : all);
    m_desc->setVisible(!all.isEmpty());
    m_descMore->setVisible(folded);
    m_descMore->setText(m_descOpen ? tr("Show Less") : tr("Show More"));
}

void WatchPage::startStream(double at)
{
    const QString id = video().id;
    if (m_retries >= 3) { // two other formats were tried too
        m_video->open(YouTube::url(id), at);
        return;
    }
    m_video->beginLoading();
    StreamResolver::self().get(id, this, [this, id, at](const QJsonObject &o, const QString &error) {
        if (id != video().id)
            return;
        Trace::mark("resolved");
        const auto s = error.isEmpty() ? StreamResolver::streams(o, m_video->maxHeight()) : StreamResolver::Streams();
        if (!s.address.isEmpty()) {
            m_video->setStreams(s.video, s.audio);
            if (at > 0)
                m_video->prepareSeek(at);
            m_video->open(s.address, at, StreamResolver::userAgent(o), s.sound);
        } else if (error.isEmpty() || error.contains("No answer"_L1))
            m_video->open(YouTube::url(id), at); // live, or something only yt-dlp inside mpv can play
        else
            m_video->fail(QString(error).remove(QRegularExpression(u"^\\[youtube\\] \\S+: "_s)));
    });
}

void WatchPage::loadSubtitles()
{
    const QString id = video().id, code = m_captionCode.isEmpty() ? YouTube::bestSubtitles(m_info.subtitles) : m_captionCode;
    if (code.isEmpty() || m_captionLoaded == id + '/'_L1 + code)
        return;
    m_captionLoaded = id + '/'_L1 + code;
    m_overlay->setCaptionTracks(m_info.subtitles, code);
    const auto wanted = [this, id, code] { return id == video().id && m_captionLoaded == id + '/'_L1 + code; };
    if (!YouTube::isReal(id)) {
        YouTube::transcript(id, code, this, [this, wanted](const QList<Cue> &cues, const QString &) {
            if (wanted())
                m_overlay->captions().setCues(cues);
        });
        return;
    }
    YouTube::captions(id, code, this, [this, wanted](const QByteArray &data, const QString &error) {
        if (!wanted())
            return;
        const TimedText t = TimedText::parse(data);
        t.empty() ? m_overlay->captions().setCues(YouTube::parseCaptions(data)) : m_overlay->captions().setTimed(t);
        m_overlay->update();
        if (m_overlay->captions().empty()) {
            m_captionLoaded.clear();
            Q_EMIT Library::self().notice(error.isEmpty() ? tr("No captions in that language.") : error, {});
        }
    });
}

void WatchPage::prefetchNext()
{
    const auto &lib = Library::self();
    if (lib.queueAt() + 1 < lib.queue().size())
        StreamResolver::self().prefetch(lib.queue().at(lib.queueAt() + 1).id);
    int n = 0;
    for (const Video &v : std::as_const(m_related))
        if (v.kind == Video::Video_ && !v.live && n++ < 2)
            n == 1 ? StreamResolver::self().prefetchMedia(v.id, m_video->maxHeight()) : StreamResolver::self().prefetch(v.id);
}

void WatchPage::applyInfo(const VideoInfo &info)
{
    m_info = info;
    const Video &v = info.video;
    m_overlay->setInfo(info);
    m_title->setText(v.title);
    m_channel->setText(u"<b>%1</b><br><small>%2</small>"_s.arg(v.channel.toHtmlEscaped(), info.subscribers.toHtmlEscaped()));
    m_avatar->setPixmap(v.channel.isEmpty() ? QPixmap() : Thumbnails::self().avatar(m_authorImage, v.channel, 40, devicePixelRatioF()));
    m_facts->setText(QStringList {v.views, v.age}.filter(QRegularExpression(u"."_s)).join(u" · "_s));
    if (m_info.chapters.isEmpty() && !v.live) // many videos list their chapters in the text only
        m_info.chapters = chaptersFrom(info.description, v.seconds);
    if (!m_info.chapters.isEmpty())
        m_overlay->setInfo(m_info);
    m_overlay->setCaptionTracks(info.subtitles, m_captionCode.isEmpty() ? YouTube::bestSubtitles(info.subtitles) : m_captionCode);
    m_video->setCaptionsAvailable(!info.subtitles.isEmpty());
    showDescription();
    m_chapterModel->clear();
    m_chapterAt = -1;
    for (qsizetype n = 0; n < m_info.chapters.size(); ++n) {
        const Chapter &c = m_info.chapters[n];
        auto *i = new QStandardItem(c.title);
        i->setData(c.start, VideoModel::StartRole);
        i->setData(v.id, Qt::UserRole + 20);
        i->setData(c.image, Qt::UserRole + 22);
        const double end = n + 1 < m_info.chapters.size() ? m_info.chapters[n + 1].start : YouTube::isReal(v.id) ? v.seconds : 120;
        i->setData(end - c.start, Qt::UserRole + 21);
        m_chapterModel->appendRow(i);
    }
    m_chapterStack->setCurrentIndex(m_info.chapters.isEmpty());
    m_transcript->setInfo(info);
    arrangeTabs();
    showSubscribed();
    showVotes();
}

void WatchPage::showVotes()
{
    const bool ryd = Settings::Player::dislikes.get();
    const qint64 likes = m_info.likes >= 0 ? m_info.likes : m_rydLikes, dislikes = ryd ? m_rydDislikes : -1;
    m_like->setText(likes < 0 && !m_likesText.isEmpty() ? m_likesText : likes >= 0 ? YouTube::shortCount(likes + m_like->isChecked()) : QString());
    m_dislike->setText(dislikes >= 0 ? YouTube::shortCount(dislikes + m_dislike->isChecked()) : QString());
    m_dislike->setToolTip(dislikes >= 0 ? tr("I dislike this\nAbout %1 dislikes, estimated by Return YouTube Dislike").arg(QLocale().toString(dislikes))
                                        : tr("I dislike this"));
    m_ratio->set(dislikes >= 0 && likes + dislikes > 0 ? double(likes) / double(likes + dislikes) : -1);
}

void WatchPage::showSubscribed()
{
    const bool account = Engine::live() && YouTube::isReal(video().id) && Engine::self().signedIn();
    const bool on = account ? m_accountSubscribed : Library::self().subscribed(localKey(video()));
    m_subscribe->setChecked(on);
    m_subscribe->setText(on ? tr("Subscribed") : tr("Subscribe"));
    m_subscribe->setEnabled(!video().channel.isEmpty());
}

void WatchPage::filterNext()
{
    const QString c = m_nextChips->current();
    QList<Video> out;
    if (c == tr("From %1").arg(video().channel) && YouTube::isReal(video().id)) {
        for (const Video &v : std::as_const(m_related))
            if (v.channel == video().channel)
                out << v;
    } else if (c == tr("From %1").arg(video().channel))
        out = Sample::channelUploads(video().channel, 16);
    else
        for (const Video &v : std::as_const(m_related))
            if (c != tr("Live") || v.live)
                out << v;
    if (c == tr("Related"))
        std::reverse(out.begin(), out.end());
    m_nextModel->setVideos(out);
    m_nextStack->setCurrentIndex(out.isEmpty());
    m_next->scrollToTop();
}

void WatchPage::followPosition()
{
    const double pos = m_video->position();
    if (m_notes->isVisible())
        m_notes->setPosition(pos);
    if (!m_video->loading() && m_video->duration() > 0 && qAbs(pos - m_marked) > 4) { // for Continue watching
        m_marked = pos;
        if (pos > 4)
            Library::self().setProgress(video(), m_video->ended() ? m_video->duration() : pos, m_video->duration());
    }
    if (!m_resumed && m_video->duration() > 0) { // continue where the account left off
        m_resumed = true;
        const int from = int(m_resumeAt);
        if (video().linkSeconds < 0 && from > 10 && from < m_video->duration() * 0.95 && qAbs(pos - from) < 8) {
            m_overlay->offer(tr("Resumed at %1 · Start over").arg(Duration::clock(from)), 6000, [this] { m_video->seek(0); });
        }
    }
    if (!m_prepared && m_video->duration() > 60 && m_video->duration() - pos < 25) { // the next one is ready when this one ends
        m_prepared = true;
        prefetchNext();
    }
    m_transcript->setPosition(pos);
    m_comments->setPosition(pos);
    int at = -1;
    for (int i = 0; i < m_chapterModel->rowCount(); ++i)
        if (m_chapterModel->item(i)->data(VideoModel::StartRole).toDouble() <= pos)
            at = i;
    if (at == m_chapterAt)
        return;
    if (auto *old = m_chapterModel->item(m_chapterAt))
        old->setData(false, VideoModel::CurrentRole);
    m_chapterAt = at;
    if (auto *now = m_chapterModel->item(at)) {
        now->setData(true, VideoModel::CurrentRole);
        if (!m_chapterView->underMouse())
            m_chapterView->scrollTo(now->index());
    }
}

/// The video is over: what is queued follows at once, anything else counts down first.
void WatchPage::ended()
{
    Library::self().setProgress(video(), m_video->duration(), m_video->duration());
    if (m_overlay->isHidden())
        return;
    const auto &lib = Library::self();
    const bool queued = lib.queueAt() + 1 < lib.queue().size();
    if (queued && m_overlay->autoplay()) {
        m_overlay->hold(m_video->grabFramebuffer());
        playNext();
        return;
    }
    QList<Video> list;
    for (const Video &v : std::as_const(m_related))
        if (v.kind == Video::Video_ && !v.shorts && list.size() < 12)
            list << v;
    if (m_video->looping())
        return;
    m_end->setSmall(outside());
    m_end->begin(list, m_overlay->autoplay() && !list.isEmpty() ? Settings::Player::countdown.get() : 0);
    if (m_overlay->autoplay() && !list.isEmpty())
        StreamResolver::self().prefetchMedia(list.first().id, m_video->maxHeight());
}

void WatchPage::playNext()
{
    auto &lib = Library::self();
    if (lib.queueAt() + 1 < lib.queue().size()) {
        const Video v = lib.queue().at(lib.queueAt() + 1);
        lib.setQueueAt(lib.queueAt() + 1);
        Q_EMIT openVideo(v, false);
    } else {
        for (const Video &v : std::as_const(m_related))
            if (v.kind == Video::Video_) {
                Q_EMIT openVideo(v, false);
                return;
            }
    }
}

void WatchPage::setTheater(bool on)
{
    const QRect from = m_place;
    const bool moves = on != m_theater && isVisible() && !outside() && !m_full && FrameClock::speed() > 0;
    m_theater = on;
    m_overlay->setModes(m_theater, m_full);
    relayout();
    if (!moves || from.isEmpty() || from == m_place)
        return;
    // One continuous change of size rather than a jump.
    const QRect to = m_place;
    const int radius = m_video->cornerRadius();
    m_morph = Spring(0, 320, 34);
    m_morph.target = 1;
    m_video->setGeometry(from);
    FrameClock::self().run(this, [this, from, to, radius](double dt) {
        if (m_place != to || outside() || m_full) // something else was decided meanwhile
            return false;
        const bool more = m_morph.step(dt);
        const double t = m_morph.value;
        const auto mix = [t](int a, int b) { return qRound(a + (b - a) * t); };
        m_video->setCornerRadius(more ? 0 : radius);
        m_video->setGeometry(more ? QRect(mix(from.x(), to.x()), mix(from.y(), to.y()), mix(from.width(), to.width()), mix(from.height(), to.height())) : to);
        return more;
    });
}

void WatchPage::setFullscreen(bool on)
{
    if (m_full == on)
        return;
    m_full = on;
    m_overlay->setModes(m_theater, m_full);
    relayout();
}

void WatchPage::showEvent(QShowEvent *e)
{
    GlassPane::showEvent(e);
    relayout();
}

/// The edges that can be dragged.
void WatchPage::buildDividers()
{
    m_grip = new Divider(Qt::Horizontal, this);
    connect(m_grip, &Divider::dragged, this, [this](const QPoint &global) {
        const int fromRight = width() - 12 - mapFromGlobal(global).x();
        if (!m_theater && Metrics::ultrawide(width(), height())) {
            Settings::Player::ultraPanelWidth.set(qMax(Metrics::px(280), fromRight));
        } else {
            m_panelWidth = qMax(Metrics::px(280), (fromRight - 6) / (m_two ? 2 : 1));
            Settings::Player::panelWidth.set(m_panelWidth);
        }
        relayout();
    });
    connect(m_grip, &Divider::reset, this, [this] {
        if (!m_theater && Metrics::ultrawide(width(), height())) {
            Settings::Player::ultraPanelWidth.reset();
        } else {
            Settings::Player::panelWidth.reset();
            m_panelWidth = Settings::Player::panelWidth.get();
        }
        relayout();
    });
    m_columnGrip = new Divider(Qt::Horizontal, this);
    connect(m_columnGrip, &Divider::dragged, this, [this](const QPoint &global) {
        const int from = m_panel2->x(), room = m_panel->geometry().right() + 1 - from;
        if (room > 0)
            Settings::Player::panelSplit.set(qBound(0.3, double(mapFromGlobal(global).x() - from) / room, 0.7));
        relayout();
    });
    connect(m_columnGrip, &Divider::reset, this, [this] {
        Settings::Player::panelSplit.reset();
        relayout();
    });
    m_infoGrip = new Divider(Qt::Vertical, this);
    connect(m_infoGrip, &Divider::dragged, this, [this](const QPoint &global) {
        Settings::Player::infoHeight.set(qMax(Metrics::px(84), height() - mapFromGlobal(global).y() + 12));
        relayout();
    });
    connect(m_infoGrip, &Divider::reset, this, [this] {
        Settings::Player::infoHeight.reset();
        relayout();
    });
}

/// At the end of each column's tabs: the panel shown there, into a window of its own.
void WatchPage::buildPopButtons()
{
    for (QTabWidget *t : {m_panel, m_panel2}) {
        auto *b = new QToolButton(t);
        b->setObjectName(u"popOut"_s);
        b->setAutoRaise(true);
        b->setIcon(Glyphs::theme("window-new", "view-list-details"));
        b->setToolTip(tr("Open this panel in its own window"));
        b->setAccessibleName(b->toolTip());
        t->setCornerWidget(b, Qt::TopRightCorner);
        connect(b, &QToolButton::clicked, this, [this, t] { popOut(t->currentWidget()); });
    }
}

PanelWindow *WatchPage::windowOf(const QWidget *panel) const
{
    for (const auto &w : m_windows)
        if (w && w->panel() == panel)
            return w;
    return nullptr;
}

void WatchPage::popOut(QWidget *panel)
{
    if (!panel || panel == m_infoArea || poppedOut(panel))
        return;
    const struct
    {
        QWidget *page;
        const char *key;
        QString title;
    } names[] = {{m_nextStack->parentWidget(), "next", tr("Next")}, {m_queue, "queue", tr("Queue")},
                 {m_comments, "comments", tr("Comments")},         {m_chapterStack, "chapters", tr("Chapters")},
                 {m_transcript, "transcript", tr("Transcript")},   {m_notes, "notes", tr("Notes")},
                 {m_chat, "chat", tr("Chat")}};
    for (const auto &n : names) {
        if (n.page != panel)
            continue;
        for (QTabWidget *t : {m_panel, m_panel2})
            if (const int i = t->indexOf(panel); i >= 0)
                t->removeTab(i);
        auto *w = new PanelWindow(panel, QString::fromLatin1(n.key), tr("%1 – GlassTube").arg(n.title), this);
        connect(w, &PanelWindow::closed, this, [this, panel] { putBack(panel); });
        m_windows << w;
        w->show();
        relayout();
        return;
    }
}

void WatchPage::putBack(QWidget *panel)
{
    PanelWindow *w = windowOf(panel);
    if (!w)
        return;
    m_windows.removeAll(w);
    w->giveBack(this);
    m_wanted = panel;
    relayout();
}

/// Labels when they fit, icons when they do not.
void WatchPage::tabLabels()
{
    const struct
    {
        QWidget *page;
        QString text;
        const char *icon;
    } all[] = {{m_nextStack->parentWidget(), tr("Next"), "media-skip-forward"},
               {m_queue, tr("Queue"), "media-playlist-append"},
               {m_comments, tr("Comments"), "dialog-messages"},
               {m_chapterStack, tr("Chapters"), "view-list-details"},
               {m_transcript, tr("Transcript"), "view-list-text"},
               {m_notes, tr("Notes"), "document-edit"},
               {m_chat, tr("Chat"), "im-user"},
               {m_infoArea, tr("Info"), "documentinfo"}};
    for (QTabWidget *w : {m_panel, m_panel2}) {
        int need = 0;
        for (const auto &t : all)
            if (w->indexOf(t.page) >= 0)
                need += w->fontMetrics().horizontalAdvance(t.text) + Metrics::px(30);
        const bool icons = need > w->width() - (w->cornerWidget() ? w->cornerWidget()->sizeHint().width() : 0);
        for (const auto &t : all)
            if (const int i = w->indexOf(t.page); i >= 0) {
                w->setTabText(i, icons ? QString() : t.text);
                w->setTabIcon(i, icons ? Glyphs::theme(t.icon, "view-list-details") : QIcon());
                w->setTabToolTip(i, icons ? t.text : QString());
            }
    }
}

/// Talk (comments, chat) in one column and what to watch in the other, when there is room for both.
void WatchPage::arrangePanels(bool infoInPanel, bool two)
{
    if (infoInPanel != m_infoInPanel) {
        m_infoInPanel = infoInPanel;
        if (!infoInPanel) {
            m_panel->removeTab(m_panel->indexOf(m_infoArea));
            m_infoArea->setParent(this);
            m_infoArea->show();
        } else {
            m_wanted = m_infoArea;
        }
    }
    m_two = two;
    arrangeTabs();
    m_panel2->setVisible(two);
}

void WatchPage::arrangeTabs()
{
    QList<QWidget *> talk, right;
    if (m_hasChat && m_chatOpen)
        talk << m_chat;
    if (m_talkOpen)
        talk << m_comments;
    if (m_infoInPanel)
        right << m_infoArea;
    if (!m_two)
        right += talk;
    right << m_nextStack->parentWidget();
    if (!Library::self().queue().isEmpty())
        right << m_queue;
    if (!m_info.chapters.isEmpty())
        right << m_chapterStack;
    if (!m_info.subtitles.isEmpty())
        right << m_transcript;
    if (m_notesOpen || Notes::self().count(video().id) > 0)
        right << m_notes;
    const auto away = [this](QWidget *w) { return poppedOut(w); };
    talk.removeIf(away);
    right.removeIf(away);
    const auto fill = [this](QTabWidget *t, const QList<QWidget *> &want) {
        QWidget *current = t->currentWidget();
        bool changed = t->count() != want.size();
        for (int i = 0; i < t->count() && !changed; ++i)
            changed = t->widget(i) != want[i];
        if (!changed)
            return;
        const QSignalBlocker b(t);
        for (int i = t->count() - 1; i >= 0; --i)
            if (QWidget *w = t->widget(i); !want.contains(w)) {
                t->removeTab(i);
                if (!m_panel->isAncestorOf(w) || w->parentWidget() != this) {
                    w->setParent(this); // kept for when there is something in it
                    w->hide();
                }
            }
        for (int i = 0; i < want.size(); ++i) {
            if (t->indexOf(want[i]) == i)
                continue;
            if (QTabWidget *other = t == m_panel ? m_panel2 : m_panel; other->indexOf(want[i]) >= 0)
                other->removeTab(other->indexOf(want[i]));
            if (const int at = t->indexOf(want[i]); at >= 0)
                t->removeTab(at);
            t->insertTab(i, want[i], QString());
        }
        // What was chosen, if it is there; else what was shown; else what comes next.
        QWidget *show = m_wanted && want.contains(m_wanted.data()) ? m_wanted.data()
            : want.contains(current)                               ? current
            : want.contains(m_nextStack->parentWidget())           ? m_nextStack->parentWidget()
                                                                   : want.value(0);
        if (show)
            t->setCurrentWidget(show);
    };
    fill(m_panel2, m_two ? talk : QList<QWidget *>());
    fill(m_panel, right);
    for (QTabWidget *t : {m_panel, m_panel2})
        t->cornerWidget()->setVisible(t->count() > 0 && t->currentWidget() != m_infoArea);
    tabLabels();
    talkButtons();
}

void WatchPage::talkButtons()
{
    if (!m_talkButton)
        return;
    m_talkButton->setChecked(m_talkOpen);
    m_talkButton->setToolTip(m_talkOpen ? tr("Hide the Comments") : tr("Show the comments"));
    if (m_chatButton->isHidden() == m_hasChat)
        m_chatButton->setVisible(m_hasChat);
    m_chatButton->setChecked(m_chatOpen);
    m_chatButton->setToolTip(m_chatOpen ? tr("Hide the Live Chat") : tr("Show the live chat"));
}

bool WatchPage::commentsShown() const
{
    if (poppedOut(m_comments))
        return true;
    return m_talkOpen && m_panelShown && (m_two ? m_panel2->currentWidget() == m_comments : m_panel->currentWidget() == m_comments);
}

void WatchPage::showComments(bool on)
{
    if (PanelWindow *w = windowOf(m_comments)) {
        if (on) {
            w->raise();
            w->activateWindow();
            return;
        }
        putBack(m_comments);
    }
    m_talkOpen = on;
    Settings::Player::commentsOpen.set(on);
    if (on) {
        m_panelShown = true;
        m_wanted = m_comments;
    } else if (m_wanted == m_comments) {
        m_wanted = nullptr;
    }
    relayout();
    if (on) {
        (m_two ? m_panel2 : m_panel)->setCurrentWidget(m_comments);
        if (m_two)
            m_wanted = nullptr; // the other column keeps what it shows
        revealPanels();
    }
}

void WatchPage::showChat(bool on)
{
    if (PanelWindow *w = windowOf(m_chat)) {
        if (on) {
            w->raise();
            w->activateWindow();
            return;
        }
        putBack(m_chat);
    }
    m_chatOpen = on;
    Settings::Player::chatOpen.set(on);
    if (on)
        m_panelShown = true;
    relayout();
    if (on && m_hasChat) {
        (m_two ? m_panel2 : m_panel)->setCurrentWidget(m_chat);
        revealPanels();
    }
}

void WatchPage::setPanelShown(bool on)
{
    m_panelShown = on;
    relayout();
}

/// Where the video goes, unless it floats outside the page.
void WatchPage::placeVideo(const QRect &r, int radius)
{
    m_place = r;
    m_away->setGeometry(r);
    if (!outside()) {
        m_video->setCornerRadius(radius);
        m_video->setGeometry(r);
    }
}

/// 16:9 for `width`, but leaving `keep` pixels of the page's height for what is below.
int WatchPage::videoHeight(int width, int keep) const
{
    return qBound(90, width * 9 / 16, qMax(90, height() - keep));
}

void WatchPage::relayout()
{
    const int W = width(), H = height();
    m_infoArea->setVisible(!m_full || m_infoInPanel);
    m_panel->setVisible(!m_full);
    m_grip->setVisible(false);
    m_columnGrip->setVisible(false);
    m_infoGrip->setVisible(false);
    m_pullMax = 0;
    if (m_full) {
        m_split->hide();
        m_panel2->hide();
        placeVideo({0, 0, W, H}, 0);
        return;
    }
    const bool stacked = W < Metrics::px(700) || (H > W * 1.15 && W < Metrics::px(1500)); // narrow, or tall
    if (stacked || !m_theater)
        m_split->hide();
    const bool talk = (m_talkOpen && !poppedOut(m_comments)) || (m_hasChat && m_chatOpen && !poppedOut(m_chat));
    const bool two = !stacked && W >= Metrics::px(1280) && m_panelShown && talk; // comments get a column of their own
    const bool tabInfo = stacked && W < Metrics::px(840); // the info becomes a tab
    arrangePanels(tabInfo, two || (stacked && !tabInfo && talk));
    if (stacked)
        layoutStacked(talk, tabInfo);
    else
        layoutBeside(two);
}

/// The video across the top, everything else below it.
void WatchPage::layoutStacked(bool talk, bool tabInfo)
{
    const int W = width(), H = height(), m = W < Metrics::px(560) ? 8 : 12;
    const int vh = H < Metrics::px(420) ? H : videoHeight(W, Metrics::px(150)); // a low window shows the video alone
    placeVideo({0, 0, W, vh}, 0);
    const int top = vh + 6, rest = qMax(0, H - top - 4);
    if (tabInfo) {
        m_panel->setGeometry(m, top, W - 2 * m, rest);
    } else { // tall and wide enough: info across, then two lists beside each other
        const int ih = qMin(Metrics::px(150), rest / 3), half = (W - 3 * m) / 2;
        m_infoArea->setGeometry(m, top, W - 2 * m, ih);
        m_panel2->setGeometry(m, top + ih + 6, half, rest - ih - 6);
        m_panel->setGeometry(talk ? 2 * m + half : m, top + ih + 6, talk ? half : W - 2 * m, rest - ih - 6);
    }
    m_panel->setVisible(rest > 40);
    tabLabels();
}

/// The side panels' width: as the user dragged it, within what leaves the video room.
int WatchPage::panelWidthFor(bool two) const
{
    const int W = width(), m = W < Metrics::px(560) ? 8 : 12, side = Metrics::px(280);
    const int most = qMax(side, two ? W * 46 / 100 : W * 42 / 100);
    if (two)
        return qBound(2 * side + m, 2 * qMin(m_panelWidth, W * (m_theater ? 24 : 19) / 100) + m, most);
    return qBound(side, m_panelWidth, most);
}

/// The video at the left (or across, in theater), the info under it, the panels at the right.
void WatchPage::layoutBeside(bool two)
{
    const int W = width(), H = height(), m = W < Metrics::px(560) ? 8 : 12;
    const bool low = H < Metrics::px(430);
    if (!m_theater && Metrics::ultrawide(W, H)) {
        layoutUltrawide(two);
        return;
    }
    const bool panel = m_panelShown && m_panel->count() + m_panel2->count() > 0 && !(m_theater && low); // nothing readable would fit below the video
    int pw = panel ? panelWidthFor(two) : 0;
    int left = W - 2 * m - (panel ? pw + m : 0);
    if (!m_theater) { // whole 16:9 pixels, or hairline bars appear beside the picture
        const int cut = left % 16;
        left -= cut;
        pw += panel ? cut : 0;
    }
    int below = 0; // in theater: what is under the video fills the room there is, and is never squashed
    const int infoTop = m_theater ? placeTheaterVideo(low, below) : placeDefaultVideo(left, low);
    const int infoW = qMin(left, Metrics::px(1180)); // lines of text stay readable
    m_infoArea->setGeometry(m, infoTop, infoW, below ? below : qMax(0, H - infoTop - m));
    m_panel->setVisible(panel);
    m_panel2->setVisible(panel && two);
    if (!m_theater && !low) {
        m_infoGrip->setGeometry(m, infoTop - m + 4, left, m);
        m_infoGrip->setVisible(true);
        m_infoGrip->raise();
    }
    if (!panel)
        return;
    const int top = m_theater ? infoTop : m, ph = below ? below : H - top - m;
    placePanels(W - pw - m, top, pw, ph, two);
}

int WatchPage::infoRoom() const
{
    const int chosen = Settings::Player::infoHeight.get();
    return chosen > 0 ? qBound(Metrics::px(84), chosen, height() * 6 / 10) : Metrics::px(170);
}

/// Ultrawide: the video as tall as the page allows, its information exactly under it, and what that leaves to the
/// side panels. What still remains is shared as margins, so nothing is stretched or left stranded.
void WatchPage::layoutUltrawide(bool two)
{
    const int W = width(), H = height(), m = 12;
    const bool panel = m_panelShown && m_panel->count() + m_panel2->count() > 0;
    two = two && m_panel->count() > 0 && m_panel2->count() > 0;
    int vw = videoHeight(W, infoRoom()) * 16 / 9;
    const int chosen = Settings::Player::ultraPanelWidth.get();
    int pw = 0;
    if (panel) {
        const int least = two ? 2 * Metrics::px(360) + m : Metrics::px(360);
        const int most = two ? 2 * Metrics::px(700) + m : Metrics::px(640);
        pw = chosen > 0 ? qBound(two ? 2 * Metrics::px(280) + m : Metrics::px(280), chosen, W - 3 * m - Metrics::px(640))
                        : qBound(least, W - 3 * m - vw, most);
    }
    const int left = W - 2 * m - (panel ? pw + m : 0);
    vw = qMin(vw, left);
    vw -= vw % 16; // whole 16:9 pixels
    const int vh = vw * 9 / 16;
    // By itself the whole group is centred; once the divider has been dragged the panels stay at the edge.
    const bool centred = !panel || chosen <= 0;
    const int x = centred ? (W - vw - (panel ? m + pw : 0)) / 2 : m + (left - vw) / 2;
    placeVideo({x, m, vw, vh}, 12);
    const int infoTop = vh + 2 * m - 4;
    m_infoArea->setGeometry(x, infoTop, vw, qMax(0, H - infoTop - m));
    m_infoGrip->setGeometry(x, vh + m, vw, m);
    m_infoGrip->setVisible(true);
    m_infoGrip->raise();
    m_panel->setVisible(panel);
    m_panel2->setVisible(panel && m_panel2->count() > 0);
    if (panel)
        placePanels(centred ? x + vw + m : W - pw - m, m, pw, H - 2 * m, m_two);
}

/// Theater: the video across the window; the bar under it gives room to the panels when dragged. Returns where the info starts.
int WatchPage::placeTheaterVideo(bool low, int &below)
{
    const int W = width(), H = height(), m = W < Metrics::px(560) ? 8 : 12;
    const int most = videoHeight(W, low ? 60 : 190);
    const int least = low ? most : qMin(most, qMax(Metrics::px(200), H * 42 / 100));
    m_pullMax = most - least;
    if (!FrameClock::self().running(m_split) && !(m_split->isVisible() && m_splitDrag)) {
        if (m_pullShare >= 0)
            m_pull.snap(m_pullShare * m_pullMax);
        else // at first: a picture still larger than outside theater, and lists one can read
            m_pull.snap(qBound(0, most - videoHeight(W, qMax(190, H * 30 / 100)), most - least));
    }
    m_pull.value = qBound(0.0, m_pull.value, m_pullMax);
    m_pull.target = qBound(0.0, m_pull.target, m_pullMax);
    const int vh = most - qRound(m_pull.value);
    placeVideo({0, 0, W, vh}, 0);
    below = qMax(H - vh - 2 * m, qMin(H - least - 2 * m, Metrics::px(240)));
    m_split->setGeometry(0, vh, W, m);
    m_split->setVisible(m_pullMax > 20);
    return vh + m;
}

/// Beside the panels, never wider than the picture needs: no bars beside it on wide, low windows.
int WatchPage::placeDefaultVideo(int left, bool low)
{
    const int m = width() < Metrics::px(560) ? 8 : 12;
    const int vh = videoHeight(left, low ? Metrics::px(84) : infoRoom());
    const int vw = qMin(left, qMax(Metrics::px(320), vh * 16 / 9));
    placeVideo({m + (left - vw) / 2, m, vw, vh}, 12);
    return vh + 2 * m - 4;
}

/// One panel, or two: talk next to the video, what to watch at the edge. The grip between resizes them.
void WatchPage::placePanels(int x, int top, int width, int height, bool two)
{
    const int m = this->width() < Metrics::px(560) ? 8 : 12;
    if (two && m_panel->count() > 0 && m_panel2->count() > 0) {
        const int first = int((width - m) * qBound(0.3, Settings::Player::panelSplit.get(), 0.7));
        m_panel2->setGeometry(x, top, first, height);
        m_panel->setGeometry(x + first + m, top, width - first - m, height);
        m_columnGrip->setGeometry(x + first, top, m, height);
        m_columnGrip->setVisible(true);
    } else { // one column with something in it takes the room
        QTabWidget *only = m_panel->count() > 0 ? m_panel : m_panel2;
        QTabWidget *other = only == m_panel ? m_panel2 : m_panel;
        only->setGeometry(x, top, width, height);
        other->hide();
    }
    m_grip->setVisible(true);
    m_grip->setGeometry(x - m, top, m, height);
    tabLabels();
}

void WatchPage::pullTo(double px, bool animate)
{
    if (m_pullMax <= 0)
        return;
    px = qBound(0.0, px, m_pullMax);
    m_pullShare = px / m_pullMax;
    m_saveShare->start();
    if (!animate || FrameClock::speed() == 0) {
        m_pull.snap(px);
        relayout();
        return;
    }
    m_pull.target = px;
    FrameClock::self().run(m_split, [this](double dt) {
        if (!m_theater || m_full || m_pullMax <= 0)
            return false;
        bool more = m_pull.step(dt) && qAbs(m_pull.target - m_pull.value) > 0.4;
        if (!more)
            m_pull.snap(m_pull.target);
        relayout();
        return more;
    });
}

void WatchPage::revealPanels()
{
    if (m_theater && !m_full && isVisible())
        pullTo(m_pullMax, true);
}

/// Below the video in theater: first the video makes room, then the list moves; and the other way up.
bool WatchPage::wheelBelow(QWidget *at, QWheelEvent *e)
{
    const bool pixels = !e->pixelDelta().isNull();
    const double dy = pixels ? e->pixelDelta().y() : e->angleDelta().y() / 120.0 * Metrics::px(110);
    if (qAbs(dy) < 0.5 || e->modifiers() || qAbs(e->angleDelta().x()) > qAbs(e->angleDelta().y()))
        return false;
    if (dy < 0 && m_pull.target >= m_pullMax - 0.5)
        return false;
    if (dy > 0) {
        if (m_pull.target <= 0.5)
            return false;
        for (QWidget *w = at; w && w != this; w = w->parentWidget())
            if (auto *a = qobject_cast<QAbstractScrollArea *>(w); a && a->verticalScrollBar()->value() > a->verticalScrollBar()->minimum())
                return false;
    }
    pullTo(m_pull.target - dy, !pixels);
    e->accept();
    return true;
}

bool WatchPage::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() == QEvent::Wheel) {
        auto *at = qobject_cast<QWidget *>(o);
        if (at && m_theater && !m_full && m_pullMax > 0 && isVisible()
            && (at == this || m_infoArea->isAncestorOf(at) || m_panel->isAncestorOf(at) || m_panel2->isAncestorOf(at) || at == m_split || at == m_infoArea
                || at == m_panel || at == m_panel2))
            return wheelBelow(at, static_cast<QWheelEvent *>(e));
        return GlassPane::eventFilter(o, e);
    }
    if (o == m_split) {
        auto *me = static_cast<QMouseEvent *>(e);
        if (e->type() == QEvent::MouseButtonPress && me->button() == Qt::LeftButton) {
            m_splitDrag = true;
            m_splitFrom = me->globalPosition().toPoint();
            m_splitAt = m_pull.value;
            return true;
        }
        if (e->type() == QEvent::MouseMove && m_splitDrag) {
            pullTo(m_splitAt + m_splitFrom.y() - me->globalPosition().y(), false);
            return true;
        }
        if (e->type() == QEvent::MouseButtonRelease) {
            m_splitDrag = false;
            return true;
        }
        if (e->type() == QEvent::MouseButtonDblClick) {
            pullTo(pulled() > 0.5 ? 0 : m_pullMax, true);
            return true;
        }
    }
    if (o == m_video && e->type() == QEvent::Resize) {
        m_overlay->setGeometry(m_video->rect());
    } else if (o == m_channel && e->type() == QEvent::MouseButtonRelease && !video().channel.isEmpty()) {
        Q_EMIT openSection(video().channelId.isEmpty() ? u"Channel:"_s + video().channel : u"Channel:%1|%2"_s.arg(video().channelId, video().channel));
    }
    return GlassPane::eventFilter(o, e);
}

void WatchPage::popupMenu(const QPoint &global)
{
    auto *m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    QAction *loop = m->addAction(Glyphs::theme("media-playlist-repeat"), tr("Loop"));
    loop->setCheckable(true);
    loop->setChecked(m_video->looping());
    connect(loop, &QAction::toggled, m_video, &VideoSurface::setLooping);
    m->addSeparator();
    connect(m->addAction(Glyphs::theme("tab-duplicate", "tab-new"), tr("Open in new tab")), &QAction::triggered, this,
            [this] { Q_EMIT openVideo(video(), true); });
    connect(m->addAction(Glyphs::icon(Glyphs::Pip), pip() ? tr("Back to tab") : tr("Picture in Picture")), &QAction::triggered, m_overlay,
            &PlayerOverlay::pipRequested);
    if (YouTube::isReal(video().id))
        connect(m->addAction(Glyphs::theme("edit-copy"), tr("Copy link")), &QAction::triggered, this,
                [this] { QGuiApplication::clipboard()->setText(YouTube::url(video().id)); });
    connect(m->addAction(Glyphs::theme("folder-download"), tr("Download…")), &QAction::triggered, this,
            [this] { DownloadDialog::ask(video(), window(), &m_info); });
    connect(m->addAction(Glyphs::theme("camera-photo", "insert-image"), tr("Save a screenshot")), &QAction::triggered, m_overlay,
            &PlayerOverlay::takeScreenshot);
    if (YouTube::isReal(video().id))
        connect(m->addAction(Glyphs::theme("insert-image", "image-x-generic"), tr("Save thumbnail")), &QAction::triggered, this,
                [this] { Screenshot::saveThumbnail(video()); });
    CommentsDialog::addTo(m, video(), this);
    connect(m->addAction(Glyphs::theme("dialog-messages"), commentsShown() ? tr("Hide comments") : tr("Show comments")), &QAction::triggered, this,
            [this] { showComments(!commentsShown()); });
    if (!m_info.subtitles.isEmpty())
        connect(m->addAction(Glyphs::theme("view-list-text"), tr("Transcript")), &QAction::triggered, this, [this] {
            setPanelShown(true);
            m_wanted = m_transcript;
            m_panel->setCurrentWidget(m_transcript);
        });
    connect(m->addAction(Glyphs::theme("view-fullscreen"), m_full ? tr("Exit Full Screen") : tr("Full Screen")), &QAction::triggered, m_overlay,
            &PlayerOverlay::fullscreenRequested);
    m->popup(global);
}
