// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

#include "desktop/Files.h"
#include "settings/SettingsPage.h"

#include "cards/CardMenu.h"
#include "cards/CardPreview.h"
#include "cards/CardSize.h"
#include "desktop/Desktop.h"
#include "downloads/Downloader.h"
#include "library/Library.h"
#include "media/Screenshot.h"
#include "media/PlaybackCoordinator.h"
#include "model/Duration.h"
#include "notifications/Notifier.h"
#include "settings/Settings.h"
#include "sponsorblock/SponsorContrib.h"
#include "theme/Metrics.h"
#include "transcripts/Transcripts.h"
#include "widgets/SeeThrough.h"
#include "youtube/StreamResolver.h"
#include "youtube/YouTube.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QStandardPaths>
#include <QTimeEdit>
#include <QVBoxLayout>
using namespace Qt::StringLiterals;

/// Everything that can be changed, in one scrolling column of groups.
class SettingsPage : public Page
{
public:
    SettingsPage();

private:
    void addNotifications();
    void addQuietHours();
    void addNotificationTests();
    void addWatching();
    void addSponsorBlock();
    void addSponsorBlockButtons();
    void askPrivateId();
    static QString contributionText(const QJsonObject &stats);
    void addHome();
    void addLook();
    void addDownloads();
    void addAccess();
    void addDesktop();

    void group(const QString &t);
    QLabel *text(const QString &t);
    QCheckBox *check(const QString &t, bool on, std::function<void(bool)> f);
    void setting(const QString &t, const Setting<bool> &value);
    void row(const QString &t, QWidget *w);
    void choice(const QString &t, const QList<QPair<QString, QVariant>> &items, const QVariant &now, std::function<void(QVariant)> f);
    void buttons(const QList<QPushButton *> &list);

    QVBoxLayout *m_col;
    QLabel *m_notifyState = nullptr, *m_sponsorState = nullptr;
};

SettingsPage::SettingsPage()
    : Page(tr("Settings"))
{
    auto *area = new QScrollArea;
    seeThrough(area);
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *box = new QWidget;
    m_col = new QVBoxLayout(box);
    m_col->setContentsMargins(6, 0, 14, 16);
    area->setWidget(box);
    box->setAutoFillBackground(false);
    body()->addWidget(area, 1);
    addNotifications();
    addWatching();
    addSponsorBlock();
    addHome();
    addLook();
    addDownloads();
    addAccess();
    addDesktop();
    m_col->addStretch();
}

void SettingsPage::addNotifications()
{
    group(tr("Notifications"));
    auto *on = check(tr("Notify me, also when GlassTube is closed"), Notifier::enabled(), {});
    m_notifyState = text(tr("A small background service looks every few minutes. While it waits it uses almost nothing."));
    connect(on, &QCheckBox::clicked, this, [this, on](bool v) {
        const QString error = Notifier::setEnabled(v);
        if (!error.isEmpty()) {
            on->setChecked(!v);
            m_notifyState->setText(error);
        } else {
            m_notifyState->setText(v ? tr("The service is running.") : tr("The service is off and removed."));
        }
    });
    const auto option = [this](const QString &t, bool NotifyOptions::*field) {
        check(t, NotifyOptions::load().*field, [field](bool v) {
            auto o = NotifyOptions::load();
            o.*field = v;
            o.save();
        });
    };
    option(tr("New videos from channels I subscribe to"), &NotifyOptions::videos);
    option(tr("Live streams, when they start"), &NotifyOptions::live);
    option(tr("Premieres, when they are announced"), &NotifyOptions::premieres);
    option(tr("New Shorts"), &NotifyOptions::shorts);
    option(tr("Replies to my comments and everything else in YouTube’s bell"), &NotifyOptions::bell);
    choice(tr("Look every"), {{tr("5 minutes"), 5}, {tr("10 minutes"), 10}, {tr("30 minutes"), 30}, {tr("hour"), 60}}, NotifyOptions::load().minutes,
           [](const QVariant &v) {
               auto o = NotifyOptions::load();
               o.minutes = v.toInt();
               o.save();
           });
    option(tr("Quiet hours"), &NotifyOptions::quiet);
    addQuietHours();
    addNotificationTests();
}

