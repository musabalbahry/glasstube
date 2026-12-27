// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "downloads/DownloadsPage.h"

#include "comments/CommentsDialog.h"
#include "comments/CommentsPanel.h"
#include "downloads/DownloadDialog.h"
#include "downloads/DownloadRow.h"
#include "library/Library.h"
#include "model/Duration.h"
#include "notes/NotesPage.h"
#include "settings/Settings.h"
#include "theme/Glyphs.h"
#include "theme/Metrics.h"
#include "transcripts/TranscriptMenu.h"
#include "transcripts/TranscriptsPage.h"
#include "widgets/ChipBar.h"
#include "widgets/EmptyState.h"
#include "widgets/FlatButton.h"
#include "widgets/Links.h"
#include "widgets/SeeThrough.h"
#include "youtube/YouTube.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDrag>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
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
#include <QSaveFile>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QGridLayout>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

DownloadsPage::DownloadsPage()
    : Page(tr("Downloads"))
{
    addHeaderTools();
    auto *row = new QHBoxLayout;
    row->setContentsMargins(4, 0, 8, 0);
    m_chips = new ChipBar({tr("All"), tr("In progress"), tr("Finished"), tr("Failed")});
    row->addWidget(m_chips, 1);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(tr("Search downloads"));
    m_search->setClearButtonEnabled(true);
    m_search->setMaximumWidth(Metrics::px(190));
    m_search->setMinimumWidth(80);
    row->addWidget(m_search);
    m_sort = new QComboBox;
    m_sort->addItems({tr("Latest first"), tr("Title"), tr("Largest first")});
    row->addWidget(m_sort);
    body()->addLayout(row);
    m_total = new QLabel;
    m_total->setContentsMargins(8, 0, 0, 2);
    m_total->setWordWrap(true);
    m_total->setForegroundRole(QPalette::PlaceholderText);
    body()->addWidget(m_total);
    m_stack = new QStackedWidget;
    m_area = new QScrollArea;
    seeThrough(m_area);
    m_area->setWidgetResizable(true);
    m_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_stack->addWidget(m_area);
    m_empty = new EmptyState(u"folder-download"_s, {}, {});
    m_stack->addWidget(m_empty);
    body()->addWidget(m_stack, 1);

    auto &lib = Library::self();
    connect(&lib, &Library::downloadsChanged, this, [this] { fill(); }, Qt::QueuedConnection);
    connect(m_chips, &ChipBar::picked, this, [this] { fill(); });
    connect(m_search, &QLineEdit::textChanged, this, [this] { fill(); });
    connect(m_sort, &QComboBox::currentIndexChanged, this, [this] { fill(); });
    auto *tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, [this] {
        if (isVisible())
            totals();
    });
    tick->start(1000);
    fill();
}

/// Adding links, pausing and resuming all, the folder, and the menu.
void DownloadsPage::addHeaderTools()
{
    auto &lib = Library::self();
    auto *add = flatButton("list-add", tr("Add links…"), tr("Download from pasted links or a playlist"));
    m_pause = flatButton("media-playback-pause", tr("Pause All"));
    m_resume = flatButton("media-playback-start", tr("Resume All"));
    auto *folder = flatButton("folder-download", tr("Folder"), tr("Open the download folder"));
    auto *more = flatButton("overflow-menu", {}, tr("More"));
    more->setPopupMode(QToolButton::InstantPopup);
    for (auto *b : {add, m_pause, m_resume, folder, more})
        addHeader(b);
    connect(add, &QToolButton::clicked, this, [this] { addLinks(); });
    connect(m_pause, &QToolButton::clicked, &lib, &Library::pauseDownloads);
    connect(m_resume, &QToolButton::clicked, &lib, &Library::resumeDownloads);
    connect(folder, &QToolButton::clicked, this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(Settings::Downloads::downloadFolder())); });
    more->setMenu(buildMoreMenu(more));
}

QMenu *DownloadsPage::buildMoreMenu(QWidget *parent)
{
    auto *m = new QMenu(parent);
    QMenu *at = m->addMenu(tr("At the same time"));
    QMenu *limit = m->addMenu(tr("Speed limit for each"));
    connect(m, &QMenu::aboutToShow, this, [at, limit] { fillLimitMenus(at, limit); });
    m->addSeparator();
    connect(m->addAction(Glyphs::theme("edit-clear-all"), tr("Clear finished from the list")), &QAction::triggered, this, [] {
        const auto list = Library::self().downloads();
        for (Download *d : list)
            if (d->state() == Download::Done)
                Library::self().removeDownload(d);
    });
    return m;
}

