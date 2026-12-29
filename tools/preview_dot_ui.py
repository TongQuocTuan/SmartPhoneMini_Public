#!/usr/bin/env python3
"""DOT OS Visual Preview Renderer — renders 240x320 DOT OS screens at 2x scale
using the exact palettes (theme.c), circular dot glyphs (make_dot_fonts.py),
9x9 circular-dot icons (dot_gfx.c), and layout coordinates of DOT OS.
"""
import math
import os
import sys
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import make_dot_fonts as mdf

MONO = "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf"
F12 = ImageFont.truetype(MONO, 12)
F14 = ImageFont.truetype(MONO, 14)

PALETTES = {
    "nothing_red": {
        "name": "Nothing Red",
        "bg": (0x00, 0x00, 0x00),
        "surface": (0x0E, 0x0E, 0x10),
        "surface_hi": (0x1A, 0x1A, 0x1E),
        "dot_grid": (0x1F, 0x1F, 0x24),
        "border": (0x2E, 0x2E, 0x35),
        "ink": (0xF5, 0xF5, 0xF5),
        "muted": (0x8E, 0x8E, 0x93),
        "accent": (0xD7, 0x19, 0x21),
        "on_accent": (0xFF, 0xFF, 0xFF),
        "good": (0x30, 0xD1, 0x58),
    },
    "te_orange": {
        "name": "TE Orange",
        "bg": (0x0B, 0x0B, 0x0D),
        "surface": (0x15, 0x15, 0x19),
        "surface_hi": (0x22, 0x22, 0x28),
        "dot_grid": (0x25, 0x25, 0x2C),
        "border": (0x3A, 0x3A, 0x44),
        "ink": (0xF4, 0xF1, 0xEA),
        "muted": (0x9A, 0x98, 0x90),
        "accent": (0xFF, 0x55, 0x00),
        "on_accent": (0xFF, 0xFF, 0xFF),
        "good": (0x00, 0xC8, 0x53),
    },
    "amber": {
        "name": "Amber Terminal",
        "bg": (0x08, 0x06, 0x00),
        "surface": (0x14, 0x10, 0x04),
        "surface_hi": (0x22, 0x1B, 0x08),
        "dot_grid": (0x2A, 0x20, 0x06),
        "border": (0x4D, 0x3B, 0x0C),
        "ink": (0xFF, 0xB0, 0x00),
        "muted": (0x9E, 0x6E, 0x00),
        "accent": (0xFF, 0xD5, 0x4F),
        "on_accent": (0x08, 0x06, 0x00),
        "good": (0xFF, 0xB0, 0x00),
    },
    "paper": {
        "name": "Paper Light",
        "bg": (0xF2, 0xF1, 0xEC),
        "surface": (0xE6, 0xE4, 0xDC),
        "surface_hi": (0xD8, 0xD5, 0xCC),
        "dot_grid": (0xCB, 0xC8, 0xBE),
        "border": (0xB2, 0xAF, 0xA4),
        "ink": (0x14, 0x14, 0x14),
        "muted": (0x66, 0x64, 0x5C),
        "accent": (0xD7, 0x19, 0x21),
        "on_accent": (0xFF, 0xFF, 0xFF),
        "good": (0x1B, 0x8A, 0x3D),
    },
}

