// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "sample/Sample.h"

#include <QHash>
#include <QImage>
#include <QRect>
#include <QStackedWidget>

#include <utility>

class Page;
class WatchPage;

/// What one tab shows, with its own back and forward history.
class TabPage : public QStackedWidget
{
    Q_OBJECT
public:
    struct Place
    {
        QString section; // empty for a video
        Video video;
    };
    explicit TabPage(const QString &clip, QWidget *parent = nullptr);

    void goSection(const QString &name) { go({name, {}}); }
    void goVideo(const Video &v) { go({{}, v}); }
    /// Goes to a video without starting it until the tab is looked at.
    void later(const Video &v);
    void wake();
    void back() { step(-1); }
    void forward() { step(1); }
    /// Drops section pages so they load again (another account).
    void forgetSections();
    bool canBack() const;
    bool canForward() const { return m_at + 1 < m_history.size(); }
    void reload() { apply(true); }

    const Place &place() const { return m_history[m_at]; }
    bool onVideo() const { return m_at >= 0 && place().section.isEmpty(); }
    QString title() const;
    QIcon icon() const;
    bool audible() const;
    WatchPage *watch() const { return onVideo() && !m_asleep ? m_watch : nullptr; }
    bool asleep() const { return m_asleep; }
    WatchPage *player() const { return m_watch; } // may exist behind a section page

Q_SIGNALS:
    void changed();
    void openInNewTab(const Video &v);
    void fullscreenRequested();
    void theaterRequested();
    void playbackChanged();
    void activateRequested(); // picture in picture came back

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    void openFromPage(const Video &v, bool newTab);
    void ensureWatchPage();
    void showVideo(bool restart, bool startPaused = false);
    void showSection(bool restart);
    std::pair<QImage, QRect> leaveVideo();
    Page *pageFor(const QString &key, bool restart);
    static QModelIndex cardOf(class VideoView *view, const QString &id);
    void flyBackToCard(Page *page, const QImage &frame, const QRect &from);
    void go(const Place &p);
    void step(int d);
    void apply(bool restart = false);

    QString m_clip;
    QList<Place> m_history;
    int m_at = -1;
    bool m_asleep = false;
    QHash<QString, Page *> m_sections;
    WatchPage *m_watch = nullptr;
};
