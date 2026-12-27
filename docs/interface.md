# Windows, tabs and pages

How the window is put together, from the shell around everything to a single card. The overview of where things
are is in [architecture](architecture.md); this page follows the pieces in the order you meet them.

## The window

`MainWindow` (`src/app/`) is one `QMainWindow`: a toolbar (back, forward, refresh, the sidebar, search, the bell,
the main menu), a tab bar, and a `Shell` holding the sidebar and the current tab. It owns the keyboard shortcuts (see the
keyboard reference), the glass ([glass, theme and motion](rendering.md)), drag and drop of links, and the desktop
integration ([MPRIS, notifications, one instance](desktop.md)).

`Shell` lays out the sidebar and the content for the window's width class. The sidebar is **full**, **icons only**,
**hidden**, or a **drawer** over the content, as you left it at that width (`sidebar/<class>`). Theater and full
screen hide it.

## Tabs

Each tab is a `TabPage` with its own back and forward history. A place in that history is either a **section**,
named by a string, or a **video**.

- Section pages are made once per tab, the first time they are opened, and kept (`TabPage::m_sections`). Going
  back is instant and finds the page as it was, scrolled where it was. **Refresh** makes the page anew; signing in
  to another account drops them all.
- A tab's **watch page** is made the first time a video opens in it and reused for every later video, so the
  player is never torn down between videos.
- Leaving a playing video for a section does what `player/leave` says: float it in picture in picture (the
  default), keep only its sound, or pause. A paused video's last picture flies back into its card, if the card is
  in sight.
- A tab restored at start, or a video opened in the background, is **asleep**: it knows its video but starts
  nothing until you look at it.

## Pages and sections

`Page` (`src/pages/Page.h`) is the base of everything the sidebar opens: a title, actions in the header, and a
body, on a glass layer. `PageFactory` turns a section name into a page:

| Name | Page |
|---|---|
| `Home`, `Explore`, `Subscriptions`, `Channels`, `Notifications`, `Playlists`, `History` | The account's feeds and lists, through the engine |
| `Shorts` | The Shorts player |
| `Queue`, `Downloads`, `Transcripts`, `Comments`, `Notes`, `Settings` | What is kept on this computer |
| `Search:<words>` | A YouTube search, with its filters |
| `Channel:<id>\|<name>` | A channel: banner, picture and its tabs |
| `Playlist:<name>` | A playlist on this computer |
| `List:<id>` | A YouTube playlist or mix |

`--screen` on the [command line](command-line.md) takes the same names.

Most YouTube pages are a `FeedPage`: it asks the engine for a section, shows groups of videos as they arrive,
asks for more with the continuation key as you scroll, and has the loading, empty, error and signed-out states
in one place. **Home** (`LiveHomePage`) adds rows of its own around YouTube's: Continue watching (from
`library.json`), Shorts, picks from what was watched here ("Because you watched …"), and Something different, each
of which can be turned off under `home/`.

## Cards

Every list of videos is a `VideoView`: a `QListView` with a `VideoModel` and a `VideoDelegate` that paints grid
cards or compact rows (picture on the left, as in Next, Queue and Chapters). It is a list view, not a widget per
card, so a feed of hundreds stays light. On top of it:

- **Previews** (`CardPreview`): resting on a card plays the real video in it, silently, one card at a time, at
  480p. Moving along the card's lower edge scrubs it, and opening it continues from where the preview got to.
  Turned off with `look/previews`.
- **The card menu** (`CardMenu`): the small arrow on the card under the pointer drops down what can be done
  without opening the video, such as its transcript, its comments or a download (`look/cardMenu`).
- **Dragging** a card to a new place, in a list that can be reordered such as the queue or a playlist
  (`CardDrop`).
- Pictures load and scale off the main thread (`Thumbnails`), and are kept on disk for next time.

## Folders

A playlist, someone's picture, or what is said in and about a video (its transcript and comments) can open as a
**folder** (`src/folders/`): a window that grows out of what was clicked and lies over the page, which stays where it was underneath. Back
closes it. Choosing a video in a playlist folder makes the playlist the queue.

## The watch page

`WatchPage` (`src/watch/`) is the video and its information on the left, and a tabbed panel on the right: Next,
Chapters, Transcript, Notes, Queue, and Comments or live chat. In a narrow window the panel moves below.

- **Ultrawide** windows (2200 px or more, and at least twice as wide as tall) are laid out from the video's height:
  the video as tall as the page allows, its information exactly under it, the panels in what is left. Cards are
  larger there, and list rows stand side by side.
- The edges between the video, its information and the panels can be **dragged**; a double click resets them.
- The button beside the panel tabs opens the shown panel **in a window of its own** (`PanelWindow`, which holds the
  panel itself). Closing that window puts it back.
- **Theater** widens the video over both columns, and the panels share the room below it
  (`player/theaterShare`); **full screen** leaves only the video.
- The video surface is **never reparented** within the window when the layout changes, so playback never stops
  for a layout change. It only moves out for picture in picture.
- Everything about the video arrives separately and fills in as it does ([playback](playback.md)): the streams,
  the engine's details (likes, comments key, what comes next), captions and chapters from yt-dlp, SponsorBlock's
  parts, the dislike count. Answers for a video that is no longer showing are dropped.

## Shorts

The Shorts page (`src/shorts/`) is a player of its own, not a list. `ShortsView` shows one Short at a time with the
next one peeking in; everything moves on springs, and the comments slide in beside the Short when the window has
room (`shorts/comments`). The whole list can also be shown as a grid of cards, the one playing marked, so a
click goes straight to any Short instead of scrolling through each.

Two arrows above the buttons go to the previous and next Short. Where the grid shows, the edge between it and the
comments can be dragged, and the comments can be opened in a window of their own.

`ShortsPool` keeps Shorts ready before they are asked for: from your subscriptions or the recommended feed
(`shorts/source`), with the first seconds of the first few already fetched (`shorts/ahead`). Each Short is a
`ShortCell` with a video surface of its own, asking for the smallest picture that is sharp at the width it is
shown.
