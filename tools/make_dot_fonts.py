#!/usr/bin/env python3
"""DOT OS Font Generator — generates LVGL 9 fonts:
1. main/ui/font_dot.c: Circular Dot-Matrix (Nothing OS / Ndot style) at 16, 24, 48 px
   with hand-crafted 5x7 dot grids + clean dot-composed Vietnamese diacritics.
2. main/ui/font_vi.c: Technical Monospace body fonts (DejaVuSansMono) at 12, 14, 20 px
   covering full ASCII + Vietnamese + symbols, falling back to lv_font_montserrat_N for LV_SYMBOL_*.
"""
import math
import os
import sys
import unicodedata
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MONO_TTF = "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf"
OUT_DOT_C = os.path.join(ROOT, "main", "ui", "font_dot.c")
OUT_VI_C = os.path.join(ROOT, "main", "ui", "font_vi.c")

VI_CHARS = (
    "aăâbcdđeêghiklmnoôơpqrstuưvxy"
    "àáảãạằắẳẵặầấẩẫậèéẻẽẹềếểễệìíỉĩịòóỏõọồốổỗộờớởỡợùúủũụừứửữựỳýỷỹỵ"
)
VI_ALL = VI_CHARS + VI_CHARS.upper()
EXTRA_CHARS = "°•·–—…×÷≤≥‹›▲▼◄►●○"