ICONS = {
    "clock": (
        ["..#####..", ".#.....#.", "#...#...#", "#...#...#", "#....##.#", "#.......#", "#.......#", ".#.....#.", "..#####.."],
        [".........", ".........", ".........", ".........", "....#....", ".........", ".........", ".........", "........."],
    ),
    "partly": (
        [".........", ".........", ".........", "..###....", ".#####...", "#######..", "#######..", ".#####...", "........."],
        ["......#..", ".....###.", "....#####", ".....###.", ".........", ".........", ".........", ".........", "........."],
    ),
    "ai": (
        ["..#.#.#..", ".#.#.#.#.", "#.#...#.#", ".#.....#.", "#.......#", ".#.....#.", "#.#...#.#", ".#.#.#.#.", "..#.#.#.."],
        [".........", ".........", ".........", "....#....", "...###...", "....#....", ".........", ".........", "........."],
    ),
    "settings": (
        ["....#....", ".#.###.#.", "..##.##..", ".##...##.", "##.....##", ".##...##.", "..##.##..", ".#.###.#.", "....#...."],
        [".........", ".........", ".........", ".........", "....#....", ".........", ".........", ".........", "........."],
    ),
    "torch": (
        [".........", ".........", ".........", "..#####..", "...###...", "...#.#...", "...###...", "...###...", "....#...."],
        [".#..#..#.", "..#.#.#..", ".........", ".........", ".........", "....#....", ".........", ".........", "........."],
    ),
    "rain": (
        [".........", "...###...", "..#####..", ".#######.", "#########", ".#######.", ".........", ".........", "........."],
        [".........", ".........", ".........", ".........", ".........", ".........", "..#.#.#..", ".#.#.#...", "..#.#.#.."],
    ),
    "sun": (
        ["....#....", ".#.....#.", "...###...", "..##.##..", "#.#...#.#", "..##.##..", "...###...", ".#.....#.", "....#...."],
        [".........", ".........", ".........", "....#....", "...###...", "....#....", ".........", ".........", "........."],
    ),
}


def make_bg(p):
    img = Image.new("RGB", (240, 320), p["bg"])
    px = img.load()
    for y in range(24, 316, 8):
        for x in range(8, 236, 8):
            px[x, y] = p["dot_grid"]
            if (x & 31) == 8 and ((y - 24) & 31) == 0:
                px[x + 1, y] = p["dot_grid"]
                px[x, y + 1] = p["dot_grid"]
                px[x + 1, y + 1] = p["dot_grid"]
    m = 4
    for i in range(4):
        px[m + i, 22] = p["border"]
        px[m, 22 + i] = p["border"]
        px[239 - m - i, 22] = p["border"]
        px[239 - m, 22 + i] = p["border"]
        px[m + i, 319 - m] = p["border"]
        px[m, 319 - m - i] = p["border"]
        px[239 - m - i, 319 - m] = p["border"]
        px[239 - m, 319 - m - i] = p["border"]
    return img


def draw_dot_text(img, x, y, text, pitch, radius, color, align="left"):
    glyphs = []
    total_w = 0.0
    for ch in text:
        pts, gw = mdf.get_dot_grid(ch)
        if ch == " ":
            adv = pitch * 3.0
        elif ch in (":", ".", ",", "!", "'", "|", "·"):
            adv = pitch * 3.0
        elif ch in ("1", "I", "i", "l"):
            adv = pitch * 5.0
        else:
            adv = pitch * max(gw + 1.1, 6.1)
        glyphs.append((ch, pts, adv))
        total_w += adv

    if align == "center":
        cx = x - total_w / 2.0
    elif align == "right":
        cx = x - total_w
    else:
        cx = float(x)

    dr = ImageDraw.Draw(img)
    for ch, pts, adv in glyphs:
        x_shift = -1.0 * pitch if ch in (":", ".", ",", "!", "'", "|", "·") else 0.0
        for gx, gy in pts:
            px = cx + (gx + 0.5) * pitch + x_shift
            py = y + (gy + 0.5) * pitch
            dr.ellipse((px - radius, py - radius, px + radius, py + radius), fill=color)
        cx += adv


