// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "pages/Page.h"

#include "app/SignInDialog.h"
#include "cards/VideoModel.h"
#include "cards/VideoView.h"
#include "comments/CommentsDialog.h"
#include "comments/CommentsPanel.h"
#include "comments/SavedCommentsView.h"
#include "downloads/DownloadDialog.h"
#include "downloads/DownloadRow.h"
#include "downloads/DownloadsPage.h"
#include "folders/PlaylistFolder.h"
#include "notes/NotesPage.h"
#include "pages/ChannelVideos.h"
#include "pages/library/PlaylistPage.h"
#include "pages/sample/ChannelView.h"
#include "pages/youtube/ChannelFeed.h"
#include "pages/youtube/FeedView.h"
#include "settings/Settings.h"
#include "shorts/ShortsView.h"
#include "theme/Metrics.h"
#include "transcripts/TranscriptMenu.h"
#include "transcripts/TranscriptsPage.h"
#include "watch/QueuePanel.h"
#include "widgets/ChannelHeader.h"
#include "widgets/FlowLayout.h"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDrag>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

QLabel *heading(const QString &text, double scale)
{
    auto *l = new QLabel(text);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * scale);
    f.setBold(true);
    l->setFont(f);
    return l;
}

Page::Page(const QString &title, QWidget *parent)
    : GlassPane(QPalette::Base, 0.35, parent)
{
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(12, 10, 2, 0);
    m_header = new QBoxLayout(QBoxLayout::LeftToRight);
    m_header->setContentsMargins(4, 0, 10, 0);
    auto *t = heading(title, 1.4);
    t->setWordWrap(true);
    t->setVisible(!title.isEmpty());
    m_header->addWidget(t, 1);
    m_actionBox = new QWidget;
    m_actions = new FlowLayout(m_actionBox, 4);
    m_actionBox->hide();
    m_header->addWidget(m_actionBox);
    col->addLayout(m_header);
    m_body = new QVBoxLayout;
    col->addLayout(m_body, 1);
}

void Page::addHeader(QWidget *w)
{
    m_actions->addWidget(w);
    m_actionBox->show();
}

void Page::adaptSplit(QSplitter *s, int small)
{
    m_splits << qMakePair(s, small);
    const auto kept = Settings::Look::split[QString::fromLatin1(metaObject()->className())]; // where it was dragged to
    if (const QByteArray state = kept.get(); !state.isEmpty())
        s->restoreState(state);
    connect(s, &QSplitter::splitterMoved, this, [s, kept] { kept.set(s->saveState()); });
}

void Page::resizeEvent(QResizeEvent *e)
{
    GlassPane::resizeEvent(e);
    const bool narrow = width() < Metrics::px(640);
    const auto dir = narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if (m_header->direction() != dir)
        m_header->setDirection(dir);
    for (const auto &[s, small] : std::as_const(m_splits)) {
        const auto o = narrow ? Qt::Vertical : Qt::Horizontal;
        if (s->orientation() != o) {
            s->setOrientation(o);
            s->setSizes(narrow ? QList<int> {small, qMax(100, height() - small)} : QList<int> {240, qMax(200, width() - 240)});
        }
    }
}

void Page::addVideoView(VideoView *v)
{
    connect(v, &VideoView::openVideo, this, &Page::openVideo);
    connect(v, &VideoView::openSection, this, &Page::openSection);
}

VideoView *Page::grid(int layout)
{
    auto *v = new VideoView(VideoView::Layout(layout));
    v->setModel(new VideoModel(v));
    addVideoView(v);
    body()->addWidget(v, 1);
    if (!focusProxy())
        setFocusProxy(v);
    return v;
}
