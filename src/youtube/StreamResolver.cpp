// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "youtube/StreamResolver.h"
#include "desktop/Files.h"

#include "media/MediaCache.h"
#include "youtube/YouTube.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
using namespace Qt::StringLiterals;

static qint64 now()
{
    return QDateTime::currentMSecsSinceEpoch();
}

StreamResolver &StreamResolver::self()
{
    static auto *r = new StreamResolver;
    return *r;
}

StreamResolver::StreamResolver()
    : QObject(qApp)
{
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        m_quitting = true;
        if (m_proc) {
            m_proc->disconnect();
            m_proc->kill();
            m_proc->waitForFinished(500);
        }
    });
}

bool StreamResolver::has(const QString &id) const
{
    const auto it = m_known.constFind(id);
    return it != m_known.cend() && it->until > now();
}

void StreamResolver::forget(const QString &id)
{
    m_known.remove(id);
    MediaCache::self().forget(id);
}

void StreamResolver::start()
{
    if (m_proc || !m_usable)
        return;
    const QString python = QStandardPaths::findExecutable(u"python3"_s), ytdlp = YouTube::program();
    if (python.isEmpty() || ytdlp.isEmpty()) {
        m_usable = false;
        return;
    }
    m_proc = new QProcess(this);
    connect(m_proc, &QProcess::readyReadStandardOutput, this, &StreamResolver::read);
    connect(m_proc, &QProcess::readyReadStandardError, m_proc, [p = m_proc] { p->readAllStandardError(); });
    connect(m_proc, &QProcess::finished, this, [this](int code) {
        m_proc->deleteLater();
        m_proc = nullptr;
        if (m_quitting)
            return;
        if (code == 3 || ++m_failures > 3)
            m_usable = false; // this yt-dlp cannot be loaded; use it as a program
        m_asked.clear();
        const auto lost = m_waiting.keys();
        for (const QString &id : lost)
            m_usable ? ask(id, true) : runOnce(id);
    });
    m_proc->start(python, QStringList {u"-I"_s, Files::worker(), ytdlp} + YouTube::commonArguments());
}

void StreamResolver::restart()
{
    m_usable = true;
    m_failures = 0;
    m_holdUntil = 0;
    if (!m_proc)
        return;
    m_proc->closeWriteChannel(); // finished() asks again for what was waiting
    m_proc->kill();
}

void StreamResolver::ask(const QString &id, bool urgent)
{
    start();
    if (!m_usable) {
        runOnce(id);
        return;
    }
    const int n = m_next++;
    m_asked.insert(n, id);
    if (!m_urgent.contains(id))
        ++m_lookups[id]; // asking again only moves it to the front
    m_urgent[id] = urgent;
    m_proc->write(QJsonDocument(QJsonObject {{u"id"_s, n}, {u"video"_s, id}, {u"urgent"_s, urgent}}).toJson(QJsonDocument::Compact) + '\n');
}

void StreamResolver::runOnce(const QString &id)
{
    YouTube::run({u"-J"_s, u"--no-warnings"_s, u"--no-playlist"_s, u"--"_s, YouTube::url(id)}, this,
                 [this, id](const QByteArray &out, const QString &error) { answer(id, QJsonDocument::fromJson(out).object(), error); });
}

void StreamResolver::get(const QString &id, QObject *owner, Done done)
{
    if (has(id)) {
        QTimer::singleShot(0, owner, [this, id, done] { // may have been dropped since
            done(m_known.value(id).info, {});
        });
        return;
    }
    const bool running = m_waiting.contains(id);
    m_waiting[id] << Waiting {owner, std::move(done)};
    if (!running || !m_urgent.value(id)) // a prefetch still waiting in line moves to the front
        ask(id, true);
}

void StreamResolver::warmUp()
{
    start();
    if (m_proc)
        m_proc->write("{\"warm\":1}\n");
}