def draw_icon(img, x, y, size, name, p, inverted=False):
    ink_rows, acc_rows = ICONS[name]
    c_ink = p["on_accent"] if inverted else p["ink"]
    c_acc = p["on_accent"] if inverted else p["accent"]
    pitch = max(2, size // 9)
    d = pitch - 1 if pitch >= 4 else 2
    ox = x + (size - pitch * 9) // 2 + (pitch - d) // 2
    oy = y + (size - pitch * 9) // 2 + (pitch - d) // 2
    dr = ImageDraw.Draw(img)
    for r in range(9):
        for c in range(9):
            if acc_rows[r][c] == "#":
                col = c_acc
            elif ink_rows[r][c] == "#":
                col = c_ink
            else:
                continue
            dr.ellipse((ox + c * pitch, oy + r * pitch, ox + c * pitch + d - 1, oy + r * pitch + d - 1), fill=col)


def draw_card(dr, x, y, w, h, p, radius=10, hi=False, fill=None, border=None):
    dr.rounded_rectangle(
        (x, y, x + w - 1, y + h - 1),
        radius=radius,
        fill=fill or (p["surface_hi"] if hi else p["surface"]),
        outline=border or (p["accent"] if hi else p["border"]),
        width=1,
    )


def draw_dot_bar(dr, x, y, w, h, segs, pct, p, use_accent=True):
    filled = (pct * segs + 50) // 100
    step = w // segs
    d = min(h, max(2, step - 2))
    ox = x + (w - step * segs) // 2 + (step - d) // 2
    oy = y + (h - d) // 2
    c_on = p["accent"] if use_accent else p["ink"]
    for i in range(segs):
        dr.ellipse((ox + i * step, oy, ox + i * step + d - 1, oy + d - 1), fill=c_on if i < filled else p["dot_grid"])


def draw_divider(dr, x, y, w, p):
    for xx in range(x, x + w - 2, 5):
        dr.ellipse((xx, y, xx + 1, y + 1), fill=p["border"])


def draw_statusbar(img, p, show_time=True, ai_active=False):
    dr = ImageDraw.Draw(img)
    if show_time:
        dr.text((10, 4), "09:42", font=F12, fill=p["ink"])
    if ai_active:
        dr.ellipse((117, 7, 123, 13), fill=p["accent"])
    # Battery dots
    for i in range(4):
        col = p["ink"] if i < 3 else p["border"]
        dr.ellipse((210 + i * 5, 9, 212 + i * 5, 11), fill=col)
    dr.text((184, 4), "84%", font=F12, fill=p["muted"])
    # Wi-Fi 3-col dots
    for col in range(3):
        for d in range(col + 1):
            dr.ellipse((162 + col * 5, 13 - d * 4, 164 + col * 5, 15 - d * 4), fill=p["ink"])


def draw_header(img, p, title):
    dr = ImageDraw.Draw(img)
    draw_card(dr, 10, 25, 34, 34, p, radius=17)
    dr.text((22, 34), "‹", font=F14, fill=p["ink"])
    draw_dot_text(img, 120, 35, title, 2.0, 0.80, p["ink"], align="center")
    draw_divider(dr, 10, 60, 220, p)


def screen_lockscreen(p):
    img = make_bg(p)
    draw_statusbar(img, p, show_time=False)
    dr = ImageDraw.Draw(img)
    dr.text((120, 38), "Thứ Sáu, 25 tháng 12", font=F12, fill=p["muted"], anchor="mt")
    draw_dot_text(img, 120, 68, "09", 6.0, 2.35, p["ink"], align="center")
    draw_dot_text(img, 120, 122, "42", 6.0, 2.35, p["accent"], align="center")
    draw_dot_bar(dr, 60, 182, 120, 6, 12, 65, p, use_accent=True)
    # Weather pill
    draw_card(dr, 44, 206, 152, 34, p, radius=17)
    draw_icon(img, 54, 212, 22, "partly", p)
    draw_dot_text(img, 84, 216, "24°", 2.0, 0.80, p["ink"])
    dr.text((124, 216), "Ít mây", font=F12, fill=p["muted"])
    dr.text((120, 294), "▲  Vuốt lên mở khóa", font=F12, fill=p["muted"], anchor="mt")
    return img


def screen_home_widgets(p):
    img = make_bg(p)
    draw_statusbar(img, p, show_time=True)
    dr = ImageDraw.Draw(img)
    # Clock widget
    draw_card(dr, 12, 30, 216, 96, p, radius=12)
    dr.text((24, 40), "T6, 25/12", font=F12, fill=p["muted"])
    dr.text((216, 40), "● 07:00", font=F12, fill=p["accent"], anchor="rt")
    draw_dot_text(img, 24, 68, "09:42", 6.0, 2.35, p["ink"])
    # Weather widget
    draw_card(dr, 12, 134, 104, 114, p, radius=12)
    dr.text((22, 144), "Thời tiết", font=F12, fill=p["muted"])
    draw_icon(img, 78, 158, 28, "partly", p)
    draw_dot_text(img, 22, 198, "24°", 3.0, 1.18, p["ink"])
    dr.text((22, 226), "Ít mây", font=F12, fill=p["muted"])
    # XiaoZhi widget
    draw_card(dr, 124, 134, 104, 114, p, radius=12)
    dr.text((134, 144), "XiaoZhi", font=F12, fill=p["muted"])
    dr.ellipse((211, 146, 218, 153), fill=p["good"])
    draw_icon(img, 156, 170, 40, "ai", p)
    dr.text((134, 226), "Sẵn sàng", font=F12, fill=p["ink"])
    # Page dots
    dr.rounded_rectangle((108, 254, 122, 259), radius=2, fill=p["accent"])
    dr.ellipse((128, 254, 133, 259), fill=p["border"])
    # Dock
    draw_card(dr, 12, 262, 216, 50, p, radius=16)
    for i, nm in enumerate(["clock", "partly", "ai", "settings"]):
        draw_icon(img, 26 + i * 52, 275, 24, nm, p)
    return img


def screen_home_grid(p):
    img = make_bg(p)
    draw_statusbar(img, p, show_time=True)
    dr = ImageDraw.Draw(img)
    tiles = [
        (0, 0, "clock", "Đồng hồ", False),
        (1, 0, "partly", "Thời tiết", False),
        (0, 1, "ai", "Trợ lý", False),
        (1, 1, "settings", "Cài đặt", False),
        (0, 2, "torch", "Đèn pin", True),
    ]
    for col, row, ic, lbl, active in tiles:
        x, y = 12 + col * 112, 30 + row * 74
        draw_card(dr, x, y, 104, 68, p, radius=12,
                  fill=p["accent"] if active else p["surface"],
                  border=p["accent"] if active else p["border"])
        draw_icon(img, x + 38, y + 10, 28, ic, p, inverted=active)
        dr.text((x + 52, y + 48), lbl, font=F12, fill=p["on_accent"] if active else p["ink"], anchor="mt")
    # Brand tile
    draw_card(dr, 124, 30 + 2 * 74, 104, 68, p, radius=12)
    draw_dot_text(img, 176, 30 + 2 * 74 + 16, "DOT OS", 2.0, 0.80, p["ink"], align="center")
    dr.text((176, 30 + 2 * 74 + 42), "v1.0.0", font=F12, fill=p["accent"], anchor="mt")
    # Page dots
    dr.ellipse((108, 254, 113, 259), fill=p["border"])
    dr.rounded_rectangle((119, 254, 133, 259), radius=2, fill=p["accent"])
    # Dock
    draw_card(dr, 12, 262, 216, 50, p, radius=16)
    for i, nm in enumerate(["clock", "partly", "ai", "settings"]):
        draw_icon(img, 26 + i * 52, 275, 24, nm, p)
    return img


def screen_assistant(p):
    img = make_bg(p)
    draw_statusbar(img, p, show_time=True, ai_active=True)
    draw_header(img, p, "TRỢ LÝ")
    dr = ImageDraw.Draw(img)
    # 15x7 Dot-Matrix Stage (Listening waveform)
    draw_card(dr, 12, 68, 216, 82, p, radius=12)
    cols, rows = 15, 7
    pitch = 12
    ox = 12 + (216 - cols * pitch) // 2
    oy = 68 + (82 - rows * pitch) // 2
    heights = [1, 1, 2, 2, 3, 2, 3, 3, 3, 2, 3, 2, 2, 1, 1]
    for c in range(cols):
        h = heights[c]
        for r in range(rows):
            dy = abs(r - 3)
            cx = ox + c * pitch + 2
            cy = oy + r * pitch + 2
            if dy <= h:
                col = p["accent"] if (abs(c - 7) <= 2 or dy == h) else p["ink"]
                d = 8 - dy
                off = (8 - d) // 2
                dr.ellipse((cx + off, cy + off, cx + off + d, cy + off + d), fill=col)
            else:
                dr.ellipse((cx + 3, cy + 3, cx + 5, cy + 5), fill=p["dot_grid"])
    # Status row
    dr.ellipse((62, 159, 68, 165), fill=p["accent"])
    dr.text((74, 156), "ĐANG NGHE...", font=F12, fill=p["muted"])
    # Terminal chat box
    draw_card(dr, 12, 174, 216, 94, p, radius=10)
    dr.text((20, 182), "> Thời tiết Hà Nội hôm nay?", font=F12, fill=p["muted"])
    dr.text((20, 204), "● Hà Nội hôm nay 24°C,", font=F12, fill=p["ink"])
    dr.text((20, 222), "  trời ít mây, gió nhẹ", font=F12, fill=p["ink"])
    dr.text((20, 240), "  12 km/h, không mưa.", font=F12, fill=p["ink"])
    # PTT button
    draw_card(dr, 12, 274, 216, 38, p, radius=19, fill=p["accent"], border=p["accent"])
    dr.text((120, 286), "●  Đang nghe...", font=F14, fill=p["on_accent"], anchor="mt")
    return img


def screen_weather(p):
    img = make_bg(p)
    draw_statusbar(img, p, show_time=True)
    draw_header(img, p, "THỜI TIẾT")
    dr = ImageDraw.Draw(img)
    # Hero
    draw_card(dr, 12, 68, 216, 86, p, radius=10)
    draw_dot_text(img, 24, 78, "24°", 6.0, 2.35, p["ink"])
    draw_icon(img, 168, 78, 44, "partly", p)
    dr.text((24, 134), "Ít mây", font=F12, fill=p["ink"])
    dr.text((216, 134), "H:27°  L:19°", font=F12, fill=p["accent"], anchor="rt")
    # Metrics
    draw_card(dr, 12, 162, 104, 56, p, radius=10)
    dr.text((22, 170), "Độ ẩm", font=F12, fill=p["muted"])
    draw_dot_text(img, 22, 186, "68%", 2.0, 0.80, p["ink"])
    draw_dot_bar(dr, 22, 206, 80, 5, 10, 68, p, use_accent=True)

    draw_card(dr, 124, 162, 104, 56, p, radius=10)
    dr.text((134, 170), "Gió", font=F12, fill=p["muted"])
    draw_dot_text(img, 134, 188, "12", 2.0, 0.80, p["ink"])
    dr.text((168, 192), "km/h", font=F12, fill=p["muted"])

    # Forecast
    draw_card(dr, 12, 226, 216, 86, p, radius=10)
    days = [("Hôm nay", "partly", "19°", "27°", 10, 28),
            ("T7", "sun", "20°", "29°", 14, 28),
            ("CN", "rain", "18°", "24°", 4, 24)]
    for i, (dn, ic, lo, hi, bx, bw) in enumerate(days):
        y = 234 + i * 26
        dr.text((22, y + 2), dn, font=F12, fill=p["ink"])
        draw_icon(img, 80, y, 18, ic, p)
        dr.text((112, y + 2), lo, font=F12, fill=p["muted"])
        dr.rounded_rectangle((144, y + 8, 186, y + 12), radius=2, fill=p["dot_grid"])
        dr.rounded_rectangle((144 + bx, y + 8, 144 + bx + bw, y + 12), radius=2, fill=p["accent"])
        dr.text((196, y + 2), hi, font=F12, fill=p["ink"])
    return img


def screen_settings_palettes(p, active_key):
    img = make_bg(p)
    draw_statusbar(img, p, show_time=True)
    draw_header(img, p, "GIAO DIỆN")
    dr = ImageDraw.Draw(img)
    dr.ellipse((14, 74, 19, 79), fill=p["accent"])
    dr.text((24, 70), "BẢNG MÀU DOT-MATRIX", font=F12, fill=p["muted"])
    keys = ["nothing_red", "te_orange", "amber", "paper"]
    for i, k in enumerate(keys):
        pal = PALETTES[k]
        y = 88 + i * 44
        sel = (k == active_key)
        dr.rounded_rectangle((12, y, 227, y + 37), radius=10, fill=p["surface"],
                             outline=p["accent"] if sel else p["border"], width=2 if sel else 1)
        dr.text((22, y + 12), "●" if sel else "○", font=F12, fill=p["accent"] if sel else p["muted"])
        dr.text((38, y + 12), pal["name"], font=F12, fill=p["ink"])
        for j, c in enumerate([pal["bg"], pal["ink"], pal["accent"]]):
            cx = 178 + j * 14
            dr.ellipse((cx, y + 13, cx + 10, y + 23), fill=c, outline=pal["border"])
    # Brightness slider
    dr.ellipse((14, 270, 19, 275), fill=p["accent"])
    dr.text((24, 266), "ĐỘ SÁNG · 80%", font=F12, fill=p["muted"])
    dr.rounded_rectangle((12, 282, 227, 311), radius=8, fill=p["surface"], outline=p["border"])
    dr.rounded_rectangle((13, 283, 184, 310), radius=7, fill=p["accent"])
    for x in range(44, 218, 12):
        dr.ellipse((x, 295, x + 2, 297), fill=p["bg"])
    return img


def make_sheet(imgs, titles, out_path, scale=2):
    w, h = 240 * scale, 320 * scale
    pad = 24
    hdr = 34
    cols = len(imgs)
    sheet = Image.new("RGB", (cols * w + (cols + 1) * pad, h + hdr + pad * 2), (18, 18, 22))
    dr = ImageDraw.Draw(sheet)
    tf = ImageFont.truetype(MONO, 16)
    for i, (im, title) in enumerate(zip(imgs, titles)):
        x = pad + i * (w + pad)
        dr.text((x + w // 2, pad + 6), title, font=tf, fill=(235, 235, 240), anchor="mt")
        big = im.resize((w, h), Image.Resampling.NEAREST)
        dr.rounded_rectangle((x - 3, pad + hdr - 3, x + w + 2, pad + hdr + h + 2),
                             radius=16, outline=(70, 70, 80), width=2)
        sheet.paste(big, (x, pad + hdr))
    sheet.save(out_path)
    print(f"Saved {out_path}")


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "preview")
    os.makedirs(out_dir, exist_ok=True)

    p = PALETTES["nothing_red"]
    make_sheet(
        [screen_lockscreen(p), screen_home_widgets(p), screen_home_grid(p), screen_assistant(p), screen_weather(p)],
        ["LOCKSCREEN", "HOME WIDGETS", "APP GRID", "XIAOZHI AI", "WEATHER"],
        os.path.join(out_dir, "dot_os_screens.png"),
        scale=2,
    )
    make_sheet(
        [
            screen_settings_palettes(PALETTES["nothing_red"], "nothing_red"),
            screen_settings_palettes(PALETTES["te_orange"], "te_orange"),
            screen_settings_palettes(PALETTES["amber"], "amber"),
            screen_settings_palettes(PALETTES["paper"], "paper"),
        ],
        ["NOTHING RED", "TE ORANGE", "AMBER TERMINAL", "PAPER LIGHT"],
        os.path.join(out_dir, "dot_os_palettes.png"),
        scale=2,
    )


if __name__ == "__main__":
    main()
