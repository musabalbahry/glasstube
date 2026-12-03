// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "model/Video.h"

#include <QHash>
#include <QMap>
#include <QStringList>

/// Everything known about one video.
struct VideoInfo
{
    Video video;
    QString description, subscribers;
    qint64 likes = -1, dislikes = -1;
    QList<Chapter> chapters;
    QList<int> heights; // available, highest first
    QList<int> hdrHeights; // Those of them that also come as HDR
    QHash<int, int> fps; // Frames a second of each height, the most there is
    QStringList codecs; // av01, vp9, avc1
    QMap<QString, QString> subtitles; // code -> name; automatic ones end in "·auto"
    QMap<int, qint64> sizes; // rough bytes per height, video plus audio
    QList<QPair<double, double>> heat; // how often it is replayed: middle of a part, 0 to 1
};

/// One caption or transcript line.
struct Cue
{
    double start, end;
    QString text;
    QList<QPair<double, QString>> words = {}; // when each is said, in automatic captions
};
