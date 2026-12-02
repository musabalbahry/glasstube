// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "player/EndScreen.h"

#include "media/Thumbnails.h"
#include "theme/FrameClock.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <cmath>
using namespace Qt::StringLiterals;

EndScreen::EndScreen(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    hide();
    parent->installEventFilter(this);
    connect(&Thumbnails::self(), &Thumbnails::arrived, this, [this] {
        if (isVisible())
            update();
    });
}

void EndScreen::begin(const QList<Video> &list, double seconds)
{
    m_list = list;
    m_left = m_of = list.isEmpty() ? 0 : seconds;
    m_in = 0;
    setGeometry(parentWidget()->rect());
    show();
    raise();
    FrameClock::self().run(this, [this](double dt) {
        if (!isVisible())
            return false;
        m_in = qMin(1.0, m_in + dt / 0.25);
        if (m_left > 0) {
            m_left -= dt / FrameClock::speed(); // seconds are seconds, whatever the animation speed
            if (m_left <= 0) {
                m_left = 0;
                const Video v = m_list.value(0);
                end();
                Q_EMIT autoplay(v);
                return false;
            }
        }
        update();
        return m_in < 1 || m_left > 0;
    });
    if (FrameClock::speed() == 0)
        m_in = 1;
}

void EndScreen::end()
{
    m_left = 0;
    hide();
}

void EndScreen::cancelCountdown()
{
    m_left = 0;
    update();
}

void EndScreen::arrange()
{
    m_spots.clear();
    m_ring = {};
    const QRectF r = rect();
    const double bottom = m_small ? 0 : 70;
    if (m_of > 0 && m_left > 0) {
        const double card = qMin(r.width() * (m_small ? 0.5 : 0.36), 380.0), h = card * 9 / 16;
        const QRectF c((r.width() - card) / 2, (r.height() - bottom - h) / 2 - (m_small ? 0 : 20), card, h);
        m_spots << Spot {c, -1};
        m_ring = QRectF(c.center() - QPointF(28, 28), QSizeF(56, 56));
        if (!m_small)
            m_spots << Spot {QRectF(r.center().x() - 60, c.bottom() + 58, 120, 34), -2};
        return;
    }
    const int cols = r.width() > 760 ? 4 : r.width() > 480 ? 3 : 2, rows = r.height() > 520 ? 3 : r.height() > 300 ? 2 : 1;
    const double gap = 12, w = (r.width() * 0.88 - gap * (cols - 1)) / cols, h = w * 9 / 16;
    const int fit = qMax(1, qMin(rows, int((r.height() - bottom - 20) / (h + gap))));
    const double x0 = (r.width() - (w * cols + gap * (cols - 1))) / 2, y0 = qMax(8.0, (r.height() - bottom - (h * fit + gap * (fit - 1))) / 2);
    for (int i = 0; i < qMin(int(m_list.size()), cols * fit); ++i)
        m_spots << Spot {QRectF(x0 + (i % cols) * (w + gap), y0 + (i / cols) * (h + gap), w, h), i};
    if (m_list.isEmpty())
        m_spots << Spot {QRectF(r.center() - QPointF(60, 20), QSizeF(120, 40)), -3};
}

