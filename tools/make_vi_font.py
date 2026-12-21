#!/usr/bin/env python3
# SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
"""Tao font LVGL bo sung chu tieng Viet (main/ui/font_vi.c) tu Montserrat-Medium.ttf cua LVGL.

  python tools/make_vi_font.py

Chi chua cac ky tu NGOAI ASCII (chu co dau, dau ngoac kep cong...); ky tu ASCII va bieu tuong
LV_SYMBOL_* lay tu lv_font_montserrat_N qua .fallback, nen cung metric (line_height, base_line)
voi font co san va bo cuc khong doi. Danh sach ky tu = bang chu cai tieng Viet + moi ky tu
ngoai ASCII xuat hien trong main/ui/i18n_vi.inc.
Can: Pillow (FreeType), fontTools.
"""
import os
import re
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TTF = os.path.join(ROOT, "managed_components", "lvgl__lvgl", "scripts", "generators", "built_in_font",
                   "Montserrat-Medium.ttf")
BUILTIN = os.path.join(ROOT, "managed_components", "lvgl__lvgl", "src", "font", "lv_font_montserrat_{}.c")
TABLE = os.path.join(ROOT, "main", "ui", "i18n_vi.inc")
OUT_C = os.path.join(ROOT, "main", "ui", "font_vi.c")
SIZES = [12, 14, 20, 28]

VI = ("aăâbcdđeêghiklmnoôơpqrstuưvxy"
      "àáảãạằắẳẵặầấẩẫậèéẻẽẹềếểễệìíỉĩịòóỏõọồốổỗộờớởỡợùúủũụừứửữựỳýỷỹỵ")
VI = VI + VI.upper()
EXTRA = "“”‘’–—…×÷≤≥€"
IN_BUILTIN = {0xB0, 0x2022}


def charset():
    cs = {c for c in VI + EXTRA if ord(c) > 0x7E}
    if os.path.exists(TABLE):
        txt = open(TABLE, encoding="utf-8").read()
        cs |= {c for c in txt if ord(c) > 0x7E}
    cs = {c for c in cs if ord(c) not in IN_BUILTIN and not (0xF000 <= ord(c) <= 0xF8FF)}
    return sorted(cs, key=ord)


def builtin_metrics(size):
    src = open(BUILTIN.format(size), encoding="utf-8").read()
    def num(key):
        return int(re.search(r"\." + key + r"\s*=\s*(-?\d+)", src).group(1))
    return {k: num(k) for k in ("line_height", "base_line", "underline_position", "underline_thickness",
                                 "cap_height", "x_height")}


