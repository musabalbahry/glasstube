// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "youtube/YouTube.h"

#include "captions/TimedText.h"
#include "model/Duration.h"
#include "net/Network.h"
#include "settings/Settings.h"
#include "youtube/Engine.h"
#include "youtube/StreamResolver.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmapCache>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextDocumentFragment>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>
#include <memory>
using namespace Qt::StringLiterals;

bool YouTube::isReal(const QString &id)
{
    static const QRegularExpression re(u"^[A-Za-z0-9_-]{11}$"_s);
    return re.match(id).hasMatch();
}

QString YouTube::parseLink(const QString &text)
{
    const QString t = text.trimmed();
    static const QRegularExpression re(
        uR"((?:youtu\.be/|youtube(?:-nocookie)?\.com/(?:watch\?(?:[^#\s]*&)?v=|embed/|shorts/|live/|v/))([A-Za-z0-9_-]{11})(?![A-Za-z0-9_-]))"_s);
    return re.match(t).captured(1);
}

QString YouTube::url(const QString &id)
{
    return u"https://www.youtube.com/watch?v="_s + id;
}

QString YouTube::program()
{
    static const QString p = QStandardPaths::findExecutable(u"yt-dlp"_s);
    return p;
}

QStringList YouTube::commonArguments()
{
    // yt-dlp's challenge solver fails on the "main" player script of late 2026; "tv" is its default from 2026.11.23 on
    QStringList a {u"--extractor-args"_s, u"youtube:player_js_variant=tv"_s};
    const QString c = Settings::Access::cookies.get();
    if (c.startsWith("browser:"_L1) && c.size() > 8)
        a << u"--cookies-from-browser"_s << c.mid(8);
    else if (c.startsWith("file:"_L1) && QFileInfo(c.mid(5)).isFile())
        a << u"--cookies"_s << c.mid(5);
    return a;
}

QList<QPair<QString, QString>> YouTube::cookieBrowsers()
{
    const QString home = QDir::homePath(), config = home + u"/.config/"_s;
    // name, yt-dlp browser, where its profiles live (yt-dlp finds the default profile of the ones it knows)
    const struct
    {
        const char *name, *spec;
        QString dir;
        bool byPath;
    } known[] = {
        {"Firefox", "firefox", home + u"/.mozilla/firefox"_s, false},
        {"Google Chrome", "chrome", config + u"google-chrome/Default"_s, false},
        {"Chromium", "chromium", config + u"chromium/Default"_s, false},
        {"Brave", "brave", config + u"BraveSoftware/Brave-Browser/Default"_s, false},
        {"Vivaldi", "vivaldi", config + u"vivaldi/Default"_s, false},
        {"Microsoft Edge", "edge", config + u"microsoft-edge/Default"_s, false},
        {"Opera", "opera", config + u"opera"_s, false},
        {"Helium", "chromium", config + u"net.imput.helium/Default"_s, true}, // Chromium-based, read by its profile path
    };
    QList<QPair<QString, QString>> r;
    for (const auto &b : known)
        if (QFileInfo(b.dir).isDir())
            r.append({QString::fromLatin1(b.name), b.byPath ? QString::fromLatin1(b.spec) + ':'_L1 + b.dir : QString::fromLatin1(b.spec)});
    return r;
}

QString YouTube::shortCount(qint64 n)
{
    const auto f
        = [](double v, const char *s) { return QString::number(v, 'f', v < 10 ? 1 : 0).replace(QRegularExpression(u"\\.0$"_s), QString()) + QLatin1String(s); };
    return n < 1000 ? QString::number(n) : n < 1000000 ? f(n / 1e3, "K") : n < 1000000000 ? f(n / 1e6, "M") : f(n / 1e9, "B");
}