# Hand-crafted 5x7 dot-matrix glyphs (uppercase / digits / symbols — Nothing Ndot style)
# Each string has 7 rows of 5 chars ('#' = dot, '.' = empty).
DOT5X7 = {
    " ": [".....", ".....", ".....", ".....", ".....", ".....", "....."],
    "!": ["..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."],
    '"': [".#.#.", ".#.#.", ".....", ".....", ".....", ".....", "....."],
    "#": [".#.#.", "#####", ".#.#.", ".#.#.", "#####", ".#.#.", "....."],
    "$": ["..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."],
    "%": ["##..#", "##.#.", "..#..", ".#...", "#.##.", ".##..", "....."],
    "&": [".##..", "#..#.", ".##..", "#.#.#", "#..#.", ".##.#", "....."],
    "'": ["..#..", "..#..", ".....", ".....", ".....", ".....", "....."],
    "(": ["...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."],
    ")": [".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."],
    "*": [".....", "#.#.#", ".###.", "#####", ".###.", "#.#.#", "....."],
    "+": [".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."],
    ",": [".....", ".....", ".....", ".....", ".....", "..#..", ".#..."],
    "-": [".....", ".....", ".....", "#####", ".....", ".....", "....."],
    ".": [".....", ".....", ".....", ".....", ".....", ".##..", ".##.."],
    "/": ["....#", "...#.", "...#.", "..#..", ".#...", ".#...", "#...."],
    "0": [".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."],
    "1": ["..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."],
    "2": [".###.", "#...#", "....#", "..##.", ".#...", "#....", "#####"],
    "3": [".###.", "#...#", "....#", "..##.", "....#", "#...#", ".###."],
    "4": ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."],
    "5": ["#####", "#....", "####.", "....#", "....#", "#...#", ".###."],
    "6": [".###.", "#....", "####.", "#...#", "#...#", "#...#", ".###."],
    "7": ["#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."],
    "8": [".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."],
    "9": [".###.", "#...#", "#...#", ".####", "....#", "#...#", ".###."],
    ":": [".....", "..#..", "..#..", ".....", "..#..", "..#..", "....."],
    ";": [".....", "..#..", "..#..", ".....", "..#..", "..#..", ".#..."],
    "<": ["...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."],
    "=": [".....", ".....", "#####", ".....", "#####", ".....", "....."],
    ">": [".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."],
    "?": [".###.", "#...#", "....#", "..##.", "..#..", ".....", "..#.."],
    "@": [".###.", "#...#", "#.###", "#.#.#", "#.###", "#....", ".###."],
    "A": [".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "B": ["####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."],
    "C": [".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."],
    "D": ["####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."],
    "E": ["#####", "#....", "#....", "####.", "#....", "#....", "#####"],
    "F": ["#####", "#....", "#....", "####.", "#....", "#....", "#...."],
    "G": [".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".###."],
    "H": ["#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "I": [".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."],
    "J": ["..###", "...#.", "...#.", "...#.", "#..#.", "#..#.", ".##.."],
    "K": ["#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"],
    "L": ["#....", "#....", "#....", "#....", "#....", "#....", "#####"],
    "M": ["#...#", "##.##", "#.#.#", "#...#", "#...#", "#...#", "#...#"],
    "N": ["#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#", "#...#"],
    "O": [".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "P": ["####.", "#...#", "#...#", "####.", "#....", "#....", "#...."],
    "Q": [".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"],
    "R": ["####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"],
    "S": [".####", "#....", "#....", ".###.", "....#", "....#", "####."],
    "T": ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
    "U": ["#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "V": ["#...#", "#...#", "#...#", "#...#", ".#.#.", ".#.#.", "..#.."],
    "W": ["#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"],
    "X": ["#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"],
    "Y": ["#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."],
    "Z": ["#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"],
    "[": [".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."],
    "\\": ["#....", ".#...", ".#...", "..#..", "...#.", "...#.", "....#"],
    "]": [".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."],
    "^": ["..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....."],
    "_": [".....", ".....", ".....", ".....", ".....", ".....", "#####"],
    "`": [".#...", "..#..", ".....", ".....", ".....", ".....", "....."],
    "{": ["..##.", ".#...", ".#...", "#....", ".#...", ".#...", "..##."],
    "|": ["..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
    "}": [".##..", "...#.", "...#.", "....#", "...#.", "...#.", ".##.."],
    "~": [".....", ".#.#.", "#.#.#", ".....", ".....", ".....", "....."],
    "°": [".##..", "#..#.", ".##..", ".....", ".....", ".....", "....."],
    "•": [".....", ".....", ".###.", ".###.", ".###.", ".....", "....."],
    "·": [".....", ".....", ".....", "..#..", ".....", ".....", "....."],
    "–": [".....", ".....", ".....", ".###.", ".....", ".....", "....."],
    "—": [".....", ".....", ".....", "#####", ".....", ".....", "....."],
    "‹": [".....", "...#.", "..#..", ".#...", "..#..", "...#.", "....."],
    "›": [".....", ".#...", "..#..", "...#.", "..#..", ".#...", "....."],
    "▲": [".....", "..#..", ".###.", "#####", ".....", ".....", "....."],
    "▼": [".....", ".....", "#####", ".###.", "..#..", ".....", "....."],
    "●": [".....", ".###.", "#####", "#####", "#####", ".###.", "....."],
    "○": [".....", ".###.", "#...#", "#...#", "#...#", ".###.", "....."],
    "Đ": ["####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."],
}

# Lowercase 5x7 dot-matrix glyphs (crisp Nothing/TE style)
DOT5X7_LOWER = {
    "a": [".....", ".....", ".###.", "....#", ".####", "#...#", ".####"],
    "b": ["#....", "#....", "####.", "#...#", "#...#", "#...#", "####."],
    "c": [".....", ".....", ".###.", "#...#", "#....", "#...#", ".###."],
    "d": ["....#", "....#", ".####", "#...#", "#...#", "#...#", ".####"],
    "e": [".....", ".....", ".###.", "#...#", "#####", "#....", ".###."],
    "f": ["..##.", ".#..#", ".#...", "####.", ".#...", ".#...", ".#..."],
    "g": [".....", ".....", ".####", "#...#", ".####", "....#", ".###."],
    "h": ["#....", "#....", "####.", "#...#", "#...#", "#...#", "#...#"],
    "i": ["..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###."],
    "j": ["...#.", ".....", "..##.", "...#.", "...#.", "#..#.", ".##.."],
    "k": ["#....", "#....", "#..#.", "#.#..", "##...", "#.#..", "#..#."],
    "l": [".##..", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."],
    "m": [".....", ".....", "##.#.", "#.#.#", "#.#.#", "#...#", "#...#"],
    "n": [".....", ".....", "####.", "#...#", "#...#", "#...#", "#...#"],
    "o": [".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###."],
    "p": [".....", ".....", "####.", "#...#", "####.", "#....", "#...."],
    "q": [".....", ".....", ".####", "#...#", ".####", "....#", "....#"],
    "r": [".....", ".....", "#.##.", "##..#", "#....", "#....", "#...."],
    "s": [".....", ".....", ".####", "#....", ".###.", "....#", "####."],
    "t": [".#...", ".#...", "####.", ".#...", ".#...", ".#..#", "..##."],
    "u": [".....", ".....", "#...#", "#...#", "#...#", "#...#", ".####"],
    "v": [".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.."],
    "w": [".....", ".....", "#...#", "#...#", "#.#.#", "#.#.#", ".#.#."],
    "x": [".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#"],
    "y": [".....", ".....", "#...#", "#...#", ".####", "....#", ".###."],
    "z": [".....", ".....", "#####", "...#.", "..#..", ".#...", "#####"],
    "đ": ["...##", "....#", ".####", "#...#", "#...#", "#...#", ".####"],
}

# Combining mark Unicode codepoints -> dot overlay patterns
# Marks above are placed in 2-3 extra rows above the base letter (y=-3..-1 for uppercase,
# or y=-1..1 for lowercase). Marks below placed at y=8.
COMB_ACUTE = 0x0301
COMB_GRAVE = 0x0300
COMB_HOOK = 0x0309
COMB_TILDE = 0x0303
COMB_DOT_BELOW = 0x0323
COMB_CIRCUMFLEX = 0x0302
COMB_BREVE = 0x0306
COMB_HORN = 0x031B


def get_dot_grid(ch):
    """Returns list of (gx, gy) integer dot coordinates, grid width, and baseline_row.
    Base 5x7 rows occupy gy = 0..6 (baseline at gy = 6). Diacritics may extend to gy = -3..-1 or gy = 8.
    """
    if ch in DOT5X7:
        rows = DOT5X7[ch]
        pts = [(x, y) for y, r in enumerate(rows) for x, c in enumerate(r) if c == "#"]
        # Add crossbar dot for Đ
        if ch == "Đ":
            pts.append((0, 3))
        return pts, 5
    if ch in DOT5X7_LOWER:
        rows = DOT5X7_LOWER[ch]
        pts = [(x, y) for y, r in enumerate(rows) for x, c in enumerate(r) if c == "#"]
        return pts, 5

    # Decompose Vietnamese character (NFD)
    nfd = unicodedata.normalize("NFD", ch)
    base = nfd[0]
    marks = [ord(m) for m in nfd[1:]]
    is_lower = base.islower()
    if base in DOT5X7_LOWER:
        rows = list(DOT5X7_LOWER[base])
    elif base.upper() in DOT5X7:
        rows = list(DOT5X7[base.upper()])
    else:
        return [], 5

    # For lowercase 'i' with diacritic above, remove the dot on i (row 0)
    if base == "i" and any(m != COMB_DOT_BELOW for m in marks):
        rows[0] = "....."

    pts = set((x, y) for y, r in enumerate(rows) for x, c in enumerate(r) if c == "#")

    # Determine top row where diacritic sits
    # Lowercase vowels occupy rows 2..6 -> top_y = 0 (rows 0, 1)
    # Uppercase vowels occupy rows 0..6 -> top_y = -2 (rows -2, -1)
    top_y = 0 if is_lower else -2

    has_shape = False
    if COMB_CIRCUMFLEX in marks:
        has_shape = True
        pts.update([(2, top_y), (1, top_y + 1), (3, top_y + 1)])
    elif COMB_BREVE in marks:
        has_shape = True
        pts.update([(1, top_y), (3, top_y), (2, top_y + 1)])

    if COMB_HORN in marks:
        # Horn on right side of O/U
        hy = 1 if is_lower else 0
        pts.update([(4, hy), (5, hy)])

    tone_y = (top_y - 2) if has_shape else top_y
    if COMB_ACUTE in marks:
        pts.update([(3, tone_y), (2, tone_y + 1)])
    elif COMB_GRAVE in marks:
        pts.update([(1, tone_y), (2, tone_y + 1)])
    elif COMB_HOOK in marks:
        pts.update([(2, tone_y), (3, tone_y), (2, tone_y + 1)])
    elif COMB_TILDE in marks:
        pts.update([(1, tone_y + 1), (2, tone_y), (3, tone_y + 1)])

    if COMB_DOT_BELOW in marks:
        pts.add((2, 8))

    max_x = max([4] + [x for x, _ in pts])
    return sorted(pts), max_x + 1


def render_dot_glyph(ch, pitch, radius, ss=4):
    """Render circular dots for ch at pitch (px per grid cell) and dot radius (px).
    Returns (adv_w_16, box_w, box_h, ofs_x, ofs_y, rows_4bpp).
    """
    pts, gw = get_dot_grid(ch)
    # Narrow advance for space, punctuation, colon, dot
    if ch == " ":
        return round(pitch * 3.0 * 16), 0, 0, 0, 0, []
    if ch in (":", ".", ",", "!", "'", "|", "·"):
        adv_cells = 3.0
    elif ch in ("1", "I", "i", "l"):
        adv_cells = 5.0
    else:
        adv_cells = max(gw + 1.1, 6.1)

    if not pts:
        return round(pitch * adv_cells * 16), 0, 0, 0, 0, []

    # Baseline sits at bottom of row 6: y_px = (gy + 0.5) * pitch, baseline_px = 7.0 * pitch
    # Compute pixel bounding box
    min_x = min(x for x, _ in pts)
    max_x = max(x for x, _ in pts)
    min_y = min(y for _, y in pts)
    max_y = max(y for _, y in pts)

    # Center narrow glyphs like ':' nicely inside advance
    x_shift = 0.0
    if ch in (":", ".", ",", "!", "'", "|", "·"):
        x_shift = -1.0 * pitch

    pad = math.ceil(radius + 1)
    x0 = math.floor(min_x * pitch + x_shift) - pad
    x1 = math.ceil((max_x + 1) * pitch + x_shift) + pad
    y0 = math.floor(min_y * pitch) - pad
    y1 = math.ceil((max_y + 1) * pitch) + pad

    bw = max(1, x1 - x0)
    bh = max(1, y1 - y0)

    # Supersampled circular dot rasterization
    img = Image.new("L", (bw * ss, bh * ss), 0)
    dr = ImageDraw.Draw(img)
    r_ss = radius * ss
    for gx, gy in pts:
        cx = ((gx + 0.5) * pitch + x_shift - x0) * ss
        cy = ((gy + 0.5) * pitch - y0) * ss
        dr.ellipse((cx - r_ss, cy - r_ss, cx + r_ss, cy + r_ss), fill=255)

    img = img.resize((bw, bh), Image.Resampling.BOX)
    bb = img.getbbox()
    if not bb:
        return round(pitch * adv_cells * 16), 0, 0, 0, 0, []

    l, t, r, b = bb
    crop = img.crop(bb)
    cw, ch_px = r - l, b - t
    rows = []
    for yy in range(ch_px):
        row = []
        for xx in range(cw):
            v = crop.getpixel((xx, yy))
            row.append(min(15, (v + 8) // 17))
        rows.append(row)

    # LVGL ofs_x, ofs_y relative to baseline (baseline_y = 7.0 * pitch)
    baseline_y = round(7.0 * pitch)
    ofs_x = x0 + l
    ofs_y = baseline_y - (y0 + b)
    return round(pitch * adv_cells * 16), cw, ch_px, ofs_x, ofs_y, rows


def emit_lvgl_font(out, prefix, font_name, chars, render_fn, line_height, base_line,
                   cap_height, x_height, fallback_expr):
    bitmap = bytearray()
    dscs = []
    for ch in chars:
        adv, bw, bh, ox, oy, rows = render_fn(ch)
        nib = [v for row in rows for v in row]
        if len(nib) & 1:
            nib.append(0)
        idx = len(bitmap)
        for i in range(0, len(nib), 2):
            bitmap.append((nib[i] << 4) | nib[i + 1])
        dscs.append((idx, adv, bw, bh, ox, oy, ch))

    # Build cmaps: split into contiguous ASCII + sparse non-ASCII if needed, or single sparse cmap
    # Note: LVGL sparse tiny cmap requires offset <= 65535 from range_start.
    # Group into chunks where max - min < 65000 (all our chars are <= U+25CF, so range <= 9679 < 65535!).
    first = ord(chars[0])
    offs = [ord(c) - first for c in chars]
    assert offs[-1] < 65535, "Unicode span exceeds uint16_t"

    out.append(f"/* {font_name}: {len(chars)} glyphs, {len(bitmap)} bytes bitmap */")
    out.append(f"static LV_ATTRIBUTE_LARGE_CONST const uint8_t {prefix}bitmap[] = {{")
    for i in range(0, len(bitmap), 16):
        out.append("    " + ", ".join(f"0x{b:02x}" for b in bitmap[i:i + 16]) + ",")
    out.append("};")
    out.append(f"static const lv_font_fmt_txt_glyph_dsc_t {prefix}glyph[] = {{")
    out.append("    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},")
    for idx, adv, bw, bh, ox, oy, ch in dscs:
        out.append(
            f"    {{.bitmap_index = {idx}, .adv_w = {adv}, .box_w = {bw}, .box_h = {bh}, "
            f".ofs_x = {ox}, .ofs_y = {oy}}}, /* U+{ord(ch):04X} */"
        )
    out.append("};")
    out.append(f"static const uint16_t {prefix}ulist[] = {{")
    for i in range(0, len(offs), 12):
        out.append("    " + ", ".join(str(o) for o in offs[i:i + 12]) + ",")
    out.append("};")
    out.append(f"static const lv_font_fmt_txt_cmap_t {prefix}cmap[] = {{")
    out.append(
        f"    {{.range_start = {first}, .range_length = {offs[-1] + 1}, .glyph_id_start = 1, "
        f".unicode_list = {prefix}ulist, .glyph_id_ofs_list = NULL, .list_length = {len(offs)}, "
        f".type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}},"
    )
    out.append("};")
    out.append(f"static const lv_font_fmt_txt_dsc_t {prefix}dsc = {{")
    out.append(f"    .glyph_bitmap = {prefix}bitmap, .glyph_dsc = {prefix}glyph, .cmaps = {prefix}cmap, .kern_dsc = NULL,")
    out.append("    .kern_scale = 0, .cmap_num = 1, .bpp = 4, .kern_classes = 0, .bitmap_format = 0,")
    out.append("};")
    out.append(f"const lv_font_t {font_name} = {{")
    out.append("    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,")
    out.append("    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,")
    out.append(f"    .line_height = {line_height},")
    out.append(f"    .base_line = {base_line},")
    out.append("#if LV_VERSION_CHECK(9, 6, 0) || LVGL_VERSION_MAJOR >= 10")
    out.append(f"    .cap_height = {cap_height},")
    out.append(f"    .x_height = {x_height},")
    out.append("#endif")
    out.append("    .subpx = LV_FONT_SUBPX_NONE,")
    out.append("    .underline_position = -2,")
    out.append("    .underline_thickness = 1,")
    out.append("#if LV_VERSION_CHECK(9, 3, 0)")
    out.append("    .static_bitmap = 1,")
    out.append("#endif")
    out.append(f"    .dsc = &{prefix}dsc,")
    out.append(f"    .fallback = {fallback_expr},")
    out.append("    .user_data = NULL,")
    out.append("};")
    out.append("")
    return len(bitmap)


def generate_dot_fonts():
    # Charset for 16 and 24: full ASCII + Vietnamese + dot symbols
    cs_full = sorted(
        set(chr(c) for c in range(0x20, 0x7F))
        | set(VI_ALL)
        | set("°•·–—‹›▲▼●○"),
        key=ord,
    )
    # Charset for 48 (Hero clock / temp / stopwatch): compact digits + uppercase + punctuation
    cs_hero = sorted(
        set(" 0123456789:.-+/%°•·ABCDEFGHIJKLMNOPQRSTUVWXYZ"),
        key=ord,
    )

    out = [
        "/* DOT OS Circular Dot-Matrix Fonts (Ndot-style) — generated by tools/make_dot_fonts.py */",
        '#include "ui/font_dot.h"',
        '#include "ui/font_vi.h"',
        "",
    ]
    total = 0
    # 16 px: pitch 2.0 px, radius 0.78 px -> crisp tiny circular dots (base 10x14, with diacritics ~18 px)
    total += emit_lvgl_font(
        out, "dot16_", "font_dot_16", cs_full,
        lambda ch: render_dot_glyph(ch, pitch=2.0, radius=0.80),
        line_height=20, base_line=3, cap_height=14, x_height=10,
        fallback_expr="&font_vi_14",
    )
    # 24 px: pitch 3.0 px, radius 1.18 px -> bold crisp dots (base 15x21, with diacritics ~28 px)
    total += emit_lvgl_font(
        out, "dot24_", "font_dot_24", cs_full,
        lambda ch: render_dot_glyph(ch, pitch=3.0, radius=1.18),
        line_height=29, base_line=4, cap_height=21, x_height=15,
        fallback_expr="&font_vi_20",
    )
    # 48 px: pitch 6.0 px, radius 2.35 px -> iconic Nothing OS clock dots (30x42 px per digit!)
    total += emit_lvgl_font(
        out, "dot48_", "font_dot_48", cs_hero,
        lambda ch: render_dot_glyph(ch, pitch=6.0, radius=2.35),
        line_height=48, base_line=4, cap_height=42, x_height=30,
        fallback_expr="&font_dot_24",
    )

    with open(OUT_DOT_C, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Generated {OUT_DOT_C}: {total} bytes total bitmap")


def render_ttf_glyph(font, ch):
    adv = font.getlength(ch)
    pad = 48
    img = Image.new("L", (pad * 3, pad * 3), 0)
    ox, oy = pad, pad * 2
    ImageDraw.Draw(img).text((ox, oy), ch, font=font, fill=255, anchor="ls")
    bb = img.getbbox()
    if not bb:
        return round(adv * 16), 0, 0, 0, 0, []
    l, t, r, b = bb
    rows = []
    for y in range(t, b):
        rows.append([min(15, (img.getpixel((x, y)) + 8) // 17) for x in range(l, r)])
    return round(adv * 16), r - l, b - t, l - ox, oy - b, rows


def generate_vi_mono_fonts():
    cs = sorted(
        set(chr(c) for c in range(0x20, 0x7F))
        | set(VI_ALL)
        | set(EXTRA_CHARS),
        key=ord,
    )
    out = [
        "/* DOT OS Technical Monospace Body Fonts (DejaVuSansMono) — generated by tools/make_dot_fonts.py",
        " * Full ASCII + Vietnamese; falls back to lv_font_montserrat_N for LV_SYMBOL_* icons. */",
        '#include "ui/font_vi.h"',
        "",
    ]
    total = 0
    specs = [
        (12, 16, 3, 9, 7),
        (14, 19, 4, 10, 8),
        (20, 26, 5, 15, 11),
    ]
    for sz, lh, bl, ch_h, xh in specs:
        font = ImageFont.truetype(MONO_TTF, sz)
        total += emit_lvgl_font(
            out, f"vi{sz}_", f"font_vi_{sz}", cs,
            lambda ch, f=font: render_ttf_glyph(f, ch),
            line_height=lh, base_line=bl, cap_height=ch_h, x_height=xh,
            fallback_expr=f"&lv_font_montserrat_{sz}",
        )

    with open(OUT_VI_C, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Generated {OUT_VI_C}: {total} bytes total bitmap")


def main():
    generate_dot_fonts()
    generate_vi_mono_fonts()


if __name__ == "__main__":
    sys.exit(main())
