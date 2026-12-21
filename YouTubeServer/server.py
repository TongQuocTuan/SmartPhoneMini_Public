# SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
"""YouTube server for the ESP32-S3 phone.

The phone finds this PC with a UDP broadcast (port 8766), then uses HTTP on 8765:
  /api/feed?tab=home|music|news   /api/search?q=...   -> JSON list
  /thumb/<id>.jpg                                      -> 128x72 baseline JPEG
  /play/<id>?t=<sec>                                   -> YTS1 stream (see ytframe.py)
With --tiktok (TIKTOK.bat) also the TikTok For You feed (tiktok.py):
  /tt/status   /tt/feed?after=<id>   /tt/play/<id>?t=<sec> (YTS1 240x320)   POST /tt/like/<id>?on=1|0
"""
import os
import json
import socket
import subprocess
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import yt_dlp

import ytframe

HTTP_PORT = 8765
UDP_PORT = 8766
W, H, FPS = 320, 180, 25
TT_W, TT_H = 240, 320
TIKTOK = None          # tiktok.TikTok when started with --tiktok
RATE, CH = 44100, 2
LIST_N = 20
# Tab = trang ket qua tim kiem YouTube co loc (sp): CAMSAggD = nhieu luot xem nhat tuan nay,
# CAISAggC = moi nhat hom nay.
_R = "https://www.youtube.com/results?search_query="
TABS = {
    "home": _R + "th%E1%BB%8Bnh+h%C3%A0nh+vi%E1%BB%87t+nam&sp=CAMSAggD",
    "music": _R + "nh%E1%BA%A1c+vi%E1%BB%87t&sp=CAMSAggD",
    "news": _R + "tin+t%E1%BB%A9c&sp=CAISAggC",
}
FFMPEG = ytframe.find_ffmpeg()

_cache = {}
_lock = threading.Lock()


def cached(key, ttl, fn):
    now = time.time()
    with _lock:
        hit = _cache.get(key)
        if hit and now - hit[0] < ttl:
            return hit[1]
    val = fn()
    with _lock:
        _cache[key] = (now, val)
    return val


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


def search(query):
    opts = {"quiet": True, "no_warnings": True, "extract_flat": "in_playlist", "skip_download": True,
            "playlistend": LIST_N * 2}
    with yt_dlp.YoutubeDL(opts) as ydl:
        src = query if query.startswith("https://") else f"ytsearch{LIST_N * 2}:{query}"
        info = ydl.extract_info(src, download=False)
    out = []
    for e in info.get("entries") or []:
        vid, dur = e.get("id"), e.get("duration")
        if not vid or not dur or e.get("live_status") in ("is_live", "is_upcoming"):
            continue  # live streams and shorts without duration are skipped
        out.append({
            "id": vid,
            "title": ytframe.clean_title(e.get("title"))[:150],
            "channel": ytframe.clean_title(e.get("channel") or e.get("uploader") or "")[:60],
            "dur": int(dur),
        })
        if len(out) >= LIST_N:
            break
    return out


# YouTube doi luat lien: moi kieu client yt-dlp co luc bi 403. Thu lan luot, nho kieu chay duoc.
CLIENTS = [None, None, None, "android_vr"]   # None = mac dinh cua yt-dlp; 403 thuong ngau nhien: lay link moi


def resolve(vid, client=None):
    """Stream URLs (video, audio or None), http headers, duration in seconds."""
    opts = {"quiet": True, "no_warnings": True,
            "format": "bestvideo[height<=360][vcodec^=avc1]+bestaudio[ext=m4a]/"
                      "bestvideo[height<=480]+bestaudio/18/best"}
    if client:
        opts["extractor_args"] = {"youtube": {"player_client": [client]}}
    with yt_dlp.YoutubeDL(opts) as ydl:
        info = ydl.extract_info(f"https://www.youtube.com/watch?v={vid}", download=False)
    fmts = info.get("requested_formats") or [info]
    v = fmts[0]["url"]
    a = fmts[1]["url"] if len(fmts) > 1 else None
    hdr = fmts[0].get("http_headers") or info.get("http_headers") or {}
    return v, a, hdr, float(info.get("duration") or 0)


FIT_VF = f"scale={W}:{H}:force_original_aspect_ratio=decrease,pad={W}:{H}:(ow-iw)/2:(oh-ih)/2,fps={FPS}"
FILL_VF = f"scale={TT_W}:{TT_H}:force_original_aspect_ratio=increase,crop={TT_W}:{TT_H},fps={FPS}"


