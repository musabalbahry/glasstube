// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#pragma once
#include "sample/Sample.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QMainWindow>

#include <functional>

class Glass;
class Shell;
class Toast;
struct Link;
class PlayerOverlay;
class QLineEdit;
class QToolButton;
class QListWidget;
class QStackedWidget;
class TabBar;
class TabPage;
class QToolBar;
class TabStrip;
class WatchPage;

/// The window: tabs, toolbar, sidebar and the pages, and every keyboard shortcut. Each tab is a TabPage.
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow(const QString &clip, bool glass);

    void setGlassAmount(int percent);

    WatchPage *activePlayer() const; // also one that floats
    QJsonObject session() const;
    void restore(const QJsonObject &o);
    TabPage *page() const; // current tab
    TabPage *pageAt(int index) const;
    TabBar *tabs() const;
    WatchPage *watch() const; // current tab, if it shows a video
    TabPage *newTab(bool activate = true, const QString &section = QStringLiteral("Home"), const Video *asleep = nullptr);
    void openVideo(const Video &v, bool newTab, bool activate = true);
    QAction *bell() const { return m_bell; }
    void closeTab(int id);
    void reopenTab();
    void toggleTheater();
    void toggleFullscreen();
    void togglePip();
    void stopAndGoHome();
    bool tabToCards(QObject *o, class QKeyEvent *k);
    /// Opens a pasted link; false if it is not one.
    bool openLink(const QString &text, bool newTab);

protected:
    void changeEvent(QEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void connectTabs();
    void connectLibrary();
    void buildToolBars();
    QAction *addBarAction(const char *icon, const QString &text, const QKeySequence &key, std::function<void()> f);
    void addBarSpacer();
    QLineEdit *buildSearchField();
    void buildMenu();
    void addGlassSlider(QMenu *menu);
    void follow(const Link &l, bool newTab);
    void limitDecoding();
    void buildAccount();
    void buildSuggestions();
    void accountChanged();
    void addProfiles(QMenu *menu);
    QWidget *buildSidebar();
    void buildActions();
    QAction *action(const QString &text, const QList<QKeySequence> &keys, std::function<void()> f, bool repeat = false);
    void playerAction(const QString &text, const QList<QKeySequence> &keys, std::function<void(PlayerOverlay *)> f, bool repeat = false);
    void tabSwitched();
    void syncChrome();
    void fitToolBar();
    void openSearch(bool on);
    void resizeEvent(QResizeEvent *e) override;
    void syncTab(TabPage *p);
    void tabMenu(int id, const QPoint &global);
    void cycle(int d);
    int idOf(TabPage *p) const;

    QString m_clip;
    Glass *m_glass;
    QString m_shownSection = QStringLiteral("?");
    bool m_searchOpen = false, m_restoring = false;
    QToolBar *m_tabRow = nullptr, *m_bar = nullptr;
    TabStrip *m_strip = nullptr;
    QWidget *m_sidebar = nullptr;
    Shell *m_shell = nullptr;
    void toggleBell();
    class BellMenu *m_bellMenu = nullptr;
    QElapsedTimer m_bellHid;
    QAction *m_refresh = nullptr, *m_bell = nullptr, *m_searchAction = nullptr;
    QToolButton *m_burger = nullptr, *m_searchButton = nullptr;
    QMenu *m_menu = nullptr;
    QList<QAction *> m_spacers;
    QAction *m_accountAction = nullptr;
    QListWidget *m_sections = nullptr;
    QLineEdit *m_search = nullptr;
    QToolButton *m_account = nullptr;
    QString m_accountKey = QStringLiteral("?");
    int m_suggestRequest = 0;
    QStackedWidget *m_stack = nullptr;
    Toast *m_toast = nullptr;
    QAction *m_back = nullptr, *m_forward = nullptr, *m_escape = nullptr;
    QHash<int, TabPage *> m_pages;
    QList<QPair<QString, Video>> m_closed;
    int m_nextId = 1;
    bool m_theater = false;
};
