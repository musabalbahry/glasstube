# Settings and files

Everything GlassTube keeps is in three places, in plain files you can read, back up or delete.

| Where | What |
|---|---|
| `~/.config/glasstube/glasstube.ini` | Settings: everything in the Configure GlassTube dialog (Ctrl+Shift+,) and the player's menus, and how windows and panels were left. |
| `~/.local/share/glasstube/` | What you made: `library.json` (queue, history, playlists, where each video was left, downloads), `notes.json`, `transcripts/`, `comments/` (saved comment sections), `engine/` (the sign-in; readable by you only), `notifier.json` (what was already announced). |
| `~/.cache/glasstube/` | What can be fetched again: pictures (`images/`, at most 200 MB), the engine's cache, channel pictures and ids, screenshots being made. Safe to delete. |

Screenshots go to `~/Pictures/GlassTube` unless another folder is chosen; downloads to `~/Videos` unless
another is chosen.

Made-up content (`--sample`) keeps its transcripts and comments apart (`transcripts-sample`,
`comments-sample`), so trying things never mixes with what you kept.

## Every setting

`src/settings/Settings.h` lists each setting with its key in `glasstube.ini`, its type, its default and a
comment, grouped as the Configure GlassTube dialog groups them: Player, Captions, Downloads, Look, Home, Notes,
Notifications, Screenshots, Shorts, SponsorBlock, Transcripts, and the choices of the dialog that saves
comments. Removing a line from `glasstube.ini` returns that setting to its default.

A few are worth knowing about:

- `player/leave` (`pip`, `sound` or `pause`): what happens to a playing video when you leave its page.
- `player/allowMultiplePlayback` (on by default): **Allow multiple videos to play at the same time** under
  **Watching**. When off, starting or resuming a video pauses the others, including videos that are still loading.
- `look/glass`: how much of the desktop shows through, 0 to 100.
- `sponsorblock/userID`: the private id your SponsorBlock parts and votes are sent with. Keep it to
  yourself; paste the browser extension's here to go on as the same person.
- `notify/on`: the background notification service. Turning it on in Settings installs a small systemd
  user service (`glasstube-notify.service`); turning it off removes it.