/// How many at once and how fast each: filled when the menu opens, so they show what is set now.
void DownloadsPage::fillLimitMenus(QMenu *at, QMenu *limit)
{
    at->clear();
    for (int n : {1, 2, 3, 4, 6}) {
        QAction *a = at->addAction(QString::number(n));
        a->setCheckable(true);
        a->setChecked(Download::atOnce() == n);
        connect(a, &QAction::triggered, a, [n] {
            Download::setAtOnce(n);
            Library::self().resumeDownload(nullptr);
        });
    }
    limit->clear();
    const std::pair<QString, qint64> steps[]
        = {{tr("None"), 0}, {u"256 KB/s"_s, 256 << 10}, {u"512 KB/s"_s, 512 << 10}, {u"1 MB/s"_s, 1 << 20}, {u"2 MB/s"_s, 2 << 20}, {u"5 MB/s"_s, 5 << 20}};
    for (const auto &[t, v] : steps) {
        QAction *a = limit->addAction(t);
        a->setCheckable(true);
        a->setChecked(Download::speedLimit() == v);
        connect(a, &QAction::triggered, a, [v = v] { Download::setSpeedLimit(v); });
    }
}

bool DownloadsPage::busy(Download *d)
{
    return d->state() != Download::Done && d->state() != Download::Failed;
}

void DownloadsPage::fill()
{
    auto list = Library::self().downloads();
    const QString chip = m_chips->current(), words = m_search->text();
    for (Download *d : list) // one that moves to another group is placed anew
        if (!m_watched.contains(d)) {
            m_watched.insert(d);
            connect(d, &QObject::destroyed, this, [this, d] { m_watched.remove(d); });
            connect(d, &Download::changed, this, [this, d, was = int(d->state())]() mutable {
                const bool moved = (was == Download::Done || was == Download::Failed) != !busy(d);
                was = d->state();
                if (moved)
                    QMetaObject::invokeMethod(this, [this] { fill(); }, Qt::QueuedConnection);
                totals();
            });
        }
    const auto all = list.size();
    list.removeIf([&](Download *d) {
        if (!words.isEmpty() && !(d->video().title + ' '_L1 + d->video().channel).contains(words, Qt::CaseInsensitive))
            return true;
        return (chip == tr("In progress") && !busy(d)) || (chip == tr("Finished") && d->state() != Download::Done)
            || (chip == tr("Failed") && d->state() != Download::Failed);
    });
    if (m_sort->currentIndex() == 1)
        std::stable_sort(list.begin(), list.end(), [](Download *a, Download *b) { return a->video().title.localeAwareCompare(b->video().title) < 0; });
    else if (m_sort->currentIndex() == 2)
        std::stable_sort(list.begin(), list.end(), [](Download *a, Download *b) { return a->total() > b->total(); });
    auto *box = new QWidget;
    auto *col = new QGridLayout(box);
    col->setContentsMargins(0, 0, 6, 8);
    col->setSpacing(2);
    m_columns = columns();
    for (int i = 0; i < m_columns; ++i)
        col->setColumnStretch(i, 1);
    int row = 0, at = 0; // where the next one goes
    const QString names[] = {tr("In progress"), tr("Failed"), tr("Finished")};
    for (int pass = 0; pass < 3; ++pass) {
        bool first = true;
        if (at) // each group starts its own row
            ++row, at = 0;
        for (Download *d : std::as_const(list)) {
            if ((busy(d) ? 0 : d->state() == Download::Failed ? 1 : 2) != pass)
                continue;
            if (first && chip == tr("All")) {
                auto *h = heading(names[pass], 1.1);
                h->setContentsMargins(4, col->count() ? 10 : 2, 0, 0);
                col->addWidget(h, row++, 0, 1, m_columns);
            }
            first = false;
            col->addWidget(new DownloadRow(d, this), row, at);
            if (++at == m_columns)
                ++row, at = 0;
        }
    }
    col->setRowStretch(row + 1, 1);
    m_area->setWidget(box);
    box->setAutoFillBackground(false);
    if (all == 0)
        m_empty->set(u"folder-download"_s, tr("No downloads"), tr("Press the download button of a video, or add links here."));
    else
        m_empty->set(u"search"_s, tr("Nothing here"), tr("No download matches."));
    m_stack->setCurrentIndex(list.isEmpty());
    totals();
}

int DownloadsPage::columns() const
{
    return Metrics::ultrawide(window()->width(), window()->height()) ? qMax(1, width() / Metrics::px(900)) : 1;
}

