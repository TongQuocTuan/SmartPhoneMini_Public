# SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
"""Stream framing for the phone: YTS1 header + (type, len, data) records."""
import os
import shutil
import struct
import unicodedata


def find_ffmpeg():
    p = shutil.which("ffmpeg")
    if p:
        return p
    base = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Microsoft", "WinGet", "Packages")
    if os.path.isdir(base):
        for root, _dirs, files in os.walk(base):
            if "ffmpeg.exe" in files:
                return os.path.join(root, "ffmpeg.exe")
    return None


def header(w, h, fps, rate, ch, dur_ms, start_ms):
    return b"YTS1" + struct.pack("<HHHIBII", w, h, fps, rate, ch, dur_ms, start_ms)


def record(t, data):
    return t + struct.pack("<I", len(data)) + data


def _ok_char(c):
    o = ord(c)
    if o < 0x20:
        return False
    if o < 0x250:            # ASCII, Latin-1, Latin Extended-A/B
        return True
    if 0x1EA0 <= o <= 0x1EF9:  # Vietnamese precomposed
        return True
    return c in "\u2013\u2014\u2018\u2019\u201c\u201d\u2026"


def clean_title(s):
    s = unicodedata.normalize("NFC", s or "")
    s = "".join(c if _ok_char(c) else " " for c in s)
    s = s.replace("\u2013", "-").replace("\u2014", "-").replace("\u2018", "'").replace("\u2019", "'")
    s = s.replace("\u201c", '"').replace("\u201d", '"').replace("\u2026", "...")
    return " ".join(s.split())


def _read(f, n):
    b = b""
    while len(b) < n:
        c = f.read(n - len(b))
        if not c:
            return None
        b += c
    return b


def avi_records(f):
    """Yield (b'V'|b'A', payload) for every 00dc / 01wb chunk of an AVI stream.

    Works on a pipe: RIFF/LIST sizes may be bogus, so LIST headers are entered
    (only their 4-byte type is skipped) and every other chunk is read by its size.
    """
    if _read(f, 12) is None:
        return
    while True:
        hd = _read(f, 8)
        if hd is None:
            return
        cid, size = hd[:4], struct.unpack("<I", hd[4:])[0]
        if cid in (b"LIST", b"RIFF"):
            if _read(f, 4) is None:
                return
            continue
        data = _read(f, size + (size & 1))
        if data is None:
            return
        data = data[:size]
        if cid[2:] in (b"dc", b"db"):
            yield b"V", data
        elif cid[2:] == b"wb":
            yield b"A", data
        elif cid == b"idx1":
            return
