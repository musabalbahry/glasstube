// SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
// SPDX-License-Identifier: MIT

// The player's settings menu (the gear) and its captions part: PlayerOverlay's menus, kept apart from its drawing.
#include "media/VideoSurface.h"
#include "player/OverlayButton.h"
#include "player/PlayerOverlay.h"
#include "settings/Settings.h"
#include "sponsorblock/SponsorBlock.h"
#include "theme/Glyphs.h"

#include <QActionGroup>
#include <QLocale>
#include <QMenu>
#include <QPainter>

using namespace Qt::StringLiterals;

namespace
{
/// One checkable item of an exclusive group.
QAction *addChoice(QMenu *menu, QActionGroup *group, const QString &text, bool checked)
{
    QAction *a = menu->addAction(text);
    a->setCheckable(true);
    a->setChecked(checked);
    group->addAction(a);
    return a;
}

QIcon colorDot(const QColor &c)
{
    QPixmap dot(16, 16);
    dot.fill(Qt::transparent);
    QPainter p(&dot);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawEllipse(3, 3, 10, 10);
    return QIcon(dot);
}
}

void PlayerOverlay::openSettings()
{
    auto *m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    addHiddenButtons(m);
    addPlaybackItems(m);
    m->addSeparator();
    QAction *how
        = m->addAction(m_video->gpuDecoder().isEmpty() ? tr("Decoded by the processor · %1").arg(m_video->videoFacts())
                                                       : tr("Decoded by the graphics card (%1) · %2").arg(m_video->gpuDecoder(), m_video->videoFacts()));
    how->setEnabled(false);
    m->addSeparator();
    addSponsorBlockMenu(m->addMenu(tr("SponsorBlock")));
    addDislikesToggle(m);
    m_menuOpen = true; // the controls stay while it is open
    connect(m, &QMenu::aboutToHide, this, [this] {
        m_menuOpen = false;
        wake();
    });
    const QPoint at = m_gear->mapToGlobal(QPoint(m_gear->width(), 0));
    const QSize s = m->sizeHint();
    m->popup(at - QPoint(s.width(), s.height() + 4));
}

/// Whatever did not fit in the bar is still one click away.
void PlayerOverlay::addHiddenButtons(QMenu *m)
{
    const auto missing = [&](OverlayButton *b, const QString &text, const QIcon &icon) {
        if (!b->isVisible())
            connect(m->addAction(icon, text), &QAction::triggered, b, &QAbstractButton::click);
    };
    missing(m_prev, tr("Previous Video"), Glyphs::theme("media-skip-backward"));
    missing(m_next, tr("Next Video"), Glyphs::theme("media-skip-forward"));
    if (!m_isFull) {
        missing(m_theater, m_isTheater ? tr("Default view") : tr("Theater Mode"), Glyphs::icon(Glyphs::Theater));
        missing(m_pip, tr("Picture in Picture"), Glyphs::icon(Glyphs::Pip));
    }
    if (!m_isPip) {
        missing(m_note, tr("Write a note here"), Glyphs::theme("document-edit"));
        missing(m_lookButton, tr("Zoom and colors"), Glyphs::theme("adjustlevels", "color-management"));
    }
    missing(m_shot, tr("Save a screenshot"), Glyphs::theme("camera-photo", "insert-image"));
    missing(m_auto, m_autoplay ? tr("Turn autoplay off") : tr("Turn autoplay on"), Glyphs::theme("media-playlist-normal"));
    if (!m->isEmpty())
        m->addSeparator();
}

void PlayerOverlay::addPlaybackItems(QMenu *m)
{
    QAction *heat = m->addAction(tr("Most replayed"));
    heat->setCheckable(true);
    heat->setChecked(Settings::Player::replayHeat.get());
    heat->setEnabled(!m_heat.isEmpty());
    connect(heat, &QAction::toggled, this, [this](bool on) {
        Settings::Player::replayHeat.set(on);
        update();
    });
    addSpeedMenu(m->addMenu(Glyphs::theme("speedometer"), tr("Playback speed")));
    addQualityMenu(m->addMenu(Glyphs::theme("video-display"), tr("Quality")));
    captionMenu(m->addMenu(Glyphs::icon(Glyphs::Captions), tr("Captions")));
    QAction *loop = m->addAction(Glyphs::theme("media-playlist-repeat"), tr("Loop"));
    loop->setCheckable(true);
    loop->setChecked(m_video->looping());
    connect(loop, &QAction::toggled, m_video, &VideoSurface::setLooping);
    if (!m_isFull)
        connect(m->addAction(Glyphs::theme("sidebar-show-right", "view-right-new"), tr("Show or hide the side panel (F10)")), &QAction::triggered, this,
                &PlayerOverlay::panelRequested);
}