void DownloadsPage::resizeEvent(QResizeEvent *e)
{
    Page::resizeEvent(e);
    if (columns() != m_columns)
        fill();
}

void DownloadsPage::totals()
{
    int active = 0, waiting = 0, paused = 0;
    double speed = 0, left = 0, size = 0;
    const auto &list = Library::self().downloads();
    for (Download *d : list) {
        active += d->state() == Download::Active || d->state() == Download::Working;
        waiting += d->state() == Download::Queued;
        paused += d->state() == Download::Paused;
        speed += d->speed();
        if (busy(d) && d->total() > 0)
            left += d->total() - d->got();
        if (d->state() == Download::Done)
            size += d->total() > 0 ? d->total() : 0;
    }
    const QLocale l;
    QStringList t;
    if (active)
        t << tr("%1 downloading").arg(active);
    if (waiting)
        t << tr("%1 waiting").arg(waiting);
    if (speed > 0) {
        t << tr("%1/s").arg(l.formattedDataSize(qint64(speed)));
        if (left > 0)
            t << tr("about %1 left").arg(Duration::clock(left / speed));
    }
    if (size > 0)
        t << tr("%1 downloaded").arg(l.formattedDataSize(qint64(size)));
    const QStorageInfo disk(Settings::Downloads::downloadFolder());
    if (disk.isValid())
        t << tr("%1 free").arg(l.formattedDataSize(disk.bytesAvailable()));
    m_total->setText(t.join(u" · "_s));
    m_pause->setEnabled(active + waiting > 0);
    m_resume->setEnabled(paused > 0);
}

void DownloadsPage::addLinks()
{
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(tr("Add links"));
    auto *col = new QVBoxLayout(d);
    col->addWidget(new QLabel(tr("YouTube links, one per line:")));
    auto *edit = new QPlainTextEdit;
    edit->setMinimumSize(qMin(440, qMax(260, window()->width() - 80)), 130);
    const QString clip = QGuiApplication::clipboard()->text();
    if (clip.contains("youtu"_L1) && clip.size() < 4000)
        edit->setPlainText(clip.trimmed() + '\n'_L1);
    col->addWidget(edit);
    auto *form = new QHBoxLayout;
    auto *kind = new QComboBox;
    kind->addItem(tr("Video, best"), 0);
    for (int h : {2160, 1440, 1080, 720, 480})
        kind->addItem(tr("Video, up to %1p").arg(h), h);
    kind->addItem(tr("Audio only"), -1);
    kind->setCurrentIndex(3);
    form->addWidget(kind);
    form->addStretch();
    col->addLayout(form);
    auto *ok = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = ok->addButton(tr("Download"), QDialogButtonBox::AcceptRole);
    col->addWidget(ok);
    connect(ok, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(go, &QPushButton::clicked, d, [this, d, edit, kind] {
        DownloadOptions o;
        o.audioOnly = kind->currentData().toInt() < 0;
        o.height = qMax(0, kind->currentData().toInt());
        o.folder = Settings::Downloads::downloadFolder();
        int n = 0;
        const auto lines = edit->toPlainText().split(QRegularExpression(u"\\s+"_s), Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            const Link l = Link::fromUrl(line);
            if (l.kind == Link::Video) {
                Video v;
                v.id = l.id;
                v.title = l.id;
                Library::self().download(v, o);
                ++n;
            } else if (l.kind == Link::List) {
                ++n;
                YouTube::run({u"--flat-playlist"_s, u"--no-warnings"_s, u"--print"_s, u"%(id)s\t%(title)s\t%(channel)s"_s, u"--"_s,
                              u"https://www.youtube.com/playlist?list="_s + l.id},
                             this, [o](const QByteArray &out, const QString &error) {
                                 const auto rows = QString::fromUtf8(out).split('\n'_L1, Qt::SkipEmptyParts);
                                 for (const QString &r : rows) {
                                     Video v;
                                     v.id = r.section('\t'_L1, 0, 0);
                                     v.title = r.section('\t'_L1, 1, 1);
                                     v.channel = r.section('\t'_L1, 2, 2);
                                     if (YouTube::isReal(v.id))
                                         Library::self().download(v, o);
                                 }
                                 if (rows.isEmpty())
                                     Q_EMIT Library::self().notice(tr("The playlist could not be read: %1").arg(error.left(120)), {});
                             });
            }
        }
        if (n)
            d->accept();
        else
            Q_EMIT Library::self().notice(tr("No YouTube link found"), {});
    });
    d->open();
}