/// Runs yt-dlp; an option list never comes from page content, only our own arguments and a checked id.
void YouTube::run(const QStringList &args, QObject *owner, std::function<void(QByteArray out, QString error)> done)
{
    if (YouTube::program().isEmpty()) {
        QTimer::singleShot(0, owner, [done] { done({}, QObject::tr("yt-dlp is not installed.")); });
        return;
    }
    // Not a child of `owner`: a QProcess emits finished() while being destroyed, and the
    // callback would then run on an owner that is already half gone.
    auto *p = new QProcess(qApp);
    const auto stop = [p] {
        p->disconnect();
        QObject::connect(p, &QProcess::finished, p, &QObject::deleteLater);
        p->kill();
        if (p->state() == QProcess::NotRunning)
            p->deleteLater();
    };
    QObject::connect(owner, &QObject::destroyed, p, stop);
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, p, [p, stop] {
        stop();
        p->waitForFinished(500);
    });
    QObject::connect(p, &QProcess::errorOccurred, owner, [p, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) // finished() follows every other error
            return;
        p->deleteLater();
        done({}, QObject::tr("yt-dlp could not be started."));
    });
    QObject::connect(p, &QProcess::finished, owner, [p, done](int code, QProcess::ExitStatus status) {
        p->deleteLater(); // first: the callback may close its owner
        QString err;
        const auto lines = QString::fromUtf8(p->readAllStandardError()).split('\n'_L1);
        for (const QString &l : lines)
            if (l.startsWith("ERROR"_L1))
                err = l.mid(l.indexOf(':'_L1, 6) + 1).trimmed();
        const bool ok = code == 0 && status == QProcess::NormalExit;
        if (!ok && err.isEmpty())
            err = QObject::tr("yt-dlp stopped with code %1.").arg(code);
        done(p->readAllStandardOutput(), ok ? QString() : err);
    });
    p->start(YouTube::program(), commonArguments() + args);
}

/// yt-dlp's answer to a bot check names its own command-line options; say what to do in GlassTube instead.
static QString explain(const QString &error)
{
    if (!error.contains("confirm you"_L1) || !error.contains("not a bot"_L1))
        return error;
    return Settings::Access::cookies.get().isEmpty()
        ? QObject::tr("YouTube wants this computer to sign in to confirm it is not a bot. In Settings, YouTube Cookies, choose a browser where you are "
                      "signed in to YouTube, then open the video again.")
        : QObject::tr("YouTube still wants a sign-in to confirm this is not a bot. The cookies chosen in Settings, YouTube Cookies, did not help: sign "
                      "in to YouTube in that browser again, or choose another one.");
}

void YouTube::info(const QString &id, QObject *owner, std::function<void(VideoInfo, QString)> done)
{
    StreamResolver::self().get(id, owner, [id, done](const QJsonObject &o, const QString &error) {
        VideoInfo i;
        i.video.id = id;
        done(error.isEmpty() ? parseInfo(id, o) : i, explain(error));
    });
}

