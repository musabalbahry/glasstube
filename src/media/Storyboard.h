// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "media/Thumbnails.h"

#include <QJsonObject>
#include <QPixmap>
#include <QStringList>

/// Sheets of small frames for the seek preview.
struct Storyboard
{
    int eachMs = 0, width = 0, height = 0, rows = 0, cols = 0, groupMs = 0;
    QStringList urls;
    bool valid() const { return eachMs > 0 && groupMs > 0 && cols > 0 && !urls.isEmpty(); }
    static Storyboard parse(const QJsonObject &o);
    /// Address of sheet `n`, counted from 0. The engine names the first 60 only, which ends the previews after two to
    /// four hours of a video. Sheets differ in their number alone (…/M59.jpg?…), so later ones are named after the
    /// last one known. Empty when that one's number is not the expected one.
    QString sheet(qsizetype n) const;
    /// Null until the sheet has arrived (see Thumbnails::arrived).
    QPixmap frame(double seconds) const;
};
