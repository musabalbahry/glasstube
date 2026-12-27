// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "widgets/PanelWindow.h"

#include "settings/Settings.h"

#include <QCloseEvent>
#include <QVBoxLayout>

PanelWindow::PanelWindow(QWidget *panel, const QString &key, const QString &title, QWidget *owner)
    : QWidget(owner, Qt::Window)
    , m_panel(panel)
    , m_key(key)
{
    setWindowTitle(title);
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(8, 8, 8, 8);
    col->addWidget(panel);
    panel->show();
    const QSize size = Settings::Look::panelWindow.at(key, QSize(460, 720)).get();
    resize(size.expandedTo({280, 240}));
}

void PanelWindow::giveBack(QWidget *to)
{
    if (!m_panel)
        return;
    Settings::Look::panelWindow[m_key].set(size());
    layout()->removeWidget(m_panel);
    m_panel->setParent(to);
    m_panel->hide();
    m_panel = nullptr;
    hide();
    deleteLater();
}

void PanelWindow::closeEvent(QCloseEvent *e)
{
    e->ignore(); // the owner takes the panel back first
    Q_EMIT closed();
}