namespace
{
void readDetails(VideoInfo &i, const QString &id, const QJsonObject &o)
{
    i.video.id = id;
    i.video.title = o["title"_L1].toString();
    i.video.channel = o["channel"_L1].toString(o["uploader"_L1].toString());
    i.video.seconds = int(o["duration"_L1].toDouble());
    i.video.live = o["is_live"_L1].toBool();
    i.video.views = QObject::tr("%1 views").arg(YouTube::shortCount(qint64(o["view_count"_L1].toDouble())));
    const QDate d = QDate::fromString(o["upload_date"_L1].toString(), u"yyyyMMdd"_s);
    i.video.age = d.isValid() ? QLocale().toString(d, QLocale::ShortFormat) : QString();
    i.description = o["description"_L1].toString();
    if (const double s = o["channel_follower_count"_L1].toDouble(-1); s >= 0)
        i.subscribers = QObject::tr("%1 subscribers").arg(YouTube::shortCount(qint64(s)));
    i.likes = qint64(o["like_count"_L1].toDouble(-1));
}

/// How often each part is replayed, and the chapters.
void readMoments(VideoInfo &i, const QJsonObject &o)
{
    for (const auto &x : o["heatmap"_L1].toArray()) {
        const QJsonObject p = x.toObject();
        i.heat << qMakePair((p["start_time"_L1].toDouble() + p["end_time"_L1].toDouble()) / 2, qBound(0.0, p["value"_L1].toDouble(), 1.0));
    }
    const auto chapters = o["chapters"_L1].toArray();
    for (const auto &c : chapters)
        i.chapters << Chapter {c.toObject()["start_time"_L1].toDouble(), c.toObject()["title"_L1].toString()};
}

/// The heights offered, the codecs, and roughly how large a download of each height is, sound included.
void readFormats(VideoInfo &i, const QJsonObject &o)
{
    QMap<int, qint64> video;
    qint64 audio = 0;
    const auto formats = o["formats"_L1].toArray();
    for (const auto &fv : formats) {
        const QJsonObject f = fv.toObject();
        const QString vc = f["vcodec"_L1].toString(), ac = f["acodec"_L1].toString();
        qint64 size = qint64(f["filesize"_L1].toDouble(f["filesize_approx"_L1].toDouble()));
        // A Short is 1080 wide and 1920 tall; people call that 1080p.
        const int w = f["width"_L1].toInt(), tall = f["height"_L1].toInt(), h = w > 0 && tall > w ? w : tall;
        if (vc != "none"_L1 && !vc.isEmpty() && h >= 144) {
            if (!i.heights.contains(h))
                i.heights << h;
            i.fps[h] = qMax(i.fps.value(h), qRound(f["fps"_L1].toDouble()));
            if (f.contains("dynamic_range"_L1) && f["dynamic_range"_L1].toString() != "SDR"_L1 && !i.hdrHeights.contains(h))
                i.hdrHeights << h;
            video[h] = qMax(video[h], size);
            const QString codec = vc.startsWith("av01"_L1) ? u"AV1"_s : vc.startsWith("vp"_L1) ? u"VP9"_s : vc.startsWith("avc"_L1) ? u"H.264"_s : QString();
            if (!codec.isEmpty() && !i.codecs.contains(codec))
                i.codecs << codec;
        } else if (ac != "none"_L1 && vc == "none"_L1) {
            audio = qMax(audio, size);
        }
    }
    std::sort(i.heights.begin(), i.heights.end(), std::greater<>());
    for (auto it = video.cbegin(); it != video.cend(); ++it)
        if (it.value() > 0)
            i.sizes[it.key()] = it.value() + audio;
}

void readSubtitles(VideoInfo &i, const QJsonObject &o)
{
    const auto names = [&](const QJsonObject &subs, bool automatic) {
        for (auto it = subs.begin(); it != subs.end(); ++it) {
            if (it.key() == "live_chat"_L1)
                continue;
            // Automatic captions list a translation into every language; keep the spoken one, plus the user's languages.
            const QString base = it.key().section('-'_L1, 0, 0);
            if (automatic && !it.key().endsWith("-orig"_L1) && base != "en"_L1 && base != "ar"_L1 && base != QLocale().name().left(2))
                continue;
            const QString name = it.value().toArray().first().toObject()["name"_L1].toString(it.key());
            i.subtitles.insert(it.key() + (automatic ? u"·auto"_s : QString()), automatic ? QObject::tr("%1 (automatic)").arg(name) : name);
        }
    };
    names(o["automatic_captions"_L1].toObject(), true);
    names(o["subtitles"_L1].toObject(), false);
}
}

VideoInfo YouTube::parseInfo(const QString &id, const QJsonObject &o)
{
    VideoInfo i;
    readDetails(i, id, o);
    readMoments(i, o);
    readFormats(i, o);
    readSubtitles(i, o);
    return i;
}