void PlayerOverlay::addSpeedMenu(QMenu *speed)
{
    auto *group = new QActionGroup(speed);
    for (double s = 0.25; s <= 2.0; s += 0.25) {
        QAction *a = addChoice(speed, group, s == 1 ? tr("Normal") : u"%1×"_s.arg(s), qFuzzyCompare(s, m_video->speed()));
        connect(a, &QAction::triggered, m_video, [v = m_video, s] { v->setSpeed(s); });
    }
}

void PlayerOverlay::addQualityMenu(QMenu *quality)
{
    quality->setEnabled(!m_heights.isEmpty());
    auto *group = new QActionGroup(quality);
    QList<int> heights = m_heights;
    heights.prepend(0); // 0: the best there is
    // When this window shows HDR, the sizes that come as HDR say so, as on youtube.com:
    // choosing one of them is choosing HDR.
    const bool hdrShown = !m_hdrHeights.isEmpty() && VideoSurface::hdrPossible(m_video);
    for (int h : std::as_const(heights)) {
        const bool hdr = hdrShown && (h == 0 ? m_hdrHeights.contains(m_heights.first()) : m_hdrHeights.contains(h));
        // As on youtube.com: "1080p60" when it is smoother than the usual 24 to 30 frames a second, else "1080p".
        const QString size = m_fps.value(h) >= 48 ? u"%1p%2"_s.arg(h).arg(m_fps.value(h)) : u"%1p"_s.arg(h);
        QString name = h == 0 ? tr("Best") : h >= 2160 ? tr("%1 (4K)").arg(size) : size;
        if (hdr)
            name = h == 0 ? tr("Best (HDR)") : h >= 2160 ? tr("%1 HDR (4K)").arg(size) : tr("%1 HDR").arg(size);
        QAction *a = addChoice(quality, group, name, h == m_video->maxHeight());
        connect(a, &QAction::triggered, m_video, [v = m_video, h] {
            Settings::Player::quality.set(h); // kept for the next videos
            v->setMaxHeight(h);
        });
    }
}

void PlayerOverlay::addSponsorBlockMenu(QMenu *sb)
{
    QAction *on = sb->addAction(tr("Use SponsorBlock"));
    on->setCheckable(true);
    on->setChecked(SponsorBlock::enabled());
    connect(on, &QAction::toggled, this, [this](bool v) {
        SponsorBlock::setEnabled(v);
        Q_EMIT sponsorSettingsChanged();
    });
    connect(sb->addAction(Glyphs::theme("list-add"), tr("Mark a part here\t;")), &QAction::triggered, this, &PlayerOverlay::markRequested);
    connect(sb->addAction(Glyphs::theme("document-send", "mail-send"), tr("Submit and vote…")), &QAction::triggered, this, &PlayerOverlay::segmentsRequested);
    sb->addSeparator();
    for (const auto &c : SponsorBlock::categories()) {
        QMenu *cm = sb->addMenu(colorDot(c.color), c.name);
        cm->setEnabled(SponsorBlock::enabled());
        addSponsorActions(cm, c.id);
    }
}

/// What to do with the parts of one category.
void PlayerOverlay::addSponsorActions(QMenu *cm, const QString &category)
{
    auto *group = new QActionGroup(cm);
    const std::pair<SponsorBlock::Action, QString> choices[] = {{SponsorBlock::Skip, tr("Skip automatically")},
                                                                {SponsorBlock::Ask, tr("Show a skip button")},
                                                                {SponsorBlock::Mark, tr("Only show on the seek bar")},
                                                                {SponsorBlock::Off, tr("Ignore")}};
    for (const auto &[act, text] : choices) {
        if (category == "poi_highlight"_L1 && act == SponsorBlock::Skip)
            continue; // a highlight is a moment to jump to, not a part to skip
        QAction *a = addChoice(cm, group, text, SponsorBlock::action(category) == act);
        connect(a, &QAction::triggered, this, [this, category, act] {
            SponsorBlock::setAction(category, act);
            Q_EMIT sponsorSettingsChanged();
        });
    }
}

