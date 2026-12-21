# SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
"""TikTok For You feed for the phone, through a real logged-in Chromium on this PC.

One thread owns Playwright (its sync API is single-threaded). It opens tiktok.com/foryou in a
persistent profile (tiktok_profile/, git-ignored: holds the login), reads the video lists the page
itself fetches (/api/recommend/item_list), scrolls when fewer than 5 unseen videos are left and
pre-downloads up to 3 videos ahead of the one the phone plays. Cookies never leave this PC.
"""
import http.cookiejar
import json
import os
import queue
import subprocess
import threading
import time
import urllib.request

import ytframe

PROFILE = "tiktok_profile"   # profile of the real Chrome (logins stay here)
CDP_PORT = 9223
CHROME_PATHS = [
    os.path.join(os.environ.get("ProgramFiles", r"C:\Program Files"), r"Google\Chrome\Application\chrome.exe"),
    os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"), r"Google\Chrome\Application\chrome.exe"),
    os.path.join(os.environ.get("LOCALAPPDATA", ""), r"Google\Chrome\Application\chrome.exe"),
]
CACHE = "tt_cache"
FYP = "https://www.tiktok.com/foryou"
FOLLOWING = "https://www.tiktok.com/following"
TABS = ("fyp", "following", "profile")
TAB_API = (("/api/recommend/item_list", "fyp"), ("/api/preload/item_list", "fyp"),
           ("/api/following/item_list", "following"), ("/api/post/item_list", "profile"))
ACTIVE_S = 90      # a tab the phone asked for within this many seconds keeps scrolling
COVER_W, COVER_H = 72, 96
REFERER = "https://www.tiktok.com/"
UA = ("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
      "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36")
AHEAD = 3          # videos downloaded ahead of the one playing
LOW = 5            # fewer unseen than this -> scroll for more
SCROLL_GAP = 2.0   # seconds between scrolls
FILE_WAIT = 20.0   # /tt/play waits this long for a download


def _log(*a):
    print(time.strftime("%H:%M:%S"), "tiktok:", *a, flush=True)


def _cut(s, n):
    s = " ".join(ytframe.clean_title(str(s or "")).split())
    return s if len(s) <= n else s[: n - 3] + "..."


def tab_of(url):
    """Which feed a page response belongs to, or None."""
    for part, tab in TAB_API:
        if part in url:
            return tab
    return None


def parse_comments(obj):
    out = []
    for c in (obj or {}).get("comments") or []:
        text = _cut(c.get("text"), 300)
        if not text:
            continue
        u = c.get("user") or {}
        out.append({"user": _cut(u.get("nickname") or u.get("unique_id"), 60), "text": text,
                    "likes": int(c.get("digg_count") or 0)})
    return {"items": out, "cursor": int(obj.get("cursor") or 0), "more": bool(obj.get("has_more")),
            "total": int(obj.get("total") or 0)}


def parse_profile(info):
    u = (info or {}).get("user") or {}
    st = (info or {}).get("stats") or {}
    return {"ok": bool(u.get("uniqueId")), "user": _cut(u.get("uniqueId"), 60), "nick": _cut(u.get("nickname"), 60),
            "following": int(st.get("followingCount") or 0), "followers": int(st.get("followerCount") or 0),
            "likes": int(st.get("heartCount") or st.get("heart") or 0), "videos": int(st.get("videoCount") or 0)}


def parse_items(obj):
    """item_list JSON -> list of dicts for the phone (+ 'play', the video URL, PC only)."""
    out = []
    for it in (obj or {}).get("itemList") or []:
        if it.get("isAd") or it.get("imagePost") or it.get("liveRoomInfo"):
            continue
        v = it.get("video") or {}
        play = v.get("playAddr") or v.get("downloadAddr")
        dur = int(v.get("duration") or 0)
        if not it.get("id") or not play or dur <= 0:
            continue
        au = it.get("author") or {}
        st = it.get("stats") or {}
        out.append({
            "id": str(it["id"]),
            "user": _cut(au.get("uniqueId"), 60),
            "nick": _cut(au.get("nickname"), 60),
            "desc": _cut(it.get("desc"), 150),
            "music": _cut((it.get("music") or {}).get("title"), 60),
            "dur": dur,
            "likes": int(st.get("diggCount") or 0),
            "comments": int(st.get("commentCount") or 0),
            "liked": bool(it.get("digged")),
            "play": play,
            "cover": v.get("cover") or v.get("originCover") or "",
        })
    return out