static void captionsByProgram(const QString &id, const QString &code, bool automatic, QObject *owner, std::function<void(QByteArray, QString)> done)
{
    using namespace YouTube;
    auto dir = std::make_shared<QTemporaryDir>();
    run({u"--skip-download"_s, automatic ? u"--write-auto-subs"_s : u"--write-subs"_s, u"--sub-langs"_s, QRegularExpression::escape(code), u"--sub-format"_s,
         u"srv3/vtt/best"_s, u"--no-warnings"_s, u"--no-playlist"_s, u"-o"_s, u"sub.%(ext)s"_s, u"-P"_s, dir->path(), u"--"_s, url(id)},
        owner, [dir, done](const QByteArray &, const QString &error) {
            const auto files = QDir(dir->path()).entryList({u"*.srv3"_s, u"*.vtt"_s});
            QFile f(files.isEmpty() ? QString() : dir->filePath(files.first()));
            if (!files.isEmpty() && f.open(QIODevice::ReadOnly))
                done(f.readAll(), {});
            else
                done({}, error.isEmpty() ? QObject::tr("No captions in that language.") : error);
        });
}

void YouTube::captions(const QString &id, const QString &language, QObject *owner, std::function<void(QByteArray, QString)> done)
{
    const QString to = language.section('>'_L1, 1), from = language.section('>'_L1, 0, 0);
    const bool automatic = from.endsWith(u"·auto"_s);
    const QString code = automatic ? from.chopped(5) : from;
    StreamResolver::self().get(id, owner, [id, code, to, automatic, owner, done](const QJsonObject &o, const QString &) {
        const QString address = o[automatic ? "automatic_captions"_L1 : "subtitles"_L1].toObject()[code].toArray().first().toObject()["url"_L1].toString();
        QUrl u(address);
        if (u.host() != "www.youtube.com"_L1 && !u.host().endsWith(".googlevideo.com"_L1)) {
            captionsByProgram(id, code, automatic, owner, done);
            return;
        }
        QUrlQuery q(u);
        q.removeAllQueryItems(u"fmt"_s);
        q.addQueryItem(u"fmt"_s, u"srv3"_s);
        if (!to.isEmpty()) {
            q.removeAllQueryItems(u"tlang"_s);
            q.addQueryItem(u"tlang"_s, to);
        }
        u.setQuery(q);
        auto *r = Network::shared()->get(Network::request(u));
        QObject::connect(r, &QNetworkReply::finished, owner, [r, id, code, to, automatic, owner, done] {
            r->deleteLater();
            const QByteArray data = r->readAll();
            if (r->error() == QNetworkReply::NoError && (data.contains("<timedtext") || data.startsWith("WEBVTT")))
                done(data, {});
            else if (!to.isEmpty())
                done({}, QObject::tr("YouTube did not translate the captions (too many requests, or not offered)."));
            else
                captionsByProgram(id, code, automatic, owner, done); // refused: let yt-dlp try its ways
        });
    });
}

QList<Cue> YouTube::parseCaptions(const QByteArray &data)
{
    return data.contains("<timedtext") ? TimedText::parse(data).cues() : parseVtt(QString::fromUtf8(data));
}

void YouTube::transcript(const QString &id, const QString &language, QObject *owner, std::function<void(QList<Cue>, QString)> done)
{
    if (!isReal(id)) {
        QTimer::singleShot(0, owner, [done] {
            const QStringList lines {u"Welcome back to the bench."_s, u"Today we take apart something that was never meant to open."_s,
                                     u"You can see the first pin here."_s, u"It wants to turn the other way."_s, u"And there it goes."_s};
            QList<Cue> cues;
            for (int i = 0; i < 24; ++i)
                cues << Cue {i * 5.0, i * 5.0 + 4, lines[i % lines.size()]};
            done(cues, {});
        });
        return;
    }
    captions(id, language, owner, [done](const QByteArray &data, const QString &error) {
        const auto cues = error.isEmpty() ? parseCaptions(data) : QList<Cue>();
        done(cues, cues.isEmpty() && error.isEmpty() ? QObject::tr("No transcript in that language.") : error);
    });
}