void PlayerOverlay::addDislikesToggle(QMenu *m)
{
    QAction *ryd = m->addAction(Glyphs::icon(Glyphs::ThumbDown), tr("Show dislikes"));
    ryd->setToolTip(tr("Estimates from Return YouTube Dislike"));
    ryd->setCheckable(true);
    ryd->setChecked(Settings::Player::dislikes.get());
    connect(ryd, &QAction::toggled, this, [this](bool v) {
        Settings::Player::dislikes.set(v);
        Q_EMIT dislikeSettingChanged();
    });
}

// ---------------------------------------------------------------- captions

void PlayerOverlay::captionMenu(QMenu *m)
{
    m->setEnabled(m_video->hasSubtitles());
    QAction *on = m->addAction(tr("Show Captions"));
    on->setCheckable(true);
    on->setChecked(m_video->subtitles());
    connect(on, &QAction::toggled, m_video, &VideoSurface::setSubtitles);
    addCaptionLanguages(m->addMenu(tr("Language")));
    addOwnCaptionLooks(m);
}

void PlayerOverlay::addCaptionLanguages(QMenu *lang)
{
    lang->setEnabled(m_tracks.size() > 1);
    auto *group = new QActionGroup(lang);
    for (auto it = m_tracks.cbegin(); it != m_tracks.cend(); ++it) {
        QAction *a = addChoice(lang, group, it.value(), it.key() == m_track);
        connect(a, &QAction::triggered, this, [this, code = it.key()] { Q_EMIT captionTrackRequested(code); });
    }
    if (m_track.isEmpty())
        return;
    lang->setEnabled(true);
    addAutoTranslate(lang->addMenu(tr("Auto-translate")));
}

/// What YouTube's own "Auto-translate" offers. A track "en>fr" is the English captions in French.
void PlayerOverlay::addAutoTranslate(QMenu *menu)
{
    static const char *const codes[] = {"ar", "bn", "de", "en", "es", "fa", "fil", "fr", "hi", "id", "it", "ja", "ko",      "ml",
                                        "ms", "nl", "pl", "pt", "ru", "sw", "ta",  "th", "tr", "uk", "ur", "vi", "zh-Hans", "zh-Hant"};
    QMap<QString, QString> names; // by name, so the list reads in order
    for (const char *c : codes)
        names.insert(QLocale(QString::fromLatin1(c).replace('-'_L1, '_'_L1)).nativeLanguageName()
                         + (QLatin1String(c) == "zh-Hant"_L1 ? u" (繁體)"_s : QString()),
                     QString::fromLatin1(c));
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        QAction *a = menu->addAction(it.key());
        a->setCheckable(true);
        a->setChecked(m_track.section('>'_L1, 1) == it.value());
        connect(a, &QAction::triggered, this, [this, to = it.value()] { Q_EMIT captionTrackRequested(m_track.section('>'_L1, 0, 0) + '>'_L1 + to); });
    }
}

/// A submenu of choices that each change our own caption look.
void PlayerOverlay::addLookChoices(QMenu *m, const QString &title, const QList<QPair<QString, std::function<void(CaptionStyle &)>>> &list,
                                   const std::function<bool(int)> &checked)
{
    QMenu *sub = m->addMenu(title);
    auto *group = new QActionGroup(sub);
    for (qsizetype i = 0; i < list.size(); ++i) {
        QAction *a = addChoice(sub, group, list[i].first, checked(int(i)));
        connect(a, &QAction::triggered, this, [this, f = list[i].second] {
            f(m_captions.style());
            m_captions.style().save();
            update();
        });
    }
}