void SettingsPage::addQuietHours()
{
    auto *from = new QTimeEdit(NotifyOptions::load().quietFrom), *to = new QTimeEdit(NotifyOptions::load().quietTo);
    auto *hours = new QWidget;
    auto *hl = new QHBoxLayout(hours);
    hl->setContentsMargins(0, 0, 0, 0);
    hl->addWidget(from);
    hl->addWidget(new QLabel(tr("to")));
    hl->addWidget(to);
    hl->addStretch();
    row(tr("From"), hours);
    const auto times = [from, to] {
        auto o = NotifyOptions::load();
        o.quietFrom = from->time();
        o.quietTo = to->time();
        o.save();
    };
    connect(from, &QTimeEdit::timeChanged, this, times);
    connect(to, &QTimeEdit::timeChanged, this, times);
    auto *muted = new QLineEdit(NotifyOptions::load().muted.join(u", "_s));
    muted->setPlaceholderText(tr("Channel names, separated by commas"));
    row(tr("Never about"), muted);
    connect(muted, &QLineEdit::editingFinished, this, [muted] {
        auto o = NotifyOptions::load();
        o.muted.clear();
        for (const QString &s : muted->text().split(','_L1, Qt::SkipEmptyParts))
            o.muted << s.trimmed();
        o.save();
    });
}

void SettingsPage::addNotificationTests()
{
    auto *test = new QPushButton(tr("Show a Test Notification")), *now = new QPushButton(tr("Look Now"));
    buttons({test, now});
    connect(test, &QPushButton::clicked, this, [] {
        Video v;
        v.id = u"jNQXAC9IVRw"_s;
        v.title = tr("This is how a new video is announced");
        v.channel = u"GlassTube"_s;
        Notifier::self().tell({Notifier::News::NewVideo, v});
    });
    connect(now, &QPushButton::clicked, this, [this, now] {
        now->setEnabled(false);
        Notifier::self().check([now = QPointer(now), state = QPointer(m_notifyState)](int n, const QString &error) {
            if (now)
                now->setEnabled(true);
            if (state)
                state->setText(!error.isEmpty() ? error : n ? tr("%1 new").arg(n) : tr("Nothing new"));
        });
    });
}

void SettingsPage::addWatching()
{
    group(tr("Watching"));
    auto &playback = PlaybackCoordinator::self();
    auto *multiple = check(tr("Allow multiple videos to play at the same time"), playback.allowMultiple(),
                           [](bool on) { PlaybackCoordinator::self().setAllowMultiple(on); });
    connect(&playback, &PlaybackCoordinator::allowMultipleChanged, multiple, &QCheckBox::setChecked);
    setting(tr("Play the next video when one ends"), Settings::Player::autoplay);
    choice(tr("Wait before the next one"), {{tr("3 seconds"), 3.0}, {tr("6 seconds"), 6.0}, {tr("10 seconds"), 10.0}}, Settings::Player::countdown.get(),
           [](const QVariant &v) { Settings::Player::countdown.set(v.toDouble()); });
    setting(tr("Show the most replayed parts above the seek bar"), Settings::Player::replayHeat);
    check(tr("Screenshots: also get the best quality there is"), Screenshot::best(), [](bool v) { Screenshot::setBest(v); });
    choice(tr("When I leave a playing video"), {{tr("Picture in Picture"), u"pip"_s}, {tr("Only its sound goes on"), u"sound"_s}, {tr("Pause it"), u"pause"_s}},
           Settings::Player::whenLeft.get(), [](const QVariant &v) { Settings::Player::whenLeft.set(v.toString()); });
    check(tr("Play a silent preview when resting on a video"), CardPreview::wanted(), [](bool v) { CardPreview::setWanted(v); });
    check(tr("Show an arrow with transcript, comments and download on videos I point at"), CardMenu::wanted(), [](bool v) { CardMenu::setWanted(v); });
    setting(tr("Go to the next Short at the end"), Settings::Shorts::advance);
    setting(tr("Load the first Shorts before I open them"), Settings::Shorts::ahead);
    setting(tr("Open the tabs I had when I last closed GlassTube"), Settings::Look::restoreTabs);
    setting(tr("Animations"), Settings::Look::animations);
    setting(tr("Smooth scrolling with the mouse wheel"), Settings::Look::smoothScrolling);
    check(tr("Do not record what I watch on this computer"), Library::self().historyPaused(), [](bool v) { Library::self().setHistoryPaused(v); });
}

