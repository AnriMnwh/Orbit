"""Rasterises the Selawik Metro type scale and hero numerals into LVGL bitmap fonts.

Uses Microsoft's open-source Selawik typeface (SIL Open Font License, see
assets/fonts/Selawik-OFL.txt) across Light, Semilight, Regular, Semibold,
and Bold weights for authentic Zune / Windows Phone 8-10 typography.

  python3 tools/gen_fonts.py  -> main/assets/gen/fonts.c + fonts.h
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
FONTS_DIR = ROOT / "assets" / "fonts"
OUT = ROOT / "main" / "assets" / "gen"

ASCII = "".join(chr(c) for c in range(0x20, 0x7F))
EXTRA = "\u00B0\u00B1\u00B7\u00D7\u00F7\u2013\u2014\u2022"  # ° ± · × ÷ – — •
UI_CHARS = ASCII + EXTRA
DIGITS = "0123456789:"

# (c_name, ttf_file, pixel_size, chars, fallback_sym)
FONTS = [
    # Full UI type scale in Selawik
    ("font_selawik_sb_14", "selawksb.ttf", 14, UI_CHARS, "&lv_font_montserrat_14"),
    ("font_selawik_16",    "selawk.ttf",   16, UI_CHARS, "&lv_font_montserrat_16"),
    ("font_selawik_sb_16", "selawksb.ttf", 16, UI_CHARS, "&lv_font_montserrat_16"),
    ("font_selawik_20",    "selawk.ttf",   20, UI_CHARS, "&lv_font_montserrat_20"),
    ("font_selawik_24",    "selawk.ttf",   24, UI_CHARS, "&lv_font_montserrat_20"),
    ("font_selawik_l_28",  "selawksl.ttf", 28, UI_CHARS, "&lv_font_montserrat_20"),
    ("font_selawik_l_36",  "selawkl.ttf",  36, UI_CHARS, "&lv_font_montserrat_20"),
    ("font_selawik_l_48",  "selawkl.ttf",  48, UI_CHARS, "&lv_font_montserrat_20"),
    # Hero clock & Live Tile numerals
    ("font_num_hero_bold",  "selawksb.ttf", 142, DIGITS,             "NULL"),
    ("font_num_hero_light", "selawkl.ttf",  142, DIGITS,             "NULL"),
    ("font_num_big",        "selawkl.ttf",   84, DIGITS + ".-%\u00B0", "NULL"),
    ("font_num_mid",        "selawksl.ttf",  54, DIGITS + ".-%/ \u00B0", "NULL"),
]


def build(name, ttf_name, size, chars, fallback):
    ttf_path = FONTS_DIR / ttf_name
    font = ImageFont.truetype(str(ttf_path), size)
    ascent, descent = font.getmetrics()
    pad = max(size, 48)

    bitmap = bytearray()
    glyphs = []  # (bitmap_index, adv_w, box_w, box_h, ofs_x, ofs_y)
    codes = sorted(set(ord(c) for c in chars))
    for cp in codes:
        ch = chr(cp)
        im = Image.new("L", (size * 3 + pad, size * 3 + pad), 0)
        ImageDraw.Draw(im).text((pad, pad), ch, font=font, fill=255)
        adv = round(font.getlength(ch) * 16)
        box = im.getbbox()
        if box is None:
            glyphs.append((len(bitmap), adv, 0, 0, 0, 0))
            continue
        x0, y0, x1, y1 = box
        crop = im.crop(box)
        w, h = crop.size
        ox = x0 - pad
        oy = (pad + ascent) - y1
        assert 0 < w < 256 and 0 < h < 256, f"{name}: glyph {ch!r} size {w}x{h} out of uint8 range"
        assert -128 <= ox <= 127 and -128 <= oy <= 127, f"{name}: glyph {ch!r} offset ({ox},{oy}) out of int8 range"
        index = len(bitmap)
        # 4 bpp, one continuous nibble stream per glyph (LVGL "plain" format).
        nib = [min(15, (p + 8) >> 4) for p in crop.getdata()]
        if len(nib) % 2:
            nib.append(0)
        for a, b in zip(nib[0::2], nib[1::2]):
            bitmap.append((a << 4) | b)
        glyphs.append((index, adv, w, h, ox, oy))

    lo, hi = codes[0], codes[-1]
    assert hi - lo < 65535, f"{name}: unicode span too large for SPARSE_TINY"
    c = []
    c.append(f"static const uint8_t {name}_bitmap[] = {{")
    for o in range(0, len(bitmap), 24):
        c.append("    " + ",".join(str(b) for b in bitmap[o:o + 24]) + ",")
    c.append("};")
    c.append(f"static const lv_font_fmt_txt_glyph_dsc_t {name}_glyphs[] = {{")
    c.append("    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},")
    for (idx, adv, w, h, ox, oy) in glyphs:
        c.append(f"    {{.bitmap_index = {idx}, .adv_w = {adv}, .box_w = {w}, .box_h = {h}, "
                 f".ofs_x = {ox}, .ofs_y = {oy}}},")
    c.append("};")
    c.append(f"static const uint16_t {name}_unicode[] = {{ " + ", ".join(str(cp - lo) for cp in codes) + " };")
    c.append(f"static const lv_font_fmt_txt_cmap_t {name}_cmaps[] = {{{{")
    c.append(f"    .range_start = {lo}, .range_length = {hi - lo + 1}, .glyph_id_start = 1,")
    c.append(f"    .unicode_list = {name}_unicode, .glyph_id_ofs_list = NULL, .list_length = {len(codes)},")
    c.append("    .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY,")
    c.append("}};")
    c.append(f"static const lv_font_fmt_txt_dsc_t {name}_dsc = {{")
    c.append(f"    .glyph_bitmap = {name}_bitmap, .glyph_dsc = {name}_glyphs, .cmaps = {name}_cmaps,")
    c.append("    .kern_dsc = NULL, .kern_scale = 0, .cmap_num = 1, .bpp = 4, .kern_classes = 0,")
    c.append("    .bitmap_format = LV_FONT_FMT_TXT_PLAIN,")
    c.append("};")
    c.append(f"const lv_font_t {name} = {{")
    c.append("    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,")
    c.append("    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,")
    c.append(f"    .line_height = {ascent + descent}, .base_line = {descent},")
    c.append("    .subpx = LV_FONT_SUBPX_NONE, .underline_position = -4, .underline_thickness = 2,")
    c.append(f"    .dsc = &{name}_dsc, .fallback = {fallback}, .user_data = NULL,")
    c.append("};")
    c.append("")
    print(f"{name}: {ttf_name} {size}px, {len(codes)} glyphs, {len(bitmap) / 1024:.1f} KB")
    return c, len(bitmap)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    c = ["/* Generated by tools/gen_fonts.py. Do not edit. */", '#include "fonts.h"', ""]
    h = ["/* Generated by tools/gen_fonts.py. Do not edit. */", "#pragma once", '#include "lvgl.h"', ""]
    total = 0
    for name, ttf_name, size, chars, fallback in FONTS:
        lines, sz = build(name, ttf_name, size, chars, fallback)
        c += lines
        total += sz
        h.append(f"extern const lv_font_t {name};")
    (OUT / "fonts.c").write_text("\n".join(c) + "\n")
    (OUT / "fonts.h").write_text("\n".join(h) + "\n")
    print(f"Total font bitmap size: {total / 1024:.1f} KB")


if __name__ == "__main__":
    main()