void PlayerOverlay::addLookToggle(QMenu *m, const QString &text, bool CaptionStyle::*field)
{
    QAction *a = m->addAction(text);
    a->setCheckable(true);
    a->setChecked(m_captions.style().*field);
    connect(a, &QAction::toggled, this, [this, field](bool v) {
        m_captions.style().*field = v;
        m_captions.style().save();
        update();
    });
}

void PlayerOverlay::addOwnCaptionLooks(QMenu *m)
{
    const CaptionStyle now = m_captions.style();
    addLookChoices(m, tr("Style"),
                   {{tr("Glass"), [](CaptionStyle &s) { s.back = CaptionStyle::Glass; }},
                    {tr("Solid"), [](CaptionStyle &s) { s.back = CaptionStyle::Box; }},
                    {tr("Outline"), [](CaptionStyle &s) { s.back = CaptionStyle::Outline; }},
                    {tr("YouTube"), [](CaptionStyle &s) { s.back = CaptionStyle::YouTube; }}},
                   [now](int i) { return int(now.back) == i; });
    static const double sizes[] = {0.75, 1, 1.3, 1.7};
    addLookChoices(m, tr("Size"),
                   {{tr("Small"), [](CaptionStyle &s) { s.scale = 0.75; }},
                    {tr("Medium"), [](CaptionStyle &s) { s.scale = 1; }},
                    {tr("Large"), [](CaptionStyle &s) { s.scale = 1.3; }},
                    {tr("Very large"), [](CaptionStyle &s) { s.scale = 1.7; }}},
                   [now](int i) { return qFuzzyCompare(sizes[i], now.scale); });
    static const char *const colors[] = {"#ffffff", "#ffe66d", "#9be8ff", "#b8f2a6"};
    addLookChoices(m, tr("Color"),
                   {{tr("White"), [](CaptionStyle &s) { s.color = QColor(u"#ffffff"_s); }},
                    {tr("Yellow"), [](CaptionStyle &s) { s.color = QColor(u"#ffe66d"_s); }},
                    {tr("Sky"), [](CaptionStyle &s) { s.color = QColor(u"#9be8ff"_s); }},
                    {tr("Mint"), [](CaptionStyle &s) { s.color = QColor(u"#b8f2a6"_s); }}},
                   [now](int i) { return now.color == QColor(QLatin1String(colors[i])); });
    addLookToggle(m, tr("Show designed captions as designed"), &CaptionStyle::authored);
    captionOptions(m->addMenu(tr("Options (as on YouTube)")));
    m->addSeparator();
    addLookToggle(m, tr("Light up words as they are said"), &CaptionStyle::words);
    addLookToggle(m, tr("Bold"), &CaptionStyle::bold);
    connect(m->addAction(tr("Reset Position")), &QAction::triggered, this, [this] {
        m_captions.style().place = CaptionStyle().place;
        m_captions.style().save();
        update();
    });
}

// ---------------------------------------------------------------- youtube.com's caption options

/// A submenu of youtube.com's caption options; they apply wherever captions are drawn its way.
void PlayerOverlay::addOverrideChoices(QMenu *m, const QString &title, const OverrideItems &items,
                                       const std::function<bool(const CaptionOverrides &, int)> &checked)
{
    const CaptionOverrides now = m_captions.overrides();
    QMenu *sub = m->addMenu(title);
    auto *group = new QActionGroup(sub);
    for (qsizetype i = 0; i < items.size(); ++i) {
        QAction *a = addChoice(sub, group, items[i].first, checked(now, int(i)));
        connect(a, &QAction::triggered, this, [this, f = items[i].second] {
            f(m_captions.overrides());
            m_captions.overridesChanged();
            update();
        });
    }
}

void PlayerOverlay::addOverrideColor(QMenu *m, const QString &title, QColor CaptionOverrides::*field)
{
    static const QColor colors[] = {{}, Qt::white, Qt::yellow, Qt::green, Qt::cyan, Qt::blue, Qt::magenta, Qt::red, Qt::black};
    const QStringList names {tr("As the video has it"), tr("White"), tr("Yellow"), tr("Green"), tr("Cyan"), tr("Blue"), tr("Magenta"), tr("Red"), tr("Black")};
    OverrideItems items;
    for (int i = 0; i < 9; ++i)
        items << qMakePair(names[i], std::function<void(CaptionOverrides &)>([i, field](CaptionOverrides &o) { o.*field = colors[i]; }));
    addOverrideChoices(m, title, items, [field](const CaptionOverrides &o, int i) {
        return i ? (o.*field).isValid() && (o.*field).rgb() == colors[i].rgb() : !(o.*field).isValid();
    });
}