void SettingsPage::addSponsorBlock()
{
    group(u"SponsorBlock"_s);
    text(tr("Mark parts of a video with ; while watching, or from the player’s settings, SponsorBlock, “Submit and vote”. What you send is public; your "
            "name is optional."));
    auto *name = new QLineEdit(Settings::SponsorBlock::name.get());
    name->setPlaceholderText(tr("Shown on SponsorBlock’s leaderboard"));
    auto *nameBox = new QWidget;
    auto *nl = new QHBoxLayout(nameBox);
    nl->setContentsMargins(0, 0, 0, 0);
    auto *setName = new QPushButton(tr("Set"));
    nl->addWidget(name, 1);
    nl->addWidget(setName);
    row(tr("Your name"), nameBox);
    m_sponsorState = text({});
    m_sponsorState->hide();
    connect(setName, &QPushButton::clicked, this, [this, name, setName] {
        setName->setEnabled(false);
        SponsorContrib::setUsername(name->text(), setName, [this, name, setName](const QString &error) {
            setName->setEnabled(true);
            if (error.isEmpty())
                Settings::SponsorBlock::name.set(name->text().trimmed());
            m_sponsorState->setText(error.isEmpty() ? tr("Your name is set.") : error);
            m_sponsorState->show();
        });
    });
    addSponsorBlockButtons();
}

void SettingsPage::addSponsorBlockButtons()
{
    auto *stats = new QPushButton(tr("What I Have Given"));
    auto *idButton = new QPushButton(tr("My Private ID…"));
    buttons({stats, idButton});
    connect(stats, &QPushButton::clicked, this, [this, stats] {
        stats->setEnabled(false);
        SponsorContrib::stats(stats, [this, stats](const QJsonObject &o, const QString &error) {
            stats->setEnabled(true);
            m_sponsorState->show();
            if (!error.isEmpty()) {
                m_sponsorState->setText(error);
                return;
            }
            m_sponsorState->setText(contributionText(o));
        });
    });
    connect(idButton, &QPushButton::clicked, this, &SettingsPage::askPrivateId);
}

void SettingsPage::askPrivateId()
{
    bool ok = false;
    const QString now = SponsorContrib::privateId();
    const QString id = QInputDialog::getText(this, tr("SponsorBlock private ID"),
                                             tr("This is what your parts and votes are sent with. Keep it secret: whoever has it can act as you.\n"
                                                "To go on with the ID of the browser extension, paste it here (32 characters or more)."),
                                             QLineEdit::Normal, now, &ok);
    if (ok && id.trimmed() != now && !SponsorContrib::setPrivateId(id))
        QMessageBox::warning(this, tr("SponsorBlock private ID"), tr("That ID is too short; it must be 32 characters or more, without spaces."));
}