void StreamResolver::prefetch(const QString &id, bool shorts)
{
    if (!YouTube::isReal(id) || has(id) || m_waiting.contains(id) || now() < m_holdUntil || !m_usable)
        return;
    auto &recent = shorts ? m_recentShorts : m_recent; // one is gone through much faster than the other
    while (!recent.isEmpty() && recent.first() < now() - 60000)
        recent.removeFirst();
    if (recent.size() >= (shorts ? 30 : 18))
        return;
    recent << now();
    m_waiting[id]; // in flight, nobody waiting yet
    ask(id, false);
}

void StreamResolver::read()
{
    while (m_proc && m_proc->canReadLine()) {
        const QJsonObject o = QJsonDocument::fromJson(m_proc->readLine()).object();
        if (o.contains("ready"_L1)) {
            m_failures = 0;
            continue;
        }
        if (!o.contains("id"_L1))
            continue;
        const QString id = m_asked.take(o["id"_L1].toInt());
        if (!id.isEmpty())
            answer(id, o["result"_L1].toObject(), o["error"_L1].toString());
    }
}

void StreamResolver::answer(const QString &id, const QJsonObject &info, const QString &error)
{
    static const QRegularExpression blocked(u"not a bot|429|Too Many Requests"_s, QRegularExpression::CaseInsensitiveOption);
    if (error.contains(blocked))
        m_holdUntil = now() + 15 * 60 * 1000; // stop working ahead for a while
    if (error.isEmpty() && !info.isEmpty()) {
        qint64 until = now() + 3 * 3600 * 1000;
        const auto formats = info["formats"_L1].toArray();
        for (const auto &f : formats) { // addresses carry their own expiry
            const qint64 e = QUrlQuery(QUrl(f.toObject()["url"_L1].toString())).queryItemValue(u"expire"_s).toLongLong() * 1000;
            if (e > 0)
                until = qMin(until, e - 10 * 60 * 1000);
        }
        if (info["is_live"_L1].toBool())
            until = now() + 60 * 1000;
        if (m_known.size() > 200) {
            QString oldest;
            for (auto it = m_known.cbegin(); it != m_known.cend(); ++it)
                if (oldest.isEmpty() || it->until < m_known[oldest].until)
                    oldest = it.key();
            m_known.remove(oldest);
        }
        m_known[id] = {info, until};
    }
    const auto waiting = m_waiting.take(id);
    m_urgent.remove(id);
    for (const Waiting &w : waiting)
        if (w.owner)
            w.done(info, error.isEmpty() && info.isEmpty() ? tr("No answer from yt-dlp.") : error);
}

QString StreamResolver::userAgent(const QJsonObject &info)
{
    const auto formats = info["formats"_L1].toArray();
    for (const auto &f : formats)
        if (const QString ua = f.toObject()["http_headers"_L1].toObject()["User-Agent"_L1].toString(); !ua.isEmpty())
            return ua;
    return {};
}

