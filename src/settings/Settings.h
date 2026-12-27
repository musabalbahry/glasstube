// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include <QPointF>
#include <QSettings>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariant>

/// The settings file, ~/.config/glasstube/glasstube.ini.
inline QSettings appSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("glasstube"), QStringLiteral("glasstube"));
}

/// One setting: where it is kept in the settings file, and its value until the user changes it.
template<typename T>
class Setting
{
public:
    Setting(const char *key, T fallback)
        : m_key(QString::fromLatin1(key))
        , m_fallback(std::move(fallback))
    {
    }
    T get() const { return appSettings().value(m_key, QVariant::fromValue(m_fallback)).template value<T>(); }
    void set(const T &value) const { appSettings().setValue(m_key, QVariant::fromValue(value)); }
    void reset() const { appSettings().remove(m_key); }
    const QString &key() const { return m_key; }
    const T &fallback() const { return m_fallback; }

private:
    QString m_key;
    T m_fallback;
};

/// Settings that come in a family, one per name: a key prefix such as "sponsorblock/votes/".
template<typename T>
class SettingFamily
{
public:
    SettingFamily(const char *prefix, T fallback)
        : m_prefix(QString::fromLatin1(prefix))
        , m_fallback(std::move(fallback))
    {
    }
    Setting<T> operator[](const QString &name) const { return at(name, m_fallback); }
    /// For families whose default depends on the member, such as each SponsorBlock category.
    Setting<T> at(const QString &name, T fallback) const { return Setting<T>((m_prefix + name).toLatin1().constData(), std::move(fallback)); }

private:
    QString m_prefix;
    T m_fallback;
};