/// "12 parts sent · skipped 3,400 times · 5 h of other people's time saved · as Musab"
QString SettingsPage::contributionText(const QJsonObject &o)
{
    const int parts = o["segmentCount"_L1].toInt();
    const double minutes = o["minutesSaved"_L1].toDouble();
    return tr("%1 parts sent · skipped %2 times · %3 of other people’s time saved%4")
        .arg(parts)
        .arg(QLocale().toString(o["viewCount"_L1].toInteger()))
        .arg(Duration::words(minutes * 60))
        .arg(o["userName"_L1].toString().size() < 40 ? tr(" · as %1").arg(o["userName"_L1].toString()) : QString()); // the id itself when no name is set
}

void SettingsPage::addHome()
{
    group(tr("Home"));
    setting(tr("Continue watching"), Settings::Home::continueWatching);
    setting(tr("A row of Shorts"), Settings::Home::shortsRow);
    setting(tr("Picks from what I watch"), Settings::Home::picks);
    setting(tr("Something different"), Settings::Home::somethingDifferent);
}

void SettingsPage::addLook()
{
    group(tr("Look"));
    choice(tr("Card Size"), {{tr("Small"), 0.8}, {tr("Normal"), 1.0}, {tr("Large"), 1.25}, {tr("Very large"), 1.6}}, Metrics::cardScale(),
           [](const QVariant &v) {
               Metrics::setCardScale(v.toDouble());
               Q_EMIT CardSize::self().changed();
           });
}

/// Cookies for yt-dlp: the way past YouTube's "confirm you're not a bot" when it stops this computer's address.
void SettingsPage::addAccess()
{
    group(tr("YouTube Cookies"));
    text(tr("When YouTube answers “Sign in to confirm you’re not a bot”, yt-dlp can take YouTube’s cookies from a browser where you are signed "
            "in to YouTube. They stay on this computer and are only sent to YouTube."));
    auto *c = new QComboBox;
    c->addItem(tr("Off"), QString());
    const auto browsers = YouTube::cookieBrowsers();
    for (const auto &[name, spec] : browsers)
        c->addItem(tr("From %1").arg(name), QString(u"browser:"_s + spec));
    const QString now = Settings::Access::cookies.get();
    if (now.startsWith("file:"_L1))
        c->addItem(tr("From %1").arg(QFileInfo(now.mid(5)).fileName()), now);
    else if (!now.isEmpty() && c->findData(now) < 0)
        c->addItem(now.mid(now.indexOf(':'_L1) + 1), now); // written by hand in the settings file
    c->addItem(tr("From a cookies.txt File…"), u"file:"_s);
    c->setCurrentIndex(qMax(0, c->findData(now)));
    auto *state = text({});
    state->hide();
    connect(c, &QComboBox::activated, this, [this, c, state] {
        QString v = c->currentData().toString();
        if (v == "file:"_L1) {
            const QString f = QFileDialog::getOpenFileName(this, tr("YouTube Cookies"), QDir::homePath(), tr("Cookies (*.txt);;All files (*)"));
            if (f.isEmpty()) {
                c->setCurrentIndex(qMax(0, c->findData(Settings::Access::cookies.get())));
                return;
            }
            v = u"file:"_s + f;
            c->insertItem(c->count() - 1, tr("From %1").arg(QFileInfo(f).fileName()), v);
            c->setCurrentIndex(c->count() - 2);
        }
        Settings::Access::cookies.set(v);
        StreamResolver::self().restart();
        state->setText(v.isEmpty() ? tr("No cookies are used.") : tr("Used from the next video on. Videos open already keep what they had."));
        state->show();
    });
    row(tr("Cookies"), c);
}

void SettingsPage::addDownloads()
{
    group(tr("Downloads"));
    auto *folder = new QPushButton(Settings::Downloads::downloadFolder());
    row(tr("Folder"), folder);
    connect(folder, &QPushButton::clicked, this, [this, folder] {
        if (const QString d = QFileDialog::getExistingDirectory(this, tr("Download folder"), folder->text()); !d.isEmpty()) {
            Settings::Downloads::folder.set(d);
            folder->setText(d);
        }
    });
    choice(tr("At the same time"), {{u"1"_s, 1}, {u"2"_s, 2}, {u"3"_s, 3}, {u"4"_s, 4}, {u"6"_s, 6}}, Download::atOnce(),
           [](const QVariant &v) { Download::setAtOnce(v.toInt()); });
    check(tr("Keep the transcript of everything I watch"), Transcripts::automatic(), [](bool v) { Transcripts::setAutomatic(v); });
}