def start_ffmpeg(v, a, hdr, t, vf=FIT_VF):
    hs = "".join(f"{k}: {val}\r\n" for k, val in hdr.items())
    cmd = [FFMPEG, "-v", "error", "-nostdin"]
    for url in [v] + ([a] if a else []):
        cmd += (["-headers", hs] if hs else []) + ["-ss", f"{t:.2f}", "-i", url]
    cmd += ["-map", "0:v:0", "-map", ("1:a:0" if a else "0:a:0?"),
            "-vf", vf,
            "-c:v", "mjpeg", "-q:v", "5", "-pix_fmt", "yuvj420p",
            "-c:a", "pcm_s16le", "-ar", str(RATE), "-ac", str(CH),
            "-f", "avi", "pipe:1"]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, stdin=subprocess.DEVNULL, bufsize=0)
    errs = []
    threading.Thread(target=lambda: errs.extend(p.stderr.read().decode("utf-8", "replace").splitlines()[-3:]),
                     daemon=True).start()
    return p, errs


def open_stream(vid, t):
    """(ffmpeg, record iterator, first record, duration, t) - thu nhieu client toi khi co hinh."""
    order = CLIENTS
    last = "no client worked"
    for n, client in enumerate(order):
        key = f"r:{vid}:{client}:{n}" if n else f"r:{vid}:{client}"
        try:
            v, a, hdr, dur = cached(key, 1800, lambda: resolve(vid, client))
        except Exception as e:  # noqa: BLE001
            last = f"{client}: {e}"
            log("play", vid, "resolve failed -", last[:150])
            continue
        tt = max(0.0, min(t, max(0.0, dur - 1)))
        p, errs = start_ffmpeg(v, a, hdr, tt)
        it = ytframe.avi_records(p.stdout)
        first = next(it, None)
        if first is not None:
            if n:
                log("play", vid, f"attempt {n + 1} ({client or 'default'}) works")
            return p, it, first, dur, tt
        p.kill()
        p.wait()
        with _lock:
            _cache.pop(key, None)
        last = f"{client}: " + (" | ".join(errs)[:200] or "no data")
        log("play", vid, "retry -", last)
    raise RuntimeError(last)


