# Playback

From a click on a card to a frame on screen, a video passes through four parts:

1. **`StreamResolver`** (`src/youtube/`) asks yt-dlp where the video's streams are and remembers the answer.
2. It chooses one picture stream and one sound stream for the size being shown.
3. **`MediaCache`** (`src/media/`) fetches those streams in pieces, ahead of time, and hands them to mpv.
4. **`VideoSurface`** (`src/media/`) runs libmpv and draws its frames into the window with OpenGL.

`WatchPage::startStream` (`src/watch/WatchPage.cpp`) ties them together. Shorts (`ShortCell`) and the silent
previews on cards (`CardPreview`) use the same path with smaller pictures.

## Finding the streams: a long-lived yt-dlp

Starting yt-dlp for each video costs seconds before it does anything: Python starting, yt-dlp importing, and
YouTube's player script being fetched and its signature code solved. GlassTube pays that once.
`src/youtube/resolver_worker.py` runs for the whole session:

```sh
python3 -I resolver_worker.py /path/to/yt-dlp
```

It imports the yt-dlp that is installed (the zipapp is importable as a Python path), so updating yt-dlp updates
GlassTube's lookups too. If that yt-dlp cannot be imported, a compiled build for example, the worker says so and
`StreamResolver` falls back to running `yt-dlp` as a program for each video.

### The protocol

One JSON object per line each way, on stdin and stdout. Nothing else may write to stdout, so the worker points
Python's `sys.stdout` at stderr.

| Direction | Line | Meaning |
|---|---|---|
| out | `{"ready":"2026.11.20"}` | Started; the yt-dlp version |
| out | `{"fatal":"…"}` | yt-dlp could not be imported; the worker exits |
| in | `{"warm":true}` | Look one video up now, so the player script and signature solver are ready before the first click |
| in | `{"id":7,"video":"aqz-KE-bpKQ","urgent":true}` | Look a video up. `urgent` for what was clicked; without it, it is a guess at what comes next |
| out | `{"id":7,"result":{…}}` | The answer: details and formats (below) |
| out | `{"id":7,"error":"…"}` | yt-dlp's error, shortened |

Asking for a video that is already waiting only adds the id to its answer; asking for it urgently moves it to
the front. Three threads do the work: one only ever takes urgent requests, so a click never waits behind
guesses, and two take both.

Each lookup first tries one fast client (`player_client=visionos`, HLS and translated subtitles skipped), which
has every format and answers about twice as fast as asking several. If that gives no usable formats, a full
lookup with yt-dlp's defaults follows.

The answer keeps only what GlassTube uses: id, title, channel, duration, counts, upload date, description,
chapters, the "most replayed" heat map, live status, subtitles and automatic captions (WebVTT addresses only)
and, for each format, its address, codecs, size, frame rate, bit rates, language, dynamic range and the HTTP
headers it must be fetched with.

### Remembering answers, and working ahead

- An answer is kept until its stream addresses expire: the `expire` in the addresses, less ten minutes, and at most
  three hours. For a live stream, one minute. At most 200 answers are kept.
- While a video plays, the next one in line is looked up ahead (`prefetch`), and its first seconds fetched too
  (`prefetchMedia`). Guesses are limited to 18 a minute, 30 for Shorts.
- When YouTube pushes back ("not a bot", HTTP 429), guessing stops for fifteen minutes. Only what you click is
  looked up.

## Choosing a picture and a sound

`StreamResolver::streams(info, maxHeight)` picks among the formats that can be fetched over HTTPS:

