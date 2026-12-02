# SPDX-FileCopyrightText: 2026 Musab and the GlassTube contributors
# SPDX-License-Identifier: MIT
"""Long-lived yt-dlp for GlassTube: one JSON request per line in, one JSON answer per line out.

Run as: python3 -I resolver_worker.py /path/to/yt-dlp [yt-dlp options: cookies, extractor arguments]
Loads the yt-dlp that is installed (its zipapp is importable), so updating yt-dlp updates this.
"""
import json
import os
import queue
import re
import site
import sys
import threading
import zipfile

sys.path.insert(0, sys.argv[1])
# Isolated mode omits user site-packages. A Python entry point installed there
# needs its interpreter's user site; a zipapp already carries its own modules.
if sys.prefix == sys.base_prefix and os.path.isfile(sys.argv[1]) and not zipfile.is_zipfile(sys.argv[1]):
    with open(sys.argv[1], "rb") as entry:
        if re.match(rb"^#!\s*(?:\S*/)?(?:env\s+)?python(?:3(?:\.\d+)?)?(?:\s|$)", entry.readline(4096)):
            sys.path.append(site.getusersitepackages())
out = sys.stdout
sys.stdout = sys.stderr  # nothing else may write to the protocol
lock = threading.Lock()

KEEP = ("id title channel uploader channel_id duration view_count like_count channel_follower_count upload_date "
        "description chapters heatmap is_live live_status subtitles automatic_captions").split()
FORMAT = ("format_id url ext vcodec acodec height width fps tbr abr filesize filesize_approx protocol language "
          "language_preference format_note dynamic_range http_headers").split()


def send(o):
    with lock:
        out.write(json.dumps(o, separators=(",", ":")) + "\n")
        out.flush()


try:
    import yt_dlp
    from yt_dlp.utils import YoutubeDLError
except Exception as e:  # not a Python zipapp (a compiled build, for example)
    send({"fatal": str(e)[:300]})
    sys.exit(3)


class Quiet:
    def debug(self, m): pass
    info = warning = error = debug


urgent, later = queue.Queue(), queue.Queue()
work = threading.Semaphore(0)
warm = threading.Event()
pending = {}  # video -> [request ids]; present while queued or running
running = set()
state = threading.Lock()


def captions(d):
    r = {}
    for code, tracks in (d or {}).items():
        if code == "live_chat":
            continue
        vtt = next((t for t in tracks if t.get("ext") == "vtt"), None)
        if vtt:
            r[code] = [{"name": vtt.get("name") or code, "url": vtt.get("url")}]
    return r


OPTIONS = {"quiet": True, "no_warnings": True, "noplaylist": True, "skip_download": True,
           "ignore_no_formats_error": True, "logger": Quiet(), "socket_timeout": 15}
GIVEN_ARGS = {}
# Cookies, when YouTube wants a signed-in visitor: --cookies FILE or --cookies-from-browser SPEC, as yt-dlp reads them.
if len(sys.argv) > 2:
    try:
        given = yt_dlp.parse_options(sys.argv[2:]).ydl_opts
        OPTIONS.update({k: given[k] for k in ("cookiefile", "cookiesfrombrowser") if given.get(k)})
        GIVEN_ARGS = given.get("extractor_args") or {}
    except (Exception, SystemExit) as e:
        print("cookie options not used:", e, file=sys.stderr)
# One client that has every format is twice as fast as asking several. Full lookups remain the fallback.
FAST = {"youtube": {"player_client": ["visionos"], "skip": ["hls", "translated_subs"]}}


def args(own):
    """Our extractor arguments for YouTube on top of the ones GlassTube passed (the player script variant)."""
    r = {k: dict(v) for k, v in GIVEN_ARGS.items()}
    r.setdefault("youtube", {}).update(own)
    return r


class Resolver:
    def __init__(self):
        self.fast = yt_dlp.YoutubeDL({**OPTIONS, "extractor_args": args(FAST["youtube"])})
        self.full = yt_dlp.YoutubeDL({**OPTIONS, "ignore_no_formats_error": False, "extractor_args": args({"skip": ["translated_subs"]})})

    def info(self, ydl, vid):
        d = ydl.extract_info("https://www.youtube.com/watch?v=" + vid, download=False, process=False)
        return ydl.process_ie_result(d, download=False)

    def usable(self, d):
        f = [x for x in d.get("formats") or [] if (x.get("protocol") or "").startswith("http") and x.get("url")]
        video = [x for x in f if x.get("vcodec") != "none"]
        # A Short without any sound has no sound to offer: asking every client for it would take seconds.
        silent = (d.get("duration") or 999) <= 180 and any((x.get("height") or 0) >= (x.get("width") or 1) for x in video)
        return bool(video) and (silent or any(x.get("acodec") != "none" for x in f))

    def resolve(self, vid):
        d = None
        try:
            d = self.info(self.fast, vid)
        except YoutubeDLError:
            pass
        if not d or (not d.get("is_live") and not self.usable(d)):
            d = self.info(self.full, vid)
        r = {k: d.get(k) for k in KEEP}
        r["subtitles"], r["automatic_captions"] = captions(d.get("subtitles")), captions(d.get("automatic_captions"))
        r["formats"] = [{k: f.get(k) for k in FORMAT if f.get(k) is not None} for f in d.get("formats") or []
                        if f.get("vcodec") != "none" or f.get("acodec") != "none"]
        return r


def loop(only_urgent):
    resolver = Resolver()
    if only_urgent:
        def ready():  # player scripts and the signature solver are shared by all videos
            if warm.wait(20) and not running and not pending:
                try:
                    resolver.resolve("jNQXAC9IVRw")  # the oldest video on the site; 19 seconds
                except Exception:
                    pass
        ready()
    while True:
        if only_urgent:
            req = urgent.get()
        else:
            work.acquire()
            try:
                req = urgent.get_nowait()
            except queue.Empty:
                try:
                    req = later.get_nowait()
                except queue.Empty:
                    continue
        with state:
            if req in running or req not in pending:  # moved to the front, already handled
                continue
            running.add(req)
        answer = {}
        try:
            answer = {"result": resolver.resolve(req)}
        except YoutubeDLError as e:
            answer = {"error": str(e).replace("ERROR: ", "")[:400]}
        except Exception as e:
            answer = {"error": (type(e).__name__ + ": " + str(e))[:300]}
        with state:
            running.discard(req)
            ids = pending.pop(req, [])
        for i in ids:
            send({"id": i, **answer})


# One thread always free for what the person just clicked, two that also work ahead.
for flag in (True, False, False):
    threading.Thread(target=loop, args=(flag,), daemon=True).start()
send({"ready": yt_dlp.version.__version__})

for line in sys.stdin:
    try:
        req = json.loads(line)
        if "warm" in req:
            warm.set()
            continue
        video = req["video"]
        with state:
            known = video in pending
            pending.setdefault(video, []).append(req["id"])
            waiting = video not in running
        if not known or (req.get("urgent") and waiting):
            (urgent if req.get("urgent") else later).put(video)
            work.release()
    except (ValueError, KeyError):
        pass