// Ported from ytsubs.py: drops the rolling duplicates YouTube's automatic captions repeat from cue to cue.
QList<Cue> YouTube::parseVtt(const QString &text)
{
    static const QRegularExpression timing(uR"(^(?:(\d+):)?(\d{2}):(\d{2})\.(\d{3})\s+-->\s+(?:(\d+):)?(\d{2}):(\d{2})\.(\d{3}))"_s);
    static const QRegularExpression stamp(uR"(<(\d{2}):(\d{2}):(\d{2})\.(\d{3})>)"_s);
    static const QRegularExpression tag(u"<[^>]+>"_s), gap(u"\\n\\s*\\n"_s);
    QList<Cue> out;
    QString last;
    const auto blocks = QString(text).remove('\r'_L1).split(gap);
    for (const QString &block : blocks) {
        const auto lines = block.trimmed().split('\n'_L1);
        for (int i = 0; i < lines.size(); ++i) {
            const auto m = timing.match(lines[i]);
            if (!m.hasMatch())
                continue;
            const auto at = [&](int g) {
                return m.captured(g).toInt() * 3600 + m.captured(g + 1).toInt() * 60 + m.captured(g + 2).toInt() + m.captured(g + 3).toInt() / 1000.0;
            };
            QStringList fresh;
            QList<QPair<double, QString>> words;
            for (int k = i + 1; k < lines.size(); ++k) {
                QString clean = QString(lines[k]).remove(tag);
                clean = QTextDocumentFragment::fromHtml(clean).toPlainText().trimmed();
                if (!clean.isEmpty() && clean != last) {
                    if (lines[k].contains(stamp)) { // "I<00:00:01.200><c> know</c>"
                        double when = at(1);
                        qsizetype from = 0;
                        const auto add = [&](const QString &piece) {
                            const QString w = QTextDocumentFragment::fromHtml(QString(piece).remove(tag)).toPlainText().trimmed();
                            const auto each = w.split(' '_L1, Qt::SkipEmptyParts);
                            for (const QString &one : each)
                                words << qMakePair(when, one);
                        };
                        for (auto it = stamp.globalMatch(lines[k]); it.hasNext();) {
                            const auto s = it.next();
                            add(lines[k].mid(from, s.capturedStart() - from));
                            when = s.captured(1).toInt() * 3600 + s.captured(2).toInt() * 60 + s.captured(3).toInt() + s.captured(4).toInt() / 1000.0;
                            from = s.capturedEnd();
                        }
                        add(lines[k].mid(from));
                    }
                    fresh << clean;
                    last = clean;
                }
            }
            if (!fresh.isEmpty())
                out << Cue {at(1), at(5), fresh.join(words.isEmpty() ? '\n'_L1 : ' '_L1), words};
            break;
        }
    }
    return out;
}

QString YouTube::bestSubtitles(const QMap<QString, QString> &subtitles)
{
    const QString mine = QLocale().name().left(2);
    QString best;
    int bestRank = -1;
    for (auto it = subtitles.cbegin(); it != subtitles.cend(); ++it) {
        const bool automatic = it.key().endsWith(u"·auto"_s);
        const QString lang = it.key().section('-'_L1, 0, 0).remove(u"·auto"_s);
        const int rank = (lang == mine ? 6 : lang == "en"_L1 ? 4 : 1) + (automatic ? (it.key().contains("-orig"_L1) ? 1 : 0) : 2);
        if (rank > bestRank) {
            bestRank = rank;
            best = it.key();
        }
    }
    return best;
}

QString YouTube::bestTranscript(const QMap<QString, QString> &subtitles, const QString &wanted, QString *name)
{
    QString best;
    int bestRank = -1;
    for (auto it = subtitles.cbegin(); it != subtitles.cend(); ++it) {
        const bool automatic = it.key().endsWith(u"·auto"_s), spoken = it.key().contains("-orig"_L1);
        const QString lang = it.key().section('-'_L1, 0, 0).remove(u"·auto"_s);
        int rank;
        if (wanted.isEmpty()) // a written one in English, then in the spoken language, over translations
            rank = lang == "en"_L1 && !automatic ? 4 : !automatic ? 3 : spoken ? 2 : lang == "en"_L1 ? 1 : 0;
        else // that language if offered; otherwise what it is best translated from
            rank = (lang == wanted ? 10 : 0) + (!automatic ? 3 : spoken ? 2 : 1);
        if (rank > bestRank) {
            bestRank = rank;
            best = it.key();
        }
    }
    if (name)
        *name = subtitles.value(best);
    if (!wanted.isEmpty() && !best.isEmpty() && bestRank < 10) {
        if (name)
            *name = QObject::tr("%1 (translated from %2)").arg(QLocale(wanted).nativeLanguageName(), subtitles.value(best));
        best += '>'_L1 + wanted;
    }
    return best;
}

