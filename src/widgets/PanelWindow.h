// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include <QWidget>

/// A side panel (comments, transcript...) in a window of its own. It holds the panel itself, not a copy, so what
/// was loaded and where it was scrolled stay. Closing the window hands the panel back.
class PanelWindow : public QWidget
{
    Q_OBJECT
public:
    /// `key` names the panel; its window opens at the size it was last left.
    PanelWindow(QWidget *panel, const QString &key, const QString &title, QWidget *owner);
    QWidget *panel() const { return m_panel; }
    /// Takes the panel out, unparented from this window, and closes it.
    void giveBack(QWidget *to);

Q_SIGNALS:
    void closed();

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    QWidget *m_panel;
    QString m_key;
};