void PlayerOverlay::addOverrideOpacity(QMenu *m, const QString &title, double CaptionOverrides::*field)
{
    static const double parts[] = {-1, 0, 0.25, 0.5, 0.75, 1};
    OverrideItems items;
    for (int i = 0; i < 6; ++i)
        items << qMakePair(i ? u"%1 %"_s.arg(int(parts[i] * 100)) : tr("As the video has it"),
                           std::function<void(CaptionOverrides &)>([i, field](CaptionOverrides &o) { o.*field = parts[i]; }));
    addOverrideChoices(m, title, items, [field](const CaptionOverrides &o, int i) { return qAbs(o.*field - parts[i]) < 0.01; });
}

void PlayerOverlay::addOverrideFonts(QMenu *m)
{
    OverrideItems fonts {{tr("As the video has it"), [](CaptionOverrides &o) { o.font = 0; }}};
    const std::pair<QString, int> families[]
        = {{tr("Monospaced serif"), 1}, {tr("Proportional serif"), 2}, {tr("Monospaced sans-serif"), 3}, {tr("Proportional sans-serif"), 4}, {tr("Casual"), 5},
           {tr("Cursive"), 6},          {tr("Small capitals"), 7}};
    for (const auto &[name, v] : families)
        fonts << qMakePair(name, std::function<void(CaptionOverrides &)>([v = v](CaptionOverrides &o) { o.font = v; }));
    addOverrideChoices(m, tr("Font family"), fonts, [](const CaptionOverrides &o, int i) { return o.font == i; });
    OverrideItems sizes;
    static const double s[] = {0.5, 0.75, 1, 1.5, 2, 3, 4};
    for (int i = 0; i < 7; ++i)
        sizes << qMakePair(u"%1 %"_s.arg(int(s[i] * 100)), std::function<void(CaptionOverrides &)>([i](CaptionOverrides &o) { o.size = s[i]; }));
    addOverrideChoices(m, tr("Font size"), sizes, [](const CaptionOverrides &o, int i) { return qFuzzyCompare(o.size, s[i]); });
}

void PlayerOverlay::captionOptions(QMenu *m)
{
    addOverrideFonts(m);
    addOverrideColor(m, tr("Font color"), &CaptionOverrides::ink);
    addOverrideOpacity(m, tr("Font opacity"), &CaptionOverrides::inkAlpha);
    addOverrideColor(m, tr("Background color"), &CaptionOverrides::back);
    addOverrideOpacity(m, tr("Background opacity"), &CaptionOverrides::backAlpha);
    addOverrideColor(m, tr("Window color"), &CaptionOverrides::window);
    addOverrideOpacity(m, tr("Window opacity"), &CaptionOverrides::windowAlpha);
    static const int edges[] = {-1, 0, 4, 2, 1, 3}; // youtube.com's order; the numbers are timedtext's
    addOverrideChoices(m, tr("Character edge style"),
                       {{tr("As the video has it"), [](CaptionOverrides &o) { o.edge = -1; }},
                        {tr("None"), [](CaptionOverrides &o) { o.edge = 0; }},
                        {tr("Drop shadow"), [](CaptionOverrides &o) { o.edge = 4; }},
                        {tr("Raised"), [](CaptionOverrides &o) { o.edge = 2; }},
                        {tr("Depressed"), [](CaptionOverrides &o) { o.edge = 1; }},
                        {tr("Outline"), [](CaptionOverrides &o) { o.edge = 3; }}},
                       [](const CaptionOverrides &o, int i) { return o.edge == edges[i]; });
    m->addSeparator();
    QAction *reset = m->addAction(tr("Reset"));
    reset->setEnabled(m_captions.overrides().any());
    connect(reset, &QAction::triggered, this, [this] {
        m_captions.overrides() = {};
        m_captions.overridesChanged();
        update();
    });
}