namespace
{
/// The best format of each kind among those that can be fetched over https.
struct Chosen
{
    QJsonObject video, audio, both; // picture only, sound only, picture with sound
    double bestVideo = -1, bestAudio = -1, bestBoth = -1;
};

/// A short side of 1080 is "1080p", also for a Short, which is 1080 wide and 1920 tall.
int shortSide(const QJsonObject &f)
{
    const int w = f["width"_L1].toInt(), h = f["height"_L1].toInt();
    return w > 0 && h > 0 ? qMin(w, h) : h;
}

/// yt-dlp marks a format's dynamic range: "SDR", "HDR10", "HLG", ... Formats without the mark are SDR.
bool isHdr(const QJsonObject &f)
{
    return f.contains("dynamic_range"_L1) && f["dynamic_range"_L1].toString() != "SDR"_L1;
}

/// Larger first, then smoother, then the newer codec. YouTube has an SDR and an HDR version of every size of an HDR
/// video: the SDR one wins (HDR shows washed out when it is mapped down), unless `preferHdr` says that the picture will
/// be shown as HDR; then the HDR one does. Either way the size counts for more: 4e3 and 5e3 are less than one step
/// of size (1e4), so a larger SDR picture is never given up for a smaller HDR one.
double videoScore(const QJsonObject &f, bool preferHdr)
{
    const QString vc = f["vcodec"_L1].toString();
    const bool hdr = isHdr(f);
    const double codec = vc.startsWith("av01"_L1) ? 3 : vc.startsWith("vp"_L1) ? 2 : 1;
    return shortSide(f) * 1e4 + f["fps"_L1].toDouble() * 10 + codec + (hdr ? (preferHdr ? 4e3 : -5e3) : 0) + f["tbr"_L1].toDouble() * 1e-6;
}

/// The video's own language first; dynamic range compression ("DRC") last, since it flattens the sound.
double audioScore(const QJsonObject &f)
{
    const bool drc = f["format_note"_L1].toString().contains("DRC"_L1) || f["format_id"_L1].toString().contains("drc"_L1);
    return f["language_preference"_L1].toDouble() * 1e6 + (drc ? -1e5 : 0) + f["abr"_L1].toDouble(f["tbr"_L1].toDouble());
}

Chosen chooseFrom(const QJsonArray &formats, int maxHeight, const QSet<QString> &skip, bool preferHdr)
{
    Chosen c;
    for (const auto &fv : formats) {
        const QJsonObject f = fv.toObject();
        if (!f["protocol"_L1].toString().startsWith("http"_L1) || !f["url"_L1].toString().startsWith("https://"_L1))
            continue;
        if (skip.contains(f["format_id"_L1].toString()))
            continue;
        const QString vc = f["vcodec"_L1].toString(), ac = f["acodec"_L1].toString();
        const bool hasV = !vc.isEmpty() && vc != "none"_L1, hasA = !ac.isEmpty() && ac != "none"_L1;
        if (hasV && maxHeight > 0 && shortSide(f) > maxHeight)
            continue;
        if (hasV) {
            const double score = videoScore(f, preferHdr);
            if (score > (hasA ? c.bestBoth : c.bestVideo)) {
                (hasA ? c.bestBoth : c.bestVideo) = score;
                (hasA ? c.both : c.video) = f;
            }
        } else if (hasA) {
            const double score = audioScore(f);
            if (score > c.bestAudio || c.audio.isEmpty()) {
                c.bestAudio = score;
                c.audio = f;
            }
        }
    }
    return c;
}

/// Formats YouTube kept refusing lately are left out, as long as another of the same kind is there.
Chosen choose(const QJsonArray &formats, int maxHeight, const QString &id, bool preferHdr)
{
    QSet<QString> refused;
    for (const auto &fv : formats)
        if (const QString fid = fv.toObject()["format_id"_L1].toString(); MediaCache::self().refused(id + '/'_L1 + fid))
            refused.insert(fid);
    Chosen c = chooseFrom(formats, maxHeight, refused, preferHdr);
    if (refused.isEmpty())
        return c;
    const Chosen any = chooseFrom(formats, maxHeight, {}, preferHdr);
    if (c.video.isEmpty() && c.both.isEmpty()) {
        c.video = any.video, c.bestVideo = any.bestVideo;
        c.both = any.both, c.bestBoth = any.bestBoth;
    }
    if (c.audio.isEmpty())
        c.audio = any.audio, c.bestAudio = any.bestAudio;
    return c;
}
}