def render(font, ch):
    """-> (adv_w*16, box_w, box_h, ofs_x, ofs_y, rows of 0..15)"""
    adv = font.getlength(ch)
    pad = 64
    img = Image.new("L", (pad * 3, pad * 3), 0)
    ox, oy = pad, pad * 2
    ImageDraw.Draw(img).text((ox, oy), ch, font=font, fill=255, anchor="ls")
    bb = img.getbbox()
    if not bb:
        return round(adv * 16), 0, 0, 0, 0, []
    l, t, r, b = bb
    rows = []
    for y in range(t, b):
        rows.append([(img.getpixel((x, y)) + 8) // 17 for x in range(l, r)])
    return round(adv * 16), r - l, b - t, l - ox, oy - b, rows


def adv_ratio(size, font):
    """Ty le do rong font co san / PIL tren ASCII 0x21-0x7E (lv_font_conv lam tron khac)."""
    src = open(BUILTIN.format(size), encoding="utf-8").read()
    advs = [int(a) for a in re.findall(r"\.adv_w = (\d+)", src)]
    b = sum(advs[2:96])   # id 2..95 = U+0021..U+007E
    p = sum(font.getlength(chr(c)) * 16 for c in range(0x21, 0x7F))
    return b / p


def gen_size(size, chars, out):
    font = ImageFont.truetype(TTF, size)
    m = builtin_metrics(size)
    k = adv_ratio(size, font)
    bitmap = bytearray()
    dscs = []
    for ch in chars:
        adv, bw, bh, ox, oy, rows = render(font, ch)
        adv = round(adv * k)
        nib = [v for row in rows for v in row]
        if len(nib) & 1:
            nib.append(0)
        idx = len(bitmap)
        for i in range(0, len(nib), 2):
            bitmap.append((nib[i] << 4) | nib[i + 1])
        dscs.append((idx, adv, bw, bh, ox, oy, ch))
    first = ord(chars[0])
    offs = [ord(c) - first for c in chars]
    p = f"vi{size}_"
    out.append(f"/* {size} px: {len(chars)} glyphs, {len(bitmap)} bytes bitmap */")
    out.append(f"static LV_ATTRIBUTE_LARGE_CONST const uint8_t {p}bitmap[] = {{")
    for i in range(0, len(bitmap), 16):
        out.append("    " + ", ".join(f"0x{b:02x}" for b in bitmap[i:i + 16]) + ",")
    out.append("};")
    out.append(f"static const lv_font_fmt_txt_glyph_dsc_t {p}glyph[] = {{")
    out.append("    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},")
    for idx, adv, bw, bh, ox, oy, ch in dscs:
        out.append(f"    {{.bitmap_index = {idx}, .adv_w = {adv}, .box_w = {bw}, .box_h = {bh}, "
                   f".ofs_x = {ox}, .ofs_y = {oy}}}, /* U+{ord(ch):04X} */")
    out.append("};")
    out.append(f"static const uint16_t {p}ulist[] = {{")
    for i in range(0, len(offs), 12):
        out.append("    " + ", ".join(str(o) for o in offs[i:i + 12]) + ",")
    out.append("};")
    out.append(f"static const lv_font_fmt_txt_cmap_t {p}cmap[] = {{")
    out.append(f"    {{.range_start = {first}, .range_length = {offs[-1] + 1}, .glyph_id_start = 1, "
               f".unicode_list = {p}ulist, .glyph_id_ofs_list = NULL, .list_length = {len(offs)}, "
               f".type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}},")
    out.append("};")
    out.append(f"static const lv_font_fmt_txt_dsc_t {p}dsc = {{")
    out.append(f"    .glyph_bitmap = {p}bitmap, .glyph_dsc = {p}glyph, .cmaps = {p}cmap, .kern_dsc = NULL,")
    out.append("    .kern_scale = 0, .cmap_num = 1, .bpp = 4, .kern_classes = 0, .bitmap_format = 0,")
    out.append("};")
    out.append(f"const lv_font_t font_vi_{size} = {{")
    out.append("    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,")
    out.append("    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,")
    out.append(f"    .line_height = {m['line_height']},")
    out.append(f"    .base_line = {m['base_line']},")
    out.append("#if LV_VERSION_CHECK(9, 6, 0) || LVGL_VERSION_MAJOR >= 10")
    out.append(f"    .cap_height = {m['cap_height']},")
    out.append(f"    .x_height = {m['x_height']},")
    out.append("#endif")
    out.append("    .subpx = LV_FONT_SUBPX_NONE,")
    out.append(f"    .underline_position = {m['underline_position']},")
    out.append(f"    .underline_thickness = {m['underline_thickness']},")
    out.append("#if LV_VERSION_CHECK(9, 3, 0)")
    out.append("    .static_bitmap = 1,")
    out.append("#endif")
    out.append(f"    .dsc = &{p}dsc,")
    out.append(f"    .fallback = &lv_font_montserrat_{size},   /* ASCII + LV_SYMBOL_* */")
    out.append("    .user_data = NULL,")
    out.append("};")
    out.append("")
    # kiem tra: do rong 'A' cua PIL khop font co san (adv_w cua glyph 'A' = id 34)
    src = open(BUILTIN.format(size), encoding="utf-8").read()
    advs = re.findall(r"\.adv_w = (\d+)", src)
    a_builtin = int(advs[34])
    a_pil = round(font.getlength("A") * 16 * k)
    return len(bitmap), a_builtin, a_pil


def main():
    chars = charset()
    out = ["/* Font bo sung chu tieng Viet cho LVGL: tao bang tools/make_vi_font.py, KHONG sua tay.",
           " * Nguon: Montserrat-Medium.ttf (SIL Open Font License), cung tep LVGL dung cho lv_font_montserrat_N.",
           " * Chi chua ky tu ngoai ASCII; phan con lai lay tu lv_font_montserrat_N (.fallback). */",
           '#include "ui/font_vi.h"', ""]
    total = 0
    for s in SIZES:
        n, ab, ap = gen_size(s, chars, out)
        total += n
        print(f"size {s}: {len(chars)} glyphs, {n} bytes; adv 'A' builtin {ab} pil {ap}")
    with open(OUT_C, "w", encoding="utf-8", newline="\r\n") as f:
        f.write("\n".join(out) + "\n")
    print(f"{OUT_C}: {total} bytes bitmap total")


if __name__ == "__main__":
    sys.exit(main())