QString YouTube::render(const QList<Cue> &cues, TranscriptFormat f)
{
    const auto stamp = [](double s, QChar sep) {
        const qint64 ms = qRound64(s * 1000);
        return u"%1:%2:%3%4%5"_s.arg(ms / 3600000, 2, 10, '0'_L1)
            .arg(ms / 60000 % 60, 2, 10, '0'_L1)
            .arg(ms / 1000 % 60, 2, 10, '0'_L1)
            .arg(sep)
            .arg(ms % 1000, 3, 10, '0'_L1);
    };
    QString out = f == Vtt ? u"WEBVTT\n\n"_s : QString();
    double previous = -1;
    for (int i = 0; i < cues.size(); ++i) {
        const Cue &c = cues[i];
        switch (f) {
        case Srt:
            out += u"%1\n%2 --> %3\n%4\n\n"_s.arg(i + 1).arg(stamp(c.start, ','_L1), stamp(c.end, ','_L1), c.text);
            break;
        case Vtt:
            out += u"%1 --> %2\n%3\n\n"_s.arg(stamp(c.start, '.'_L1), stamp(c.end, '.'_L1), c.text);
            break;
        case Timestamps:
            out += u"[%1] %2\n"_s.arg(Duration::clock(c.start), QString(c.text).replace('\n'_L1, ' '_L1));
            break;
        case Plain: // paragraphs, broken at long pauses
            if (!out.isEmpty())
                out += previous >= 0 && c.start - previous > 2.5 ? u"\n\n"_s : u" "_s;
            out += QString(c.text).replace('\n'_L1, ' '_L1);
            previous = c.end;
            break;
        }
    }
    return out.trimmed() + '\n'_L1;
}

void YouTube::dislikes(const QString &id, QObject *owner, std::function<void(qint64, qint64)> done)
{
    QUrl u(u"https://returnyoutubedislikeapi.com/votes"_s);
    u.setQuery(u"videoId="_s + id);
    auto *r = Network::shared()->get(Network::request(u));
    QObject::connect(r, &QNetworkReply::finished, owner, [r, done] {
        r->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
        if (r->error() == QNetworkReply::NoError && o.contains("dislikes"_L1))
            done(qint64(o["likes"_L1].toDouble()), qint64(o["dislikes"_L1].toDouble()));
    });
}

VideoInfo YouTube::sample(const Video &v)
{
    VideoInfo i;
    i.video = v;
    i.description = QObject::tr("Sample description. Paste a YouTube link in the search box to play a real video.");
    i.subscribers = QObject::tr("%1 subscribers").arg(u"1.2M"_s);
    i.likes = (1 + qMax(1, v.seconds) % 90) * 1000;
    i.dislikes = i.likes / 23;
    if (!v.live)
        i.chapters = Sample::chapters();
    for (int k = 0; k < 100 && !v.live; ++k) // sample: two hills
        i.heat << qMakePair(
            (k + 0.5) / 100 * 120,
            qBound(0.0, std::exp(-std::pow((k - 30) / 7.0, 2)) + 0.6 * std::exp(-std::pow((k - 72) / 10.0, 2)) + 0.08 * ((k * 37) % 7) / 7.0, 1.0));
    i.heights = {2160, 1440, 1080, 720, 480, 360};
    i.codecs = {u"AV1"_s, u"VP9"_s, u"H.264"_s};
    i.sizes = {{2160, 1600000000}, {1440, 800000000}, {1080, 380000000}, {720, 190000000}, {480, 95000000}, {360, 60000000}};
    i.subtitles = {{u"en"_s, u"English"_s}, {u"ar·auto"_s, u"Arabic (automatic)"_s}};
    return i;
}
