// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "theme/Metrics.h"

#include "settings/Settings.h"

#include <QFontMetrics>
#include <QGuiApplication>

#include <cmath>
using namespace Qt::StringLiterals;

double Metrics::unit()
{
    static qreal last = 0, value = 1;
    const QFont f = QGuiApplication::font();
    if (f.pointSizeF() != last) {
        last = f.pointSizeF();
        value = qBound(0.8, QFontMetricsF(f).height() / 18.0, 2.5);
    }
    return value;
}

Metrics::Class Metrics::classify(int width, Class was)
{
    static const int edges[] = {560, 840, 1200, 1800};
    int c = 0;
    for (int i = 0; i < 4; ++i) {
        const int slack = was > i ? -12 : 12; // leave a class a little later than it was entered
        if (width >= px(edges[i]) + slack)
            c = i + 1;
    }
    return Class(c);
}

const char *Metrics::name(Class c)
{
    static const char *const n[] = {"mini", "compact", "medium", "wide", "ultra"};
    return n[c];
}

int Metrics::columns(int width, bool portrait, double scale, bool ultra)
{
    const double usual = portrait ? qBound(132.0, 120 + width / 22.0, 220.0) : qBound(225.0, 212 + width / 24.0, 310.0);
    const double target = (ultra ? (portrait ? 270.0 : 420.0) : usual) * unit() * scale; // far from the screen: fewer, larger
    return qMax(1, int(std::floor(width / target + 0.25)));
}

static double s_scale = 0;

double Metrics::cardScale()
{
    if (s_scale <= 0)
        s_scale = qBound(0.5, Settings::Look::cardScale.get(), 2.2);
    return s_scale;
}

void Metrics::setCardScale(double s)
{
    s_scale = qBound(0.5, s, 2.2);
    Settings::Look::cardScale.set(s_scale);
}