void EndScreen::paintEvent(QPaintEvent *)
{
    arrange();
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    p.fillRect(rect(), QColor(0, 0, 0, int(190 * m_in)));
    p.setOpacity(m_in);
    const auto card = [&](const Video &v, const QRectF &r, bool hot, bool words) {
        p.save();
        QPainterPath clip;
        clip.addRoundedRect(r, 10, 10);
        p.setClipPath(clip);
        p.drawPixmap(r, Thumbnails::self().get(v, r.size().toSize(), devicePixelRatioF()), QRectF());
        if (words) {
            QLinearGradient g(r.topLeft(), r.bottomLeft());
            g.setColorAt(0.35, QColor(0, 0, 0, 0));
            g.setColorAt(1, QColor(0, 0, 0, 215));
            p.fillRect(r, g);
            QFont f = font();
            f.setBold(true);
            p.setFont(f);
            p.setPen(Qt::white);
            const QFontMetrics fm(f);
            const QRectF t(r.left() + 8, r.bottom() - 2 * fm.lineSpacing() - 6, r.width() - 16, 2 * fm.lineSpacing());
            p.drawText(t, Qt::AlignBottom | Qt::AlignLeft | Qt::TextWordWrap, fm.elidedText(v.title, Qt::ElideRight, int(t.width() * 1.8)));
        }
        if (hot)
            p.fillRect(r, QColor(255, 255, 255, 36));
        p.restore();
    };
    for (const Spot &s : std::as_const(m_spots)) {
        if (s.what >= 0) {
            card(m_list[s.what], s.r, m_hot == s.what, true);
        } else if (s.what == -1) {
            const Video &v = m_list.first();
            card(v, s.r, m_hot == -1, false);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 160));
            p.drawEllipse(m_ring.adjusted(-4, -4, 4, 4));
            p.setPen(QPen(QColor(255, 255, 255, 70), 4));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(m_ring);
            p.setPen(QPen(Qt::white, 4, Qt::SolidLine, Qt::RoundCap));
            p.drawArc(m_ring, 90 * 16, -int(360 * 16 * (1 - m_left / m_of)));
            QPainterPath tri;
            const QPointF c = m_ring.center();
            tri.moveTo(c + QPointF(-7, -11));
            tri.lineTo(c + QPointF(13, 0));
            tri.lineTo(c + QPointF(-7, 11));
            tri.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawPath(tri);
            if (!m_small) {
                p.setPen(QColor(255, 255, 255, 190));
                p.drawText(QRectF(0, s.r.top() - 32, width(), 24), Qt::AlignCenter, tr("Up next in %1").arg(int(std::ceil(m_left))));
                QFont f = font();
                f.setBold(true);
                p.setFont(f);
                p.setPen(Qt::white);
                p.drawText(QRectF(20, s.r.bottom() + 8, width() - 40, 24), Qt::AlignCenter, p.fontMetrics().elidedText(v.title, Qt::ElideRight, width() - 60));
                p.setFont(font());
                p.setPen(QColor(255, 255, 255, 190));
                p.drawText(QRectF(20, s.r.bottom() + 30, width() - 40, 22), Qt::AlignCenter, v.channel);
            }
        } else {
            p.setPen(QPen(QColor(255, 255, 255, 80), 1));
            p.setBrush(QColor(255, 255, 255, m_hot == s.what ? 60 : 28));
            p.drawRoundedRect(s.r, s.r.height() / 2, s.r.height() / 2);
            p.setPen(Qt::white);
            p.drawText(s.r, Qt::AlignCenter, s.what == -2 ? tr("Cancel") : tr("Play again"));
        }
    }
}

void EndScreen::mouseMoveEvent(QMouseEvent *e)
{
    int hot = -100;
    for (const Spot &s : std::as_const(m_spots))
        if (s.r.contains(e->position()))
            hot = s.what;
    setCursor(hot > -100 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (hot != m_hot) {
        m_hot = hot;
        update();
    }
}

bool EndScreen::eventFilter(QObject *o, QEvent *e)
{
    if (o == parentWidget() && e->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(o, e);
}

void EndScreen::leaveEvent(QEvent *)
{
    m_hot = -100;
    update();
}

void EndScreen::mouseReleaseEvent(QMouseEvent *e)
{
    for (const Spot &s : std::as_const(m_spots)) {
        if (!s.r.contains(e->position()))
            continue;
        if (s.what == -2) { // stays, as a choice of others
            m_left = 0;
            update();
        } else if (s.what == -3) {
            end();
            Q_EMIT replay();
        } else {
            const Video v = m_list.value(qMax(0, s.what));
            end();
            Q_EMIT play(v);
        }
        return;
    }
}