void SettingsPage::addDesktop()
{
    if (Files::installed())
        return; // the package put GlassTube in the menu
    group(tr("Desktop"));
    auto *menu = new QPushButton(QFileInfo::exists(Desktop::entryPath()) ? tr("Refresh the Entry in the Application Menu")
                                                                         : tr("Add GlassTube to the Application Menu"));
    m_col->addWidget(menu, 0, Qt::AlignLeft);
    connect(menu, &QPushButton::clicked, this, [menu] {
        Desktop::installEntry();
        menu->setText(tr("It Is in the Application Menu"));
    });
}

void SettingsPage::group(const QString &t)
{
    auto *h = heading(t, 1.15);
    h->setContentsMargins(0, m_col->count() ? 16 : 0, 0, 2);
    m_col->addWidget(h);
}
QLabel *SettingsPage::text(const QString &t)
{
    auto *l = new QLabel(t);
    l->setWordWrap(true);
    l->setForegroundRole(QPalette::PlaceholderText);
    m_col->addWidget(l);
    return l;
}
QCheckBox *SettingsPage::check(const QString &t, bool on, std::function<void(bool)> f)
{
    auto *c = new QCheckBox;
    auto *w = new QWidget; // a box whose words wrap
    auto *l = new QHBoxLayout(w);
    l->setContentsMargins(0, 2, 0, 2);
    l->addWidget(c, 0, Qt::AlignTop);
    auto *words = new QLabel(t);
    words->setWordWrap(true);
    words->setBuddy(c);
    l->addWidget(words, 1);
    c->setChecked(on);
    c->setAccessibleName(t);
    if (f)
        connect(c, &QCheckBox::toggled, this, f);
    m_col->addWidget(w);
    return c;
}
void SettingsPage::setting(const QString &t, const Setting<bool> &value)
{
    check(t, value.get(), [value](bool v) { value.set(v); });
}
void SettingsPage::row(const QString &t, QWidget *w)
{
    auto *r = new QWidget;
    auto *l = new QHBoxLayout(r);
    l->setContentsMargins(0, 2, 0, 2);
    auto *label = new QLabel(t);
    label->setWordWrap(true);
    label->setMinimumWidth(Metrics::px(110));
    l->addWidget(label);
    w->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    w->setMinimumWidth(80);
    l->addWidget(w, 1);
    m_col->addWidget(r);
}
void SettingsPage::choice(const QString &t, const QList<QPair<QString, QVariant>> &items, const QVariant &now, std::function<void(QVariant)> f)
{
    auto *c = new QComboBox;
    for (const auto &[n, v] : items)
        c->addItem(n, v);
    for (int i = 0; i < c->count(); ++i)
        if (now.typeId() == QMetaType::QString ? c->itemData(i).toString() == now.toString() : qAbs(c->itemData(i).toDouble() - now.toDouble()) < 0.05)
            c->setCurrentIndex(i);
    connect(c, &QComboBox::currentIndexChanged, this, [c, f] { f(c->currentData()); });
    row(t, c);
}

/// Buttons side by side, at the start of the line.
void SettingsPage::buttons(const QList<QPushButton *> &list)
{
    auto *line = new QWidget;
    auto *l = new QHBoxLayout(line);
    l->setContentsMargins(0, 0, 0, 0);
    for (auto *b : list)
        l->addWidget(b);
    l->addStretch();
    m_col->addWidget(line);
}

Page *createSettingsPage()
{
    return new SettingsPage;
}