/// Every setting GlassTube keeps, with its default. docs/settings.md explains them for users.
namespace Settings
{
namespace Player
{
inline const Setting<bool> autoplay {"player/autoplay", true}; // play what comes next when a video ends
inline const Setting<double> countdown {"player/countdown", 6.0}; // seconds the end screen waits before it does
inline const Setting<int> volume {"player/volume", 100}; // loudness, in percent
// the picture size a video starts in, as a short side (2160, 1440, 1080 ...); 0: the best there is. Choosing a
// quality in the player's menu sets it.
inline const Setting<int> quality {"player/quality", 1080};
// The video codec to pick when several are offered at the same size: "auto", "h264", "vp9" or "av1". Auto takes the
// newest (AV1) on x86 and the cheapest to decode (H.264) on ARM, which mostly has no hardware decoder under Linux.
// A larger picture always wins over the codec.
inline const Setting<QString> codec {"player/codec", QStringLiteral("auto")};
inline const Setting<bool> theater {"player/theater", false}; // the last watch page was in theater mode
inline const Setting<double> theaterShare {"player/theaterShare", -1.0}; // in theater mode, how much room the panels below got; -1: not chosen
inline const Setting<int> panelWidth {"player/panel", 400}; // width of the side panel beside the video
inline const Setting<int> ultraPanelWidth {"player/ultraPanel", 0}; // ultrawide windows: width of the side panels; 0: what the video leaves
inline const Setting<double> panelSplit {"player/panelSplit", 0.5}; // with two side panels, the share of the one next to the video
inline const Setting<int> infoHeight {"player/infoHeight", 0}; // room kept below the video for its information; 0: the usual
inline const Setting<bool> commentsOpen {"player/comments", false}; // the comments tab was open
inline const Setting<bool> chatOpen {"player/chat", true}; // the live chat tab was open
inline const Setting<bool> replayHeat {"player/heat", true}; // the "most replayed" line above the seek bar
/// What happens to a playing video when its page is left: "pip" floats it, "sound" keeps only the sound, "pause".
inline const Setting<QString> whenLeft {"player/leave", QStringLiteral("pip")};
inline const Setting<bool> timedComments {"comments/over", false}; // comments about a moment appear over the video
inline const Setting<bool> dislikes {"ryd/enabled", true}; // dislike counts from Return YouTube Dislike
inline const Setting<QSize> pipSize {"pip/size", QSize(480, 270)}; // size of the picture-in-picture window, in pixels
}

namespace Captions
{
inline const Setting<int> background {"captions/back", 0}; // how plain captions are backed: 0 glass, 1 box, 2 outline, 3 drawn as youtube.com draws them
inline const Setting<double> scale {"captions/scale", 1.0}; // caption size, times a size that follows the picture's height; 0.5 to 2.5
inline const Setting<bool> authoredStyle {"captions/authored", true}; // colors and places the video's own captions ask for
inline const Setting<bool> wordByWord {"captions/words", true}; // automatic captions appear as they are spoken
inline const Setting<bool> bold {"captions/bold", true}; // plain captions in bold
inline const Setting<QString> color {"captions/color", QStringLiteral("#ffffff")}; // text color of plain captions
inline const Setting<QPointF> place {"captions/place", QPointF(0.5, 0.94)}; // where they sit after being dragged, in parts of the picture
// The options youtube.com offers for captions; -1 means "as the video says".
inline const Setting<int> font {"captions/yt/font", 0}; // 0: as the video has it, else one of youtube.com's fonts, 1 to 7
inline const Setting<double> size {"captions/yt/size", 1.0}; // times youtube.com's size; 0.5 to 4
inline const Setting<QString> textColor {"captions/yt/ink", QString()}; // text color; empty: as the video says
inline const Setting<QString> backgroundColor {"captions/yt/back", QString()}; // background color; empty: as the video says
inline const Setting<QString> windowColor {"captions/yt/window", QString()}; // window color; empty: as the video says
inline const Setting<double> textOpacity {"captions/yt/inkAlpha", -1.0}; // text opacity, 0 to 1; -1: as the video says
inline const Setting<double> backgroundOpacity {"captions/yt/backAlpha", -1.0}; // background opacity, 0 to 1; -1: as the video says
inline const Setting<double> windowOpacity {"captions/yt/windowAlpha", -1.0}; // window opacity, 0 to 1; -1: as the video says
inline const Setting<int> edge {"captions/yt/edge", -1}; // -1: as the video says; 0 none, 1 hard shadow, 2 raised, 3 outline, 4 soft shadow
}

namespace CommentExport
{
/// "all", "first" (the first `count`) or "part" (`from` to `to`).
inline const Setting<QString> portion {"comments/portion", QStringLiteral("first")};
inline const Setting<int> count {"comments/count", 200}; // how many, when saving "first"
inline const Setting<int> from {"comments/from", 1}; // first comment, when saving "part"
inline const Setting<int> to {"comments/to", 100}; // last comment, when saving "part"
inline const Setting<bool> replies {"comments/replies", true}; // save replies too
inline const Setting<int> repliesEach {"comments/each", 0}; // 0: all replies of each comment
}

namespace Downloads
{
inline const Setting<bool> audioOnly {"download/audioOnly", false}; // download the sound only
inline const Setting<int> height {"download/height", 1080}; // 0: the best there is
inline const Setting<QString> container {"download/container", QStringLiteral("mp4")}; // "mp4", "mkv" or "webm"
inline const Setting<QString> audioFormat {"download/audio", QStringLiteral("m4a")}; // sound-only format: "m4a", "opus", "mp3", "flac" or "wav"
inline const Setting<bool> embedSubtitles {"download/embedSubs", true}; // subtitles inside the file
inline const Setting<bool> metadata {"download/metadata", true}; // title, channel, description and chapters written into the file
inline const Setting<bool> thumbnailCover {"download/thumbnail", true}; // the video's picture as the file's cover
inline const Setting<bool> thumbnailFile {"download/thumbnailFile", false}; // the picture as a .jpg beside the file
inline const Setting<bool> removeSponsors {"download/sponsors", false}; // cut out the parts SponsorBlock marks as sponsor or self-promotion
/// Empty until chosen; see downloadFolder().
inline const Setting<QString> folder {"download/folder", QString()};
inline const Setting<int> atOnce {"downloads/atOnce", 2}; // downloads that run at the same time
inline const Setting<qlonglong> speedLimit {"downloads/limit", 0}; // bytes per second; 0: none
/// Where downloads go: the chosen folder, else the Videos folder, else home.
QString downloadFolder();
}

namespace Look
{
inline const Setting<int> glass {"look/glass", 50}; // how much of the desktop shows through, in percent
inline const Setting<double> cardScale {"look/cards", 1.0}; // size of video cards, 0.5 to 2.2
inline const Setting<bool> animations {"look/animations", true}; // off: nothing moves, everything goes straight to where it ends
inline const Setting<bool> smoothScrolling {"look/smoothScrolling", true}; // a wheel step glides; off: it jumps, as in most KDE apps
inline const Setting<bool> previews {"look/previews", true}; // silent previews when resting on a card
inline const Setting<bool> cardMenu {"look/cardMenu", true}; // the arrow with transcript, comments and download on cards
inline const Setting<bool> restoreTabs {"look/restore", true}; // open the tabs that were open when GlassTube was last closed
/// Per window width class ("mini", "compact", "medium", "wide", "ultra"): how the sidebar was left, as
/// Shell::Side: 0 hidden, 1 icons, 2 full, 3 drawer.
inline const SettingFamily<int> sidebar {"sidebar/", 0};
/// Per page with a list beside its content: where the divider between them was dragged to.
inline const SettingFamily<QByteArray> split {"split/", QByteArray()};
/// Per popped-out panel ("comments", "transcript" ...): the size its window was left at.
inline const SettingFamily<QSize> panelWindow {"panelWindow/", QSize()};
}

namespace Home
{
inline const Setting<bool> continueWatching {"home/continue", true}; // the "Continue watching" row on Home
inline const Setting<bool> shortsRow {"home/shorts", true}; // the Shorts row on Home
inline const Setting<bool> picks {"home/picks", true}; // picks from what was watched here
inline const Setting<bool> somethingDifferent {"home/different", true}; // the "Something different" row on Home
}

namespace Notes
{
inline const Setting<int> lastColor {"notes/color", 0}; // a new note starts in the color of the last one
inline const Setting<bool> pauseWhileWriting {"notes/pause", true}; // pause the video while a note is written
}

namespace Notify
{
inline const Setting<bool> enabled {"notify/on", false}; // notifications about subscriptions at all
inline const Setting<bool> videos {"notify/videos", true}; // new videos
inline const Setting<bool> live {"notify/live", true}; // live streams
inline const Setting<bool> premieres {"notify/premieres", false}; // premieres
inline const Setting<bool> shorts {"notify/shorts", false}; // new Shorts
inline const Setting<bool> bell {"notify/bell", true}; // everything else in YouTube's bell, such as replies
inline const Setting<int> minutes {"notify/minutes", 10}; // how often to look, in minutes; 5 to 240
inline const Setting<bool> quietHours {"notify/quiet", false}; // no notifications between quietFrom and quietTo
inline const Setting<QString> quietFrom {"notify/quietFrom", QStringLiteral("23:00")}; // "HH:mm"
inline const Setting<QString> quietTo {"notify/quietTo", QStringLiteral("07:00")}; // "HH:mm"
inline const Setting<QStringList> mutedChannels {"notify/muted", QStringList()}; // names of channels never announced
}

namespace Screenshots
{
inline const Setting<QString> folder {"screenshot/folder", QString()}; // empty: Pictures/GlassTube
inline const Setting<bool> best {"screenshot/best", true}; // then fetch the same moment in the best quality there is
}

namespace Shorts
{
inline const Setting<bool> advance {"shorts/advance", false}; // go to the next Short at the end
inline const Setting<bool> ahead {"shorts/ahead", true}; // load the first Shorts before they are opened
inline const Setting<QString> source {"shorts/source", QString()}; // "subscriptions" or the recommended feed
inline const Setting<bool> comments {"shorts/comments", true}; // comments beside the Short, where the window has room
inline const Setting<int> commentsWidth {"shorts/commentsWidth", 0}; // their width, once dragged; 0: the usual
}

namespace Access
{
// YouTube cookies for yt-dlp, for when YouTube asks to "confirm you're not a bot": empty: none;
// "browser:SPEC" (yt-dlp's --cookies-from-browser, such as "firefox" or "chromium:/path/to/profile"); "file:PATH" (a cookies.txt)
inline const Setting<QString> cookies {"youtube/cookies", QString()};
}

namespace SponsorBlock
{
inline const Setting<bool> enabled {"sponsorblock/enabled", true}; // skip, mark or ask about parts from SponsorBlock
/// Per category ("sponsorblock/sponsor", ...): what to do with its parts, as SponsorBlock::Action: 0 off, 1 mark,
/// 2 ask, 3 skip. Each category has its own default.
inline const SettingFamily<int> actions {"sponsorblock/", 0};
/// The private id this computer submits with; made once.
inline const Setting<QString> userId {"sponsorblock/userID", QString()};
inline const Setting<QString> name {"sponsorblock/name", QString()}; // the public name shown on SponsorBlock's leaderboard; empty: none
inline const Setting<QString> lastCategory {"sponsorblock/lastCategory", QStringLiteral("sponsor")}; // the kind of part chosen last when marking one
inline const Setting<bool> understood {"sponsorblock/understood", false}; // the note before the first submission was read
inline const Setting<QStringList> submitted {"sponsorblock/mine", QStringList()}; // ids of the parts sent from here
inline const SettingFamily<int> votes {"sponsorblock/votes/", 0}; // per part: 1 up, -1 down
}

namespace Transcripts
{
inline const Setting<bool> keepAutomatically {"transcripts/automatic", false}; // keep the transcript of every video watched
inline const Setting<QString> language {"transcripts/language", QString()}; // language of transcripts fetched without opening the video; empty: the video's own
}
}
