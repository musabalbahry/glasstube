// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>

#include <functional>
class QProcess;

/// Looks videos up once, keeps the answer until its addresses expire, and works ahead.
class StreamResolver : public QObject
{
    Q_OBJECT
public:
    static StreamResolver &self();
    using Done = std::function<void(const QJsonObject &info, const QString &error)>;

    /// For something the person asked for.
    void get(const QString &id, QObject *owner, Done done);
    /// Starts the worker and lets it fetch what every lookup needs, before the first click.
    void warmUp();
    /// Probably wanted soon. Ignored when over budget, already known, or YouTube is pushing back.
    void prefetch(const QString &id, bool shorts = false);
    bool has(const QString &id) const;
    /// Starts the worker again, with options that changed (cookies).
    void restart();
    void forget(const QString &id);
    int lookups(const QString &id) const { return m_lookups.value(id); } // for tests

    /// What to hand to mpv for this height (0 = best; less than 0: enough for a Short that many pixels wide); empty when only yt-dlp inside mpv can play it.
    struct Streams
    {
        QString address, sound; // for mpv; `sound` when it is a stream of its own
        QString video, audio; // MediaCache keys, when served from there
        int size = 0; // of the picture, the shorter way
        bool hdr = false; // the picture is an HDR format (only ever a stream of its own, never a combined one)
        QString transfer; // its curve when hdr: "pq" (HDR10) or "hlg"
    };
    /// `preferHdr`: the caller will show the picture as HDR (VideoSurface::hdrPossible()), so of two formats of one
    /// size the HDR one is taken. Without it the SDR one is, as it looks right on any screen.
    static Streams streams(const QJsonObject &info, int maxHeight, bool preferHdr = false);
    /// The picture alone, from where it really is.
    struct Address
    {
        QString url;
        int size = 0;
    };
    static Address address(const QJsonObject &info, int maxHeight);
    /// Also fetches the first seconds, so that opening it shows a picture at once.
    void prefetchMedia(const QString &id, int maxHeight, bool shorts = false);
    static QString userAgent(const QJsonObject &info);

private:
    StreamResolver();
    void start();
    void read();
    void ask(const QString &id, bool urgent);
    void answer(const QString &id, const QJsonObject &info, const QString &error);
    void runOnce(const QString &id); // without the worker
    struct Known
    {
        QJsonObject info;
        qint64 until = 0;
    };
    struct Waiting
    {
        QPointer<QObject> owner;
        Done done;
    };
    QProcess *m_proc = nullptr;
    QHash<QString, Known> m_known;
    QHash<QString, QList<Waiting>> m_waiting;
    QHash<int, QString> m_asked;
    QHash<QString, bool> m_urgent;
    QList<qint64> m_recent, m_recentShorts; // when prefetches started
    qint64 m_holdUntil = 0;
    QHash<QString, int> m_lookups;
    int m_next = 1, m_failures = 0;
    bool m_usable = true, m_quitting = false;
};

/// Times from click to picture, printed when GLASSTUBE_TRACE is set.
namespace Trace
{
void begin(const QString &what);
void mark(const char *stage);
double last(const char *stage); // ms since begin, -1 if not reached
}
