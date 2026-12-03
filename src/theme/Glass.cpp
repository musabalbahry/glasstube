// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "theme/Glass.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoop>
#include <QPainter>
#include <QStyle>
#include <QTimer>
#include <QWindow>

#include <KWindowEffects>

Glass::Glass(QWidget *window)
    : QObject(window)
    , m_window(window)
{
    setObjectName(QStringLiteral("glass"));
}

// KWindowSystem learns that the compositor can blur from an event that arrives a moment after the app connects
// (on Plasma 6.8, the "capabilities" event of ext_background_effect_manager_v1). Asked while the main window is
// being built, the answer is still "no". On Wayland, wait up to half a second for it, once.
static bool blurAvailable()
{
    static bool known = false;
    if (known || KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind))
        return known = true;
    if (QGuiApplication::platformName() != QLatin1String("wayland"))
        return false;
    static bool waited = false;
    if (waited)
        return false;
    waited = true;
    QEventLoop loop;
    QElapsedTimer clock;
    clock.start();
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind) || clock.elapsed() > 500)
            loop.quit();
    });
    poll.start(10);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    return known = KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind);
}

Glass *Glass::install(QWidget *window, bool enabled)
{
    auto *g = new Glass(window);
    // Offscreen rendering (screenshots) has no compositor: stay solid there.
    if (!enabled || !blurAvailable()) {
        // Solid, but on Wayland still a window WITH an alpha channel, painted fully opaque by the
        // filter below. HDR video needs it: what is drawn over the picture lives in a window above it, and Qt gives
        // that window a transparent buffer only inside a top-level that has one too.
        if (QGuiApplication::platformName() == QLatin1String("wayland")) {
            window->installEventFilter(g);
            window->ensurePolished();
            g->m_stylePaints = window->testAttribute(Qt::WA_TranslucentBackground); // a translucent Kvantum theme
            if (!g->m_stylePaints)
                window->setAttribute(Qt::WA_TranslucentBackground);
        }
        return g; // m_active stays false: layer() gives solid colors, no blur is asked for
    }

    // Kvantum turns the attribute on itself while polishing, if its theme is translucent.
    window->ensurePolished();
    g->m_stylePaints = window->testAttribute(Qt::WA_TranslucentBackground);
    if (!g->m_stylePaints)
        window->setAttribute(Qt::WA_TranslucentBackground);
    g->m_active = true;
    window->installEventFilter(g);
    return g;
}

Glass *Glass::of(const QWidget *w)
{
    return w ? w->window()->findChild<Glass *>(QStringLiteral("glass"), Qt::FindDirectChildrenOnly) : nullptr;
}

void Glass::setAmount(int percent)
{
    percent = qBound(0, percent, 100);
    if (percent == m_amount)
        return;
    m_amount = percent;
    m_window->update();
    Q_EMIT changed();
}

QColor Glass::layer(const QPalette &p, QPalette::ColorRole role, qreal density) const
{
    QColor c = p.color(role);
    if (!m_active) {
        c.setAlphaF(1);
        return c;
    }
    const qreal t = m_amount / 100.0;
    c.setAlphaF(float(1.0 - t * (1.0 - density)));
    return c;
}

void Glass::requestBlur()
{
    if (QWindow *w = m_window->windowHandle(); w && m_active)
        KWindowEffects::enableBlurBehind(w, m_amount > 0);
}

bool Glass::eventFilter(QObject *o, QEvent *e)
{
    if (o != m_window)
        return false;
    switch (e->type()) {
    case QEvent::Show:
    case QEvent::WinIdChange:
        // The platform surface exists only once the window is shown.
        QMetaObject::invokeMethod(this, &Glass::requestBlur, Qt::QueuedConnection);
        break;
    case QEvent::Paint:
        if (!m_stylePaints) {
            QPainter p(m_window);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(m_window->rect(), layer(m_window->palette(), QPalette::Window, 0.45));
        }
        break;
    default:
        break;
    }
    return false;
}