class Feed:
    """Ordered, de-duplicated list of videos; remembers how far the phone has been given."""

    def __init__(self):
        self._lock = threading.Lock()
        self._items = []
        self._by_id = {}
        self._keys = set()
        self._given = 0

    @staticmethod
    def _key(it):
        """Reposts: same creator, caption and length under a new id. None when there is no caption."""
        desc = (it.get("desc") or "").strip()
        return (it.get("user"), desc[:80], it.get("dur")) if desc else None

    def add(self, items):
        with self._lock:
            n = 0
            for it in items:
                k = self._key(it)
                if it["id"] in self._by_id or (k and k in self._keys):
                    continue
                self._by_id[it["id"]] = it
                self._items.append(it)
                if k:
                    self._keys.add(k)
                n += 1
            return n

    def _index(self, vid):
        for i, it in enumerate(self._items):
            if it["id"] == vid:
                return i
        return -1

    def after(self, vid, n=10):
        with self._lock:
            start = self._index(vid) + 1 if vid else 0
            if vid and start == 0:
                start = self._given   # id from before a restart: carry on with the unseen ones, not from the top
            got = self._items[start:start + n]
            self._given = max(self._given, start + len(got))
            return [{k: v for k, v in it.items() if k not in ("play", "cover")} for it in got]

    def need_more(self):
        with self._lock:
            return len(self._items) - self._given < LOW

    def get(self, vid):
        with self._lock:
            return self._by_id.get(vid)

    def ahead(self, vid, n):
        """The n videos after vid (or from the start), full dicts."""
        with self._lock:
            i = self._index(vid) + 1 if vid else 0
            return list(self._items[i:i + n])


class Cache:
    def __init__(self, d, keep=12):
        self.dir = d
        self.keep = keep
        os.makedirs(d, exist_ok=True)

    def path(self, vid):
        return os.path.join(self.dir, f"{vid}.mp4")

    def has(self, vid):
        p = self.path(vid)
        return os.path.exists(p) and os.path.getsize(p) > 0

    def prune(self, keep_ids):
        files = [f for f in os.listdir(self.dir) if f.endswith(".mp4")]
        files.sort(key=lambda f: os.path.getmtime(os.path.join(self.dir, f)), reverse=True)
        keep = set(f"{k}.mp4" for k in keep_ids)
        left = len(files)
        for f in reversed(files):
            if left <= self.keep:
                break
            if f in keep:
                continue
            try:
                os.remove(os.path.join(self.dir, f))
                left -= 1
            except OSError:
                pass


