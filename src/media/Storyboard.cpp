// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "media/Storyboard.h"

#include "media/Thumbnails.h"

#include <QJsonArray>
#include <QRegularExpression>

Storyboard Storyboard::parse(const QJsonObject &o)
{
    Storyboard s;
    s.eachMs = o[QLatin1String("eachMs")].toInt();
    s.width = o[QLatin1String("width")].toInt();
    s.height = o[QLatin1String("height")].toInt();
    s.rows = o[QLatin1String("rows")].toInt();
    s.cols = o[QLatin1String("cols")].toInt();
    s.groupMs = o[QLatin1String("groupMs")].toInt();
    const auto urls = o[QLatin1String("urls")].toArray();
    for (const auto &u : urls)
        s.urls << u.toString();
    return s;
}

QString Storyboard::sheet(qsizetype n) const
{
    if (n < 0 || urls.isEmpty())
        return {};
    if (n < urls.size())
        return urls[n];
    static const QRegularExpression number(QStringLiteral("/M(\\d+)\\.jpg"));
    const QString &last = urls.constLast();
    const auto m = number.match(last);
    if (!m.hasMatch() || m.captured(1).toLongLong() != urls.size() - 1)
        return {};
    return last.left(m.capturedStart(1)) + QString::number(n) + last.mid(m.capturedEnd(1));
}

QPixmap Storyboard::frame(double seconds) const
{
    if (!valid())
        return {};
    const qint64 ms = qMax<qint64>(0, qint64(seconds * 1000));
    const QString address = sheet(ms / groupMs);
    if (address.isEmpty())
        return {};
    const QPixmap all = Thumbnails::self().raw(address);
    if (all.isNull())
        return {};
    const int index = int(ms % groupMs / eachMs);
    const QRect r(index % cols * width, index / cols * height, width, height);
    return all.rect().contains(r) ? all.copy(r) : QPixmap();
}
