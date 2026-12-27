// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include <QSize>
#include <QString>
class QWidget;

/// One source for how things are sized. Widths are in pixels at the normal font size;
/// larger text shifts every limit with it.
namespace Metrics
{
enum Class { Mini, Compact, Medium, Wide, Ultra };
/// How much larger than usual the interface font is.
double unit();
inline int px(double v)
{
    return int(v * unit() + 0.5);
}
/// `was` gives a little stickiness, so nothing flickers at an edge.
Class classify(int width, Class was);
const char *name(Class c);

/// Cards: as many columns as fit comfortably, at the person's own scale.
int columns(int width, bool portrait, double scale, bool ultra = false);
/// A window so much wider than it is tall (21:9 and beyond) that it gets a layout of its own.
inline bool ultrawide(int width, int height)
{
    return width >= px(2200) && width >= 2 * height && height >= px(700); // low windows are another matter
}
double cardScale();
void setCardScale(double s);
}
