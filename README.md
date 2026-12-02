# GlassTube

A desktop YouTube client for KDE Plasma, written in C++ with Qt Widgets. It plays with mpv, looks like
the rest of your desktop (including Kvantum's translucent themes), and gets YouTube's data through
SmartTube's engine instead of a web page.

GlassTube is an independent project. It is not made by, or affiliated with, YouTube, Google, SmartTube
or NewTube.

## What it does

- Home, Subscriptions, Shorts, Explore, channels, playlists, search and notifications, signed in or not.
- Tabs, theater mode, full screen and picture in picture. Videos play simultaneously by default; turn off multiple playback in Configure GlassTube → Watching to play one at a time.
- Captions drawn the way youtube.com draws them, transcripts you can search, keep, group and export.
- Comments with threads, search and sorting; saving whole comment sections.
- SponsorBlock: skipping, and marking parts and voting yourself.
- Timed, tagged and colored notes on videos, all of them on one page.
- Downloads through yt-dlp in many formats, screenshots in the best quality there is, zoom and color
  controls, the "most replayed" line, and Return YouTube Dislike counts.

## Installing

Packages are on the [releases page](https://github.com/musabalbahry/glasstube/releases).

- **Flatpak** (any distribution):
  ```sh
  flatpak install --user GlassTube-0.2.5.flatpak
  flatpak install --user flathub org.kde.KStyle.Kvantum//6.10   # only if you use a Kvantum theme
  ```
- **Debian package**, for Kubuntu, KDE neon and Ubuntu 26.04 or newer (it needs Qt 6.10):
  ```sh
  sudo apt install ./glasstube_0.2.5_amd64.deb
  ```
- **AppImage**, for distributions with glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 35 and later):
  ```sh
  chmod +x GlassTube-0.2.5-x86_64.AppImage && ./GlassTube-0.2.5-x86_64.AppImage
  ```

Each package carries its own yt-dlp and [Deno](https://deno.com) (which yt-dlp uses to answer YouTube's
challenges) and the YouTube engine. How they are built: [packaging/README.md](packaging/README.md).

## Building from source

GlassTube is two parts: the application (C++ and Qt) and the YouTube engine (Kotlin, built with Gradle).
The application runs without the engine, but then only pasted links play for real; everything else shows
made-up content.

### 1. What it needs

Kubuntu, KDE neon, Debian 13 or Ubuntu 25.04 and newer:

```sh
sudo apt install git cmake ninja-build g++ qt6-base-dev libkf6windowsystem-dev libkf6config-dev \
    libmpv-dev ffmpeg python3 pipx openjdk-21-jdk
```

Fedora:

```sh
sudo dnf install git cmake ninja-build gcc-c++ qt6-qtbase-devel kf6-kwindowsystem-devel \
    kf6-kconfig-devel mpv-devel ffmpeg-free python3 pipx java-21-openjdk-devel
```

Arch, CachyOS, EndeavourOS, Manjaro:

```sh
sudo pacman -S --needed base-devel git cmake ninja qt6-base kwindowsystem kconfig mpv ffmpeg \
    python jdk21-openjdk yt-dlp yt-dlp-ejs deno
```

openSUSE Tumbleweed:

```sh
sudo zypper install git cmake ninja gcc-c++ qt6-base-devel qt6-widgets-devel qt6-openglwidgets-devel \
    qt6-network-devel qt6-dbus-devel qt6-test-devel kf6-kwindowsystem-devel kf6-kconfig-devel \
    mpv-devel ffmpeg python3 python3-pipx java-21-openjdk-devel deno
```

### 2. yt-dlp and Deno

GlassTube plays and downloads through yt-dlp, and yt-dlp needs [Deno](https://deno.com) to answer YouTube's
challenges. YouTube changes often, so yt-dlp has to be recent; most distributions' copies are too old. On
Arch and its relatives the packages above are fine. Everywhere else:

```sh
pipx install "yt-dlp[default]"                    # [default] includes the challenge scripts
curl -fsSL https://deno.land/install.sh | sh     # skip on openSUSE: the deno package above is enough
```

Keep yt-dlp current with `pipx upgrade yt-dlp`.

### 3. The application

```sh
git clone --recurse-submodules https://github.com/musabalbahry/glasstube
cd glasstube
cmake -B build -G Ninja
cmake --build build
build/bin/glasstube
```

Add `-DGLASSTUBE_TESTS=OFF` to the first `cmake` to skip the test programs (and the Qt Test package).
`build/bin/glasstube --sample` shows made-up content without the engine or the network, which is all you
need to work on the interface.

### 4. The YouTube engine

It needs **Gradle 8** and the Android SDK's `android.jar` for API level 35, which the code is compiled
against (none of Android runs, and `android.jar` is never shipped).

- **Gradle 8**: distributions ship either a much older one (Debian, Ubuntu) or Gradle 9 (Arch, CachyOS), and
  neither works. The easiest way is [SDKMAN](https://sdkman.io):
  ```sh
  curl -s https://get.sdkman.io | bash     # then open a new terminal
  sdk install gradle 8.14.8
  ```
- **The Android platform**: download the "command line tools only" from
  [developer.android.com/studio](https://developer.android.com/studio#command-line-tools-only), then:
  ```sh
  mkdir -p ~/Android/Sdk/cmdline-tools
  unzip commandlinetools-linux-*.zip -d ~/Android/Sdk/cmdline-tools
  mv ~/Android/Sdk/cmdline-tools/cmdline-tools ~/Android/Sdk/cmdline-tools/latest
  ~/Android/Sdk/cmdline-tools/latest/bin/sdkmanager "platforms;android-35"
  ```
  (Elsewhere than `~/Android/Sdk`, set `ANDROID_HOME`. On Arch the AUR's `android-sdk-cmdline-tools-latest`
  gives you `sdkmanager` too.)

Then:

```sh
engine/build.sh
build/bin/glasstube
```

More detail, including the formatting and lint tools: [docs/building.md](docs/building.md).

## Documentation

How it works:

- [Architecture](docs/architecture.md): how the parts fit together, and where to find what.
- [What it talks to](docs/network.md): every connection, what is sent, and when.
- [Playback](docs/playback.md): yt-dlp's worker, choosing streams, the media cache, mpv.
- [The engine](docs/engine.md): the Kotlin helper that talks to YouTube.
- [Glass, theme and motion](docs/rendering.md): KWin blur, following the Qt style, sizes, springs.
- [Windows, tabs and pages](docs/interface.md): the window, tabs, pages, cards, the watch page, Shorts.
- [Transcripts](docs/transcripts.md), [Comments](docs/comments.md), [Notes](docs/notes.md),
  [Downloads](docs/downloads.md), [SponsorBlock and dislikes](docs/sponsorblock.md).

Data and the desktop:

- [Settings and files](docs/settings.md): what GlassTube keeps, and where.
- [File formats](docs/formats.md): what is inside each of those files.
- [Command line](docs/command-line.md): options, links, environment variables.
- [MPRIS, notifications, one instance](docs/desktop.md): D-Bus, media keys, the systemd user service.

Working on it:

- [Building](docs/building.md): every dependency, the engine, and running from the build folder.
- [Testing](docs/testing.md): running the tests without windows appearing on your screen.
- [Speed measurements](docs/speed.md): how the comparison with youtube.com was measured.
- [Contributing](CONTRIBUTING.md): how the code is written, and how to send changes.

The same documentation, with a generated list of every setting and keyboard shortcut, is the website in `site/`
(`cd site && npm install && npm run build`).

## Licence

GlassTube's own code is under the [MIT licence](LICENSE). It links against libmpv, which is GPL in most
Linux distributions, so a binary you build and share is covered by the GPL as a whole. See
[NOTICE.md](NOTICE.md) for the third-party parts and their licences.
