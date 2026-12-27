// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include <QMouseEvent>
#include <QWidget>

/// An invisible edge that can be dragged to share out room. A double click gives the usual sizes back.
class Divider : public QWidget
{
    Q_OBJECT
public:
    Divider(Qt::Orientation across, QWidget *parent)
        : QWidget(parent)
    {
        setCursor(across == Qt::Horizontal ? Qt::SplitHCursor : Qt::SplitVCursor);
    }

Q_SIGNALS:
    void dragged(const QPoint &global);
    void reset();

protected:
    void mousePressEvent(QMouseEvent *e) override { e->accept(); }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (e->buttons() & Qt::LeftButton)
            Q_EMIT dragged(e->globalPosition().toPoint());
    }
    void mouseDoubleClickEvent(QMouseEvent *) override { Q_EMIT reset(); }
};