StreamResolver::Streams StreamResolver::streams(const QJsonObject &info, int maxHeight, bool preferHdr)
{
    if (info["is_live"_L1].toBool() || info["live_status"_L1].toString() == "is_upcoming"_L1)
        return {};
    if (maxHeight < 0) { // the smallest that is sharp where it is shown: it starts several times sooner
        Streams s;
        for (int cap : {640, 720, 1080}) {
            s = streams(info, cap);
            if (s.size >= -maxHeight * 0.95)
                break;
        }
        return s;
    }
    const Chosen c = choose(info["formats"_L1].toArray(), maxHeight, info["id"_L1].toString(), preferHdr);
    Streams out;
    const QString id = info["id"_L1].toString(), agent = userAgent(info);
    const auto cached = [&](const QJsonObject &f) { // served from the media cache, so playback can start from what is already fetched
        const qint64 size = qint64(f["filesize"_L1].toDouble());
        return MediaCache::self().add(id + '/'_L1 + f["format_id"_L1].toString(), f["url"_L1].toString(), agent, size);
    };
    if (!c.video.isEmpty() && (!c.audio.isEmpty() || c.both.isEmpty())) { // separate picture and sound; some have no sound at all
        out.address = cached(c.video);
        out.video = out.address.mid(5);
        out.size = shortSide(c.video);
        if (isHdr(c.video)) { // the caller shows it as HDR, or lets mpv map it down
            out.hdr = true;
            out.transfer = c.video["dynamic_range"_L1].toString() == "HLG"_L1 ? u"hlg"_s : u"pq"_s;
        }
        if (!c.audio.isEmpty()) {
            out.sound = cached(c.audio);
            out.audio = out.sound.mid(5);
        }
    } else if (!c.both.isEmpty()) {
        out.address = c.both["url"_L1].toString();
    } else if (!c.audio.isEmpty()) {
        out.address = c.audio["url"_L1].toString();
    }
    return out;
}

StreamResolver::Address StreamResolver::address(const QJsonObject &info, int maxHeight)
{
    Address a;
    double best = -1;
    for (const auto &v : info["formats"_L1].toArray()) {
        const QJsonObject f = v.toObject();
        const QString vc = f["vcodec"_L1].toString();
        if (!f["protocol"_L1].toString().startsWith("http"_L1) || !f["url"_L1].toString().startsWith("https://"_L1) || vc.isEmpty() || vc == "none"_L1)
            continue;
        const int w = f["width"_L1].toInt(), h = f["height"_L1].toInt(), size = w > 0 && h > 0 ? qMin(w, h) : h;
        const bool hdr = f.contains("dynamic_range"_L1) && f["dynamic_range"_L1].toString() != "SDR"_L1;
        const double score = size * 1e4 + f["tbr"_L1].toDouble() - (hdr ? 5e3 : 0);
        if ((maxHeight <= 0 || size <= maxHeight) && score > best) {
            best = score;
            a = {f["url"_L1].toString(), size};
        }
    }
    return a;
}

void StreamResolver::prefetchMedia(const QString &id, int maxHeight, bool shorts)
{
    const auto fetch = [maxHeight, shorts](const QJsonObject &o) {
        const Streams s = streams(o, maxHeight);
        for (const QString &k : {s.video, s.audio})
            if (!k.isEmpty())
                MediaCache::self().prepareStart(k, shorts ? MediaCache::Likely : MediaCache::Idle);
    };
    if (has(id)) {
        fetch(m_known.value(id).info);
        return;
    }
    prefetch(id, shorts);
    if (m_waiting.contains(id))
        m_waiting[id] << Waiting {this, [fetch](const QJsonObject &o, const QString &error) {
                                      if (error.isEmpty())
                                          fetch(o);
                                  }};
}

namespace
{
QElapsedTimer s_clock;
QString s_what;
QHash<QByteArray, double> s_marks;
}

void Trace::begin(const QString &what)
{
    s_what = what;
    s_marks.clear();
    s_clock.start();
}

void Trace::mark(const char *stage)
{
    if (!s_clock.isValid() || s_marks.contains(stage))
        return;
    s_marks[stage] = s_clock.nsecsElapsed() / 1e6;
    if (qEnvironmentVariableIsSet("GLASSTUBE_TRACE"))
        qInfo("trace %s: %s %.0f ms", qPrintable(s_what), stage, s_marks[stage]);
}

double Trace::last(const char *stage)
{
    return s_marks.value(stage, -1);
}