def thumb(vid):
    url = f"https://i.ytimg.com/vi/{vid}/mqdefault.jpg"
    cmd = [FFMPEG, "-v", "error", "-i", url, "-vf", "scale=128:72", "-q:v", "5",
           "-pix_fmt", "yuvj420p", "-frames:v", "1", "-f", "mjpeg", "pipe:1"]
    return subprocess.run(cmd, capture_output=True, timeout=20).stdout


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def send_body(self, code, ctype, body):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def send_json(self, obj):
        self.send_body(200, "application/json; charset=utf-8",
                       json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode("utf-8"))

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        try:
            if u.path == "/api/feed":
                tab = q.get("tab", ["home"])[0]
                query = TABS.get(tab, TABS["home"])
                log("feed", tab)
                self.send_json(cached("s:" + query, 600, lambda: search(query)))
            elif u.path == "/api/search":
                query = q.get("q", [""])[0].strip()[:100]
                log("search", query)
                self.send_json(cached("s:" + query, 600, lambda: search(query)) if query else [])
            elif u.path.startswith("/thumb/") and u.path.endswith(".jpg"):
                vid = u.path[7:-4]
                jpg = cached("t:" + vid, 3600, lambda: thumb(vid))
                if jpg:
                    self.send_body(200, "image/jpeg", jpg)
                else:
                    self.send_body(404, "text/plain", b"no thumb")
            elif u.path.startswith("/play/"):
                self.play(u.path[6:], float(q.get("t", ["0"])[0] or 0))
            elif u.path.startswith("/tt/"):
                self.tiktok_get(u.path, q)
            elif u.path == "/":
                self.send_body(200, "text/plain", b"YouTubeServer OK")
            else:
                self.send_body(404, "text/plain", b"not found")
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass
        except Exception as e:  # noqa: BLE001 - report any failure to the phone
            log("error", self.path, repr(e))
            try:
                self.send_body(500, "text/plain", str(e).encode("utf-8", "replace")[:300])
            except OSError:
                pass

    def do_POST(self):
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        n = int(self.headers.get("Content-Length") or 0)
        if n:
            self.rfile.read(n)
        try:
            if TIKTOK and u.path.startswith("/tt/like/"):
                vid = u.path[9:]
                on = q.get("on", ["1"])[0] == "1"
                log("tt like", vid, on)
                self.send_json(TIKTOK.like(vid, on))
            elif TIKTOK and u.path.startswith("/tt/comment/"):
                vid = u.path[12:]
                text = q.get("text", [""])[0].strip()[:150]
                log("tt comment", vid, len(text), "chars")
                self.send_json(TIKTOK.comment(vid, text) if text else {"ok": False})
            else:
                self.send_body(404, "text/plain", b"not found")
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass

    def tiktok_get(self, path, q):
        if not TIKTOK:
            self.send_body(404, "text/plain", b"start TIKTOK.bat")
        elif path == "/tt/status":
            self.send_json(TIKTOK.status())
        elif path == "/tt/feed":
            tab = q.get("tab", ["fyp"])[0]
            self.send_json(TIKTOK.feed_after(q.get("after", [""])[0], tab if tab in ("fyp", "following", "profile") else "fyp"))
        elif path == "/tt/profile":
            self.send_json(TIKTOK.profile())
        elif path.startswith("/tt/cover/") and path.endswith(".jpg"):
            jpg = TIKTOK.cover(path[10:-4])
            if jpg:
                self.send_body(200, "image/jpeg", jpg)
            else:
                self.send_body(404, "text/plain", b"no cover")
        elif path.startswith("/tt/comments/"):
            self.send_json(TIKTOK.comments(path[13:], int(q.get("cursor", ["0"])[0] or 0)))
        elif path.startswith("/tt/play/"):
            vid = path[9:]
            t = float(q.get("t", ["0"])[0] or 0)
            f = TIKTOK.file(vid, q.get("u", [""])[0] or None)
            if not f:
                log("tt play", vid, "not available")
                self.send_body(404, "text/plain", b"no video")
                return
            it = TIKTOK.item(vid) or {}
            dur = float(it.get("dur") or 0)
            tt = max(0.0, min(t, max(0.0, dur - 1)))
            log("tt play", vid, f"from {tt:.0f}s")
            p, _ = start_ffmpeg(f, None, {}, tt, FILL_VF)
            recs = ytframe.avi_records(p.stdout)
            first = next(recs, None)
            if first is None:
                p.kill()
                p.wait()
                raise RuntimeError("ffmpeg could not read the TikTok video")
            self.stream(vid, p, recs, first, TT_W, TT_H, dur, tt)
        else:
            self.send_body(404, "text/plain", b"not found")

    def play(self, vid, t):
        log("play", vid, f"from {t:.0f}s")
        p, it, first, dur, t = open_stream(vid, t)   # loi: do_GET tra 500, dien thoai bao loi
        self.stream(vid, p, it, first, W, H, dur, t)

    def stream(self, vid, p, it, first, w, h, dur, t):
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Connection", "close")
        self.end_headers()
        self.close_connection = True
        sent = 0
        try:
            self.wfile.write(ytframe.header(w, h, FPS, RATE, CH, int(dur * 1000), int(t * 1000)))
            self.wfile.write(ytframe.record(*first))
            for typ, data in it:
                self.wfile.write(ytframe.record(typ, data))
                sent += 1
            self.wfile.write(ytframe.record(b"E", b""))
            log("play", vid, f"ended ({sent} records)")
        except OSError:
            log("play", vid, f"phone stopped ({sent} records)")
        finally:
            p.kill()
            p.wait()


def udp_responder():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", UDP_PORT))
    while True:
        data, addr = s.recvfrom(64)
        if data.startswith(b"YTSRV?"):
            s.sendto(f"YTSRV {HTTP_PORT}".encode(), addr)
            log("phone found us:", addr[0])


def local_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("8.8.8.8", 80))
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


def main():
    global TIKTOK
    if not FFMPEG:
        print("ffmpeg not found")
        sys.exit(1)
    threading.Thread(target=udp_responder, daemon=True).start()
    if "--tiktok" in sys.argv:
        import tiktok
        TIKTOK = tiktok.TikTok(os.path.dirname(os.path.abspath(__file__))).start()
    srv = ThreadingHTTPServer(("", HTTP_PORT), Handler)
    srv.daemon_threads = True
    print("=" * 60)
    print(f" YouTubeServer is running on {local_ip()}:{HTTP_PORT}")
    print(" Open the YouTube app on the phone (same Wi-Fi).")
    if TIKTOK:
        print(" TikTok: log in once in the browser window, then open the TikTok app.")
    print(" Keep this window open. Close it to stop.")
    print("=" * 60, flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