- **Picture**: not larger than the size asked for, measured on the short side, so a 1080 × 1920 Short counts as
  1080p. Then the larger, then the higher frame rate, then the newer codec: AV1 over VP9 over H.264. Of an HDR
  video YouTube has an SDR and an HDR version in every size. The SDR one is taken, since HDR looks washed out when
  it is mapped down, unless the picture will be shown as HDR (see [HDR](#hdr)): then `preferHdr` is passed and the
  HDR one is taken. A larger SDR picture is never given up for a smaller HDR one.
- **Sound**: the video's own language first; "DRC" (dynamic range compressed) tracks last, since they flatten the
  sound; then the higher bit rate.
- Separate picture and sound are preferred, both served from `MediaCache`. A format with both is used only when
  there is no separate pair. With neither (a live stream, or something only yt-dlp knows how to play), mpv is
  given the watch address and plays it with its own yt-dlp hook.

The size asked for is 1080 unless you pick another quality in the player. A Short asks for the smallest picture
that is still sharp at the width it is shown, so it starts several times sooner. A card preview asks for 480.

If mpv cannot open an address (refused or expired), the page forgets the answer and looks the video up again, up
to twice. After that it hands mpv the watch address and lets mpv's yt-dlp try.

## The media cache

mpv's own network reading fetches one range at a time, in order. `MediaCache` sits between YouTube and mpv
instead:

- Streams are fetched in **256 KiB pieces**, up to **six at once**, with four priorities: what mpv is reading now,
  what comes right after it, what will probably be wanted (a seek being dragged to, the next video's start), and
  idle guesses.
- It reads each stream's **index**: the `sidx` box of an MP4, the `Cues` of a WebM. With it, the bytes for any
  moment are known before mpv asks for them. Resting the pointer on the seek bar for 70 ms, or on a chapter,
  fetches that moment before you click (`prepareSeek`), and the next video's header, index and first segment are
  fetched while this one plays (`prepareStart`).
- What was fetched is kept, up to **512 MiB** in all, so seeking back needs no network. Over that, the stream
  untouched for longest gives up pieces first, from its end, so its beginning stays. Leaving Shorts drops what
  was fetched only in case (`dropGuesses`).
- mpv reads it through a stream protocol registered with libmpv: a stream known to the cache has an address
  `gt://…`, and mpv's reads and seeks become calls on mpv's threads into `MediaCache::read` and `seekTo`.

The network side runs on a thread of its own, so a busy window never slows a download.

## mpv

`VideoSurface::start` creates mpv with these options:

| Option | Value | Why |
|---|---|---|
| `vo` | `libmpv` | GlassTube draws the frames itself (below) |
| `hwdec` | `nvdec,vaapi,nvdec-copy,vaapi-copy` | Decode on the graphics card where it can, NVIDIA first, then VA-API; the processor otherwise |
| `hwdec-codecs` | `all` | Including AV1 and VP9 |
| `keep-open` | `yes` | The last frame stays at the end, under the end screen |
| `cache`, `demuxer-max-bytes`, `demuxer-max-back-bytes`, `cache-secs` | `yes`, `150MiB`, `50MiB`, `90` | Read up to 90 seconds ahead, keep some behind for seeking back |
| `cache-pause-wait` | `0.3` | Resume quickly after running out |
| `sub-visibility`, `sid` | `no` | Captions are drawn by GlassTube (`src/captions/`), not by mpv |
| `osd-level` | `0` | Controls are GlassTube's own |
| `ytdl` | `yes` | For the fallback above |

The player's settings menu says who decodes, "Decoded by the graphics card (nvdec)" or "by the processor", and
what: codec, size, frame rate.

Zoom, panning and the picture's colors are mpv properties (`video-zoom`, `video-pan-x`/`-y`, `contrast`,
`brightness`, `saturation`, `gamma`, `hue`), so they cost nothing extra. Speed is mpv's `speed`.

## Drawing the picture

`VideoSurface` is a `QOpenGLWidget`. mpv renders each frame through its render API (`mpv_render_context`) into a
framebuffer, which is then drawn into the widget with a small shader that rounds its corners. It is always opaque,
even when the window around it is translucent glass, so the desktop never shows through a dark scene.

mpv is only created the first time a surface is shown. A tab opened in the background costs nothing until it is
visited.

Several videos can play at once: one per tab, a Short, a preview. A video playing in a hidden tab stops
decoding its picture and keeps its sound, freeing resources for the visible page
(`MainWindow::limitDecoding`). The current tab and picture in picture always decode.

A screenshot (`S`) saves the decoded picture without anything drawn over it. With **best quality** on (the
default), the same moment is then fetched again in the best quality there is and saved from that.

## HDR

An HDR video is shown as HDR when the "HDR videos" setting allows it (`player/hdr`: `auto`, `on`, `off`) and, on
`auto`, the screen the window is on is in HDR mode. `VideoSurface::hdrPossible()` answers that before a stream is
chosen; the watch page passes it to `StreamResolver::streams()` as `preferHdr` and tells the surface with
`setHdrOutput()`. Card previews, Shorts and screenshots always take the SDR version.

**Is the screen in HDR mode?** Qt cannot say, so `HdrScreen::of()` asks the compositor over the Wayland color
management protocol (`wp_color_management_v1`) for the screen's luminances. In HDR mode the brightest a screen shows
is well above its plain white (KWin: 980 and 191 nits); in SDR mode the two are equal (200 and 200). The same number
is given to mpv as `target-peak`, so that it maps brighter parts of a video down to what the screen can show.

**Showing it.** A `QOpenGLWidget` is composited into its window's 8-bit sRGB picture, so the widget cannot show HDR.
Instead the surface puts two windows of its own over itself, children of the top-level window:

1. the HDR window, a `QOpenGLWindow` with 10 bits a channel and the color space BT.2020/PQ. Qt tells the compositor
   what the pixels mean, and the compositor shows them as HDR beside the sRGB interface. mpv renders into it with
   `target-prim=bt.2020`, `target-trc=pq`.
2. the overlay host, a transparent sRGB window above it. The player's controls and captions are moved into it
   (`VideoSurface::overlayHost()`, `overlayHostChanged()`); as widgets of the main window they would be under the
   picture.

Three things that were learned the hard way:

- `QWidget::createWindowContainer()` is not used. It turns every ancestor of the picture into a native window, and
  repainting all of those brought the picture down to 5 to 10 frames a second. The two windows are children of the
  top-level's `QWindow` and are placed by hand (`attachHdr()`, `placeHdr()`).
- The overlay host only gets a transparent buffer when the top-level window has an alpha channel, so
  `Glass::install()` gives it one on Wayland even when the glass is off (it is then painted solid).
- Not every graphics driver has a surface with 10 or more bits a channel. NVIDIA's has none for a Wayland
  window: Qt finds no EGL config, the window gets no OpenGL context, and the picture would wait forever. So
  `HdrVideoWindow::deepFormat()` tries first (10 bits, then 16) with a context of its own, and without such a format
  Qt's HDR window is not used (see the next point; with neither, `hdrPossible()` says no and SDR plays as before).
- Where Qt has no deep format, `HdrEglWindow` is the HDR window instead. NVIDIA's EGL has a window config with
  16-bit floats, but `QSurfaceFormat` cannot ask for floats, so Qt never finds it. `HdrEglWindow` is a plain `QWindow`
  that Qt still places and tags BT.2020/PQ; on its `wl_surface` it creates its own EGL surface and context with the
  float config, swaps without waiting and draws the next frame from the surface's frame callback. Qt does not know
  that context: `PlainGl` looks the few OpenGL calls up by name, and mpv is told `dither-depth=no` (it cannot tell
  how deep a float surface is and would round to 8 bits). It is optional at build time (needs wayland-egl and Qt's
  platform headers, `GLASSTUBE_OWN_EGL`); `GLASSTUBE_HDR_EGL=1` picks it on any driver, for trying it out.
- For the tests, `GLASSTUBE_HDR_DRIVER=none` stands in for a driver without any deep surface and `=broken` for
  one whose HDR window gets no renderer: `noHdrWithoutAnHdrScreen` and `hdrWindowWithoutRendererGoesBack` see
  both ways back to SDR with them.
- A 10-bit surface has no alpha channel here (Qt gets `XR30` from EGL whatever is asked for), so the HDR picture has
  square corners.

mpv has one renderer, bound to one OpenGL context. Changing between the widget and the HDR window frees it in one
context and creates it in the other; in the middle of a file mpv then drops the picture ("Video: no video"), and
the video track is selected again to bring it back. Picture in picture keeps HDR: the two windows move to the
picture-in-picture window with the surface.

Screenshots and thumbnails of an HDR picture are rendered at 16 bits and mapped to sRGB (`pqToSrgb()` in
`VideoSurface.cpp`). The player's menu says what is happening: `SDR`, `HDR`, or `HDR → SDR` when an HDR stream is
being mapped down. The Quality menu marks the sizes that come as HDR.

## Environment variables for debugging

| Variable | Effect |
|---|---|
| `GLASSTUBE_TRACE=1` | Prints the milliseconds from a click to the streams being known (`resolved`) and to the first picture (`picture`) |
| `GLASSTUBE_MPV=key=value,…` | Extra mpv options, set after GlassTube's own |
| `GLASSTUBE_MUTE=1` | No sound (`ao=null`), as the tests use |
| `GLASSTUBE_HDR=1` or `=0` | HDR always or never, whatever the "HDR videos" setting says |
| `GLASSTUBE_HDR_PEAK=nits` | The brightness mpv maps an HDR picture to, instead of what the screen reports |