class TikTok:
    def __init__(self, base_dir):
        self.base = base_dir
        self.feeds = {t: Feed() for t in TABS}
        self.cache = Cache(os.path.join(base_dir, CACHE))
        self._jobs = queue.Queue()
        self._dl = queue.Queue()
        self._cookies = []
        self._logged_in = False
        self._pos = None             # id the phone plays now
        self._want = set()           # ids queued for download
        self._want_lock = threading.Lock()
        self._done = {}              # id -> threading.Event
        self._extra = {}             # videos the phone asked for that no feed has (Liked list after a restart)
        self._asked = {t: 0.0 for t in TABS}
        self._scrolled = {t: 0.0 for t in TABS}
        self._pages = {}
        self._me = None              # own uniqueId
        self._profile = {"ok": False}
        self._profile_t = 0.0
        self._covers = {}
        self._pending = []           # (tab, response) to read

    # ---------- public (any thread) ----------
    def start(self):
        threading.Thread(target=self._browser, daemon=True).start()
        for _ in range(2):
            threading.Thread(target=self._downloader, daemon=True).start()
        return self

    @property
    def feed(self):
        return self.feeds["fyp"]

    def status(self):
        return {"ok": True, "logged_in": self._logged_in}

    def feed_after(self, after, tab="fyp"):
        tab = tab if tab in TABS else "fyp"
        self._asked[tab] = time.time()
        return self.feeds[tab].after(after or None)

    def item(self, vid):
        for f in self.feeds.values():
            it = f.get(vid)
            if it:
                return it
        return self._extra.get(vid)

    def file(self, vid, user=None):
        """Path of the downloaded video, or None (unknown id / download failed)."""
        if not self.item(vid):
            if not user or not vid.isdigit():
                return None
            self._extra[vid] = {"id": vid, "user": user, "nick": "", "desc": "", "music": "", "dur": 0,
                                "likes": 0, "comments": 0, "liked": False, "play": None, "cover": ""}
        self._pos = vid
        self._prefetch()
        if not self.cache.has(vid):
            ev = self._queue_dl(vid, front=True)
            ev.wait(FILE_WAIT)
        if self.cache.has(vid):
            os.utime(self.cache.path(vid))
            return self.cache.path(vid)
        return None

    def like(self, vid, on):
        return self._call(lambda: self._like(vid, on), 20) or {"ok": False, "liked": False, "likes": 0}

    def profile(self):
        self._asked["profile"] = time.time()
        if time.time() - self._profile_t > 60:
            self._call(self._load_profile, 30)
        return self._profile

    def comments(self, vid, cursor):
        return self._call(lambda: self._comments(vid, cursor), 20) or {"items": [], "cursor": cursor, "more": False,
                                                                        "total": 0}

    def comment(self, vid, text):
        return self._call(lambda: self._comment(vid, text), 20) or {"ok": False}

    def cover(self, vid):
        """72x96 JPEG of the video cover, or None."""
        if vid in self._covers:
            return self._covers[vid]
        it = self.item(vid)
        if not it or not it.get("cover"):
            return None
        ck = "; ".join(f"{c['name']}={c['value']}" for c in self._cookies)
        try:
            req = urllib.request.Request(it["cover"], headers={"Referer": REFERER, "User-Agent": UA, "Cookie": ck})
            with urllib.request.urlopen(req, timeout=15) as r:
                raw = r.read()
            ff = ytframe.find_ffmpeg()
            p = subprocess.run([ff, "-v", "error", "-i", "pipe:0", "-vf",
                                f"scale={COVER_W}:{COVER_H}:force_original_aspect_ratio=increase,crop={COVER_W}:{COVER_H}",
                                "-frames:v", "1", "-q:v", "5", "-pix_fmt", "yuvj420p", "-f", "mjpeg", "pipe:1"],
                               input=raw, capture_output=True, timeout=15)
            jpg = p.stdout or None
        except Exception as e:  # noqa: BLE001
            _log("cover", vid, "failed:", repr(e)[:120])
            jpg = None
        if jpg:
            if len(self._covers) > 200:
                self._covers.clear()
            self._covers[vid] = jpg
        return jpg

    # ---------- browser thread ----------
    def _call(self, fn, timeout):
        box = {}
        ev = threading.Event()
        self._jobs.put((fn, box, ev))
        ev.wait(timeout)
        return box.get("r")

    def _browser(self):
        from playwright.sync_api import sync_playwright
        while True:
            try:
                with sync_playwright() as pw:
                    self._run(pw)
            except Exception as e:  # noqa: BLE001 - browser closed / crashed: start again
                _log("browser stopped:", repr(e)[:200])
                self._logged_in = False
                self._pages = {}
                time.sleep(3)

    def _open_chrome(self, pw):
        """Start the user's real Chrome (own profile, no automation flags: Google/TikTok logins work) and attach
        over CDP. Falls back to Playwright's Chromium when Chrome is not installed."""
        exe = next((p for p in CHROME_PATHS if os.path.exists(p)), None)
        prof = os.path.join(self.base, PROFILE)
        if not exe:
            _log("Google Chrome not found - using Chromium (logging in may be refused)")
            ctx = pw.chromium.launch_persistent_context(prof + "_chromium", headless=False,
                                                        viewport={"width": 420, "height": 760},
                                                        args=["--mute-audio"])
            return ctx, None
        url = f"http://127.0.0.1:{CDP_PORT}"
        try:
            browser = pw.chromium.connect_over_cdp(url, timeout=2000)   # Chrome from an earlier run still open
        except Exception:  # noqa: BLE001
            subprocess.Popen([exe, f"--remote-debugging-port={CDP_PORT}", f"--user-data-dir={prof}",
                              "--no-first-run", "--no-default-browser-check", "--mute-audio",
                              "--disable-background-timer-throttling", "--disable-renderer-backgrounding",
                              "--disable-backgrounding-occluded-windows", "--window-size=440,820", FYP])
            browser = None
            for _ in range(60):
                time.sleep(0.5)
                try:
                    browser = pw.chromium.connect_over_cdp(url, timeout=2000)
                    break
                except Exception:  # noqa: BLE001
                    pass
            if browser is None:
                raise RuntimeError("could not attach to Chrome")
        return browser.contexts[0], browser

    def _run(self, pw):
        ctx, _ = self._open_chrome(pw)
        page = next((p for p in ctx.pages if "tiktok.com" in p.url), None) or (ctx.pages[0] if ctx.pages else ctx.new_page())
        page.on("response", lambda r: self._pending.append(r) if any(a in r.url for a in LIST_API) else None)
        page.goto(FYP, wait_until="domcontentloaded", timeout=60000)
        _log("browser open - log in to TikTok in this window if asked")
        minimized = False
        last_ck = 0.0
        while True:
            page.wait_for_timeout(200)          # lets Playwright deliver events
            while self._pending:
                r = self._pending.pop(0)
                try:
                    n = self.feed.add(parse_items(r.json()))
                    if n:
                        _log(f"+{n} videos")
                        self._prefetch()
                except Exception:  # noqa: BLE001 - not JSON / closed
                    pass
            now = time.time()
            if now - last_ck > 2:
                last_ck = now
                self._cookies = ctx.cookies("https://www.tiktok.com")
                was = self._logged_in
                self._logged_in = any(c["name"] == "sessionid" and c["value"] for c in self._cookies)
                if self._logged_in and not was:
                    _log("logged in")
                    page.goto(FYP, wait_until="domcontentloaded", timeout=60000)
                if self._logged_in != minimized:
                    minimized = self._set_minimized(ctx, page, self._logged_in)
            if self.feed.need_more() and now - self._last_scroll > SCROLL_GAP:
                self._last_scroll = now
                try:
                    page.keyboard.press("ArrowDown")
                except Exception:  # noqa: BLE001
                    pass
            while not self._jobs.empty():
                fn, box, ev = self._jobs.get()
                self._page = page
                try:
                    box["r"] = fn()
                except Exception as e:  # noqa: BLE001
                    _log("job failed:", repr(e)[:200])
                ev.set()

    def _watch(self, page):
        page.on("response", lambda r: self._pending.append((tab_of(r.url), r)) if tab_of(r.url) else None)

    def _page_for(self, tab):
        """The Chrome tab that feeds `tab`; opened on first use (Following / own profile)."""
        pg = self._pages.get(tab)
        if pg and not pg.is_closed():
            return pg
        if tab == "fyp":
            return None
        url = FOLLOWING if tab == "following" else (f"https://www.tiktok.com/@{self._me}" if self._me else None)
        if not url:
            return None
        # own minimized window: it is the shown tab there, so it loads without being brought to the front
        cdp = self._ctx.new_cdp_session(self._pages["fyp"])
        with self._ctx.expect_page() as info:
            cdp.send("Target.createTarget", {"url": "about:blank", "newWindow": True, "background": True})
        pg = info.value
        self._set_minimized(self._ctx, pg, True)
        self._watch(pg)
        pg.goto(url, wait_until="domcontentloaded", timeout=60000)
        self._pages[tab] = pg
        self._wait_list(pg, tab)
        _log("opened", tab, "page")
        return pg

    def _wait_list(self, pg, tab, ms=10000):
        """Wait (up to ms) until `pg` has sent its video list."""
        for _ in range(ms // 250):
            pg.wait_for_timeout(250)
            if any(t == tab for t, _ in self._pending):
                pg.wait_for_timeout(500)
                break

    def _who_am_i(self, page):
        try:
            u = page.evaluate("""() => { const d = JSON.parse(document.getElementById('__UNIVERSAL_DATA_FOR_REHYDRATION__')
                .textContent); const u = d.__DEFAULT_SCOPE__['webapp.app-context'].user; return u ? u.uniqueId : null }""")
            if u:
                self._me = u
        except Exception:  # noqa: BLE001
            pass

    def _run(self, pw):
        ctx, _ = self._open_chrome(pw)
        self._ctx = ctx
        page = next((p for p in ctx.pages if "tiktok.com" in p.url), None) or (ctx.pages[0] if ctx.pages else ctx.new_page())
        for p in ctx.pages:   # Following / profile tabs of an earlier run: open again when needed
            if p is not page:
                try:
                    p.close()
                except Exception:  # noqa: BLE001
                    pass
        self._pages = {"fyp": page}
        self._watch(page)
        page.goto(FYP, wait_until="domcontentloaded", timeout=60000)
        _log("browser open - log in to TikTok in this window if asked")
        minimized = False
        last_ck = 0.0
        while True:
            page.wait_for_timeout(200)          # lets Playwright deliver events
            while self._pending:
                tab, r = self._pending.pop(0)
                try:
                    got = parse_items(r.json())
                    if tab == "profile":   # chi video cua minh (trang khac cung goi /api/post/item_list)
                        got = [it for it in got if self._me and it["user"] == self._me]
                    n = self.feeds[tab].add(got)
                    if n:
                        _log(f"{tab}: +{n} videos")
                        self._prefetch()
                except Exception:  # noqa: BLE001 - not JSON / closed
                    pass
            now = time.time()
            if now - last_ck > 2:
                last_ck = now
                self._cookies = ctx.cookies("https://www.tiktok.com")
                was = self._logged_in
                self._logged_in = any(c["name"] == "sessionid" and c["value"] for c in self._cookies)
                if self._logged_in and not was:
                    _log("logged in")
                    page.goto(FYP, wait_until="domcontentloaded", timeout=60000)
                if self._logged_in and not self._me:
                    self._who_am_i(page)
                if self._logged_in != minimized:
                    minimized = self._set_minimized(ctx, page, self._logged_in)
            for tab in TABS:
                active = tab == "fyp" or now - self._asked[tab] < ACTIVE_S
                if not active or not self.feeds[tab].need_more() or now - self._scrolled[tab] < SCROLL_GAP:
                    continue
                self._scrolled[tab] = now
                try:
                    pg = self._page_for(tab) if tab != "fyp" else page
                    if pg is None:
                        continue
                    if tab == "profile":
                        pg.mouse.wheel(0, 1500)       # grid: load more of my videos
                    else:
                        pg.keyboard.press("ArrowDown")
                except Exception as e:  # noqa: BLE001
                    _log("scroll", tab, repr(e)[:120])
            while not self._jobs.empty():
                fn, box, ev = self._jobs.get()
                self._page = page
                try:
                    box["r"] = fn()
                except Exception as e:  # noqa: BLE001
                    _log("job failed:", repr(e)[:200])
                ev.set()

    def _set_minimized(self, ctx, page, on):
        try:
            cdp = ctx.new_cdp_session(page)
            wid = cdp.send("Browser.getWindowForTarget")["windowId"]
            cdp.send("Browser.setWindowBounds",
                     {"windowId": wid, "bounds": {"windowState": "minimized" if on else "normal"}})
        except Exception as e:  # noqa: BLE001
            _log("window state:", repr(e)[:120])
        return on

    def _load_profile(self):
        fresh = "profile" not in self._pages
        pg = self._page_for("profile")
        if pg is None:
            return
        if not fresh:   # load again: new counts, new video list (deleted / new videos)
            self.feeds["profile"] = Feed()
            pg.reload(wait_until="domcontentloaded", timeout=60000)
            self._wait_list(pg, "profile")
        info = pg.evaluate("""() => { try { const d = JSON.parse(document.getElementById('__UNIVERSAL_DATA_FOR_REHYDRATION__')
            .textContent); const u = d.__DEFAULT_SCOPE__['webapp.user-detail'].userInfo; return {user: u.user, stats: u.stats} }
            catch (e) { return null } }""")
        if info:
            self._profile = parse_profile(info)
            self._profile_t = time.time()

    def _comments(self, vid, cursor):
        res = self._page.evaluate(
            """async ([id, c]) => {
                const r = await fetch(`/api/comment/list/?aid=1988&aweme_id=${id}&count=20&cursor=${c}`,
                                      {credentials: 'include'});
                try { return await r.json(); } catch (e) { return {status_code: -1}; }
            }""", [vid, int(cursor)])
        if not isinstance(res, dict) or res.get("status_code") != 0:
            _log("comments", vid, "failed", str(res)[:120])
            return {"items": [], "cursor": cursor, "more": False, "total": 0}
        return parse_comments(res)

    def _comment(self, vid, text):
        res = self._page.evaluate(
            """async ([id, t]) => {
                const r = await fetch(`/api/comment/publish/?aid=1988&aweme_id=${id}&text=${encodeURIComponent(t)}&text_extra=[]`,
                                      {method: 'POST', credentials: 'include'});
                try { return await r.json(); } catch (e) { return {status_code: -1, http: r.status}; }
            }""", [vid, text])
        ok = isinstance(res, dict) and res.get("status_code") == 0
        _log("comment", vid, "ok" if ok else f"failed {str(res)[:160]}")
        return {"ok": ok}

    def _like(self, vid, on):
        it = self.item(vid)
        if not it:
            return {"ok": False, "liked": False, "likes": 0}
        res = self._page.evaluate(
            """async ([id, t]) => {
                const r = await fetch(`/api/commit/item/digg/?aid=1988&aweme_id=${id}&type=${t}`,
                                      {method: 'POST', credentials: 'include'});
                try { return await r.json(); } catch (e) { return {status_code: -1, http: r.status}; }
            }""", [vid, 1 if on else 0])
        ok = isinstance(res, dict) and res.get("status_code") == 0
        _log("like", vid, on, "ok" if ok else f"failed {str(res)[:120]}")
        if ok and it["liked"] != on:
            it["liked"] = on
            it["likes"] = max(0, it["likes"] + (1 if on else -1))
        return {"ok": ok, "liked": it["liked"], "likes": it["likes"]}

    # ---------- downloads ----------
    def _prefetch(self):
        keep = [self._pos] if self._pos else []
        f = next((f for f in self.feeds.values() if f.get(self._pos)), self.feed) if self._pos else self.feed
        for it in f.ahead(self._pos, AHEAD):
            keep.append(it["id"])
            if not self.cache.has(it["id"]):
                self._queue_dl(it["id"])
        self.cache.prune(keep)

    def _queue_dl(self, vid, front=False):
        with self._want_lock:
            ev = self._done.setdefault(vid, threading.Event())
            if vid not in self._want:
                self._want.add(vid)
                self._dl.put((0 if front else 1, time.time(), vid))
            return ev

    def _downloader(self):
        while True:
            _, _, vid = self._dl.get()
            try:
                if not self.cache.has(vid):
                    self._download(vid)
            except Exception as e:  # noqa: BLE001
                _log("download", vid, "failed:", repr(e)[:160])
            finally:
                with self._want_lock:
                    self._want.discard(vid)
                    ev = self._done.pop(vid, None)
                if ev:
                    ev.set()

    def _download(self, vid):
        it = self.item(vid)
        if not it.get("play"):
            self._ytdlp(it)
            return
        tmp = self.cache.path(vid) + ".part"
        ck = "; ".join(f"{c['name']}={c['value']}" for c in self._cookies)
        req = urllib.request.Request(it["play"], headers={"Referer": REFERER, "User-Agent": UA, "Cookie": ck})
        try:
            with urllib.request.urlopen(req, timeout=30) as r, open(tmp, "wb") as f:
                while True:
                    b = r.read(65536)
                    if not b:
                        break
                    f.write(b)
            os.replace(tmp, self.cache.path(vid))
            return
        except Exception as e:  # noqa: BLE001 - URL expired / blocked: try yt-dlp
            _log("direct download", vid, "failed:", repr(e)[:120], "- trying yt-dlp")
            try:
                os.remove(tmp)
            except OSError:
                pass
        self._ytdlp(it)

    def _ytdlp(self, it):
        import yt_dlp
        jar = http.cookiejar.MozillaCookieJar(os.path.join(self.base, PROFILE, "cookies.txt"))
        for c in self._cookies:
            jar.set_cookie(http.cookiejar.Cookie(
                0, c["name"], c["value"], None, False, c["domain"], True, c["domain"].startswith("."),
                c["path"], True, c.get("secure", False), int(c.get("expires") or 0) or None,
                False, None, None, {}))
        jar.save(ignore_discard=True, ignore_expires=True)
        opts = {"quiet": True, "no_warnings": True, "cookiefile": jar.filename,
                "format": "best[vcodec!=none][acodec!=none]/best", "outtmpl": self.cache.path(it["id"])}
        with yt_dlp.YoutubeDL(opts) as ydl:
            ydl.download([f"https://www.tiktok.com/@{it['user']}/video/{it['id']}"])
