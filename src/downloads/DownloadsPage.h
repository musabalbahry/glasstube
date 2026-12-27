// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "pages/Page.h"

class ChipBar;
class Download;
class EmptyState;
class QComboBox;
class QLabel;
class QLineEdit;
class QScrollArea;
class QStackedWidget;
class QToolButton;

/// The Downloads page: every download, filtered and sorted, with the limits on how many and how fast.
class DownloadsPage : public Page
{
public:
    DownloadsPage();

private:
    void addHeaderTools();
    class QMenu *buildMoreMenu(QWidget *parent);
    static void fillLimitMenus(QMenu *at, QMenu *limit);
    static bool busy(Download *d);
    void fill();
    int columns() const; // side by side on ultrawide windows
    void resizeEvent(QResizeEvent *e) override;
    int m_columns = 1;
    void totals();
    /// Links, one per line; a playlist adds all its videos. They use the options of the last download.
    void addLinks();
    QSet<Download *> m_watched;
    QScrollArea *m_area;
    QStackedWidget *m_stack;
    EmptyState *m_empty;
    ChipBar *m_chips;
    QLineEdit *m_search;
    QComboBox *m_sort;
    QLabel *m_total;
    QToolButton *m_pause, *m_resume;
};
