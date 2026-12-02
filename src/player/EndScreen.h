// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "sample/Sample.h"

#include <QMouseEvent>
#include <QWidget>

/// What to watch after a video: the next one counting down, and others around it.
class EndScreen : public QWidget
{
    Q_OBJECT
public:
    explicit EndScreen(QWidget *parent);
    /// `seconds` 0: nothing starts by itself.
    void begin(const QList<Video> &list, double seconds);
    void end();
    void cancelCountdown();
    bool counting() const { return m_left > 0; }
    void setSmall(bool on) { m_small = on; }

Q_SIGNALS:
    void play(const Video &v);
    void autoplay(const Video &v);
    void replay();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override { e->accept(); }
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Spot
    {
        QRectF r;
        int what;
    }; // ≥0 card, -1 play now, -2 cancel, -3 replay
    void arrange();
    QList<Video> m_list;
    QList<Spot> m_spots;
    QRectF m_ring;
    double m_left = 0, m_of = 0, m_in = 0;
    int m_hot = -100;
    bool m_small = false;
};
