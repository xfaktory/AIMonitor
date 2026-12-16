#!/usr/bin/env python3
"""Сборка шрифтов Archangelsk для интерфейса AIMonitor.

TTF -> C-заголовок src/font_archangelsk.h с тремя VLW-шрифтами
(lgfx::VLWfont, 8 бит/пиксель, с антиалиасингом):
  * font_archangelsk_body  — основной текст (18 px);
  * font_archangelsk_title — заголовки, проценты, пустые состояния (26 px);
  * font_archangelsk_count — крупный счётчик сессий (40 px, только цифры).

Запуск из корня репозитория:
    .venv\\Scripts\\python.exe tools\\gen_fonts.py

Требуются Pillow и fontTools (pip install pillow fonttools).
"""

from pathlib import Path
import struct
import sys

from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parent.parent
TTF = ROOT / "tools" / "fonts" / "Archangelsk.ttf"
OUT = ROOT / "src" / "font_archangelsk.h"

ASCII = list(range(0x20, 0x7F))
CYRILLIC = [0x401, 0x451] + list(range(0x410, 0x450))
PUNCT = [
    0xAB, 0xBB, 0xB7, 0x2013, 0x2014, 0x2026, 0xB0, 0xB1, 0x2116, 0x20AC,
    0x2018, 0x2019, 0x201C, 0x201D, 0x201E, 0x2022, 0xD7, 0xF7,
]

# Имя набора -> (имя массива, размер в px, набор символов).
FONTS = [
    ("body", "font_archangelsk_body", 18, ASCII + CYRILLIC + PUNCT),
    ("title", "font_archangelsk_title", 26, ASCII + CYRILLIC + PUNCT),
    ("count", "font_archangelsk_count", 40, list(range(0x30, 0x3A)) + [0x20]),
]

VLW_VERSION = 3  # поле версии VLW, LovyanGFX его не читает

# Опорный символ для каждой гарнитуры: от его верха считается CAP_TOP.
REF_CHAR = {"body": "A", "title": "A", "count": "0"}


def rasterize(font, ch, size):
    """Рендерит глиф и возвращает (bitmap, w, h, dY, dX).

    dY — расстояние от базовой линии вверх до верха картинки,
    dX — смещение левого края картинки от курсора.
    """
    side = size * 3
    origin_x = size
    origin_y = size * 2
    img = Image.new("L", (side, side), 0)
    ImageDraw.Draw(img).text((origin_x, origin_y), ch, font=font, fill=255,
                             anchor="ls")
    box = img.getbbox()
    if box is None:
        return b"", 0, 0, 0, 0
    x0, y0, x1, y1 = box
    bitmap = img.crop(box).tobytes()
    return (bitmap, x1 - x0, y1 - y0, origin_y - y0, x0 - origin_x)


def build_font(key, size, codepoints, cmap):
    """Возвращает (vlw_bytes, metrics dict)."""
    font = ImageFont.truetype(str(TTF), size)
    ascent, descent = font.getmetrics()

    glyphs = []  # (unicode, w, h, advance, dY, dX, bitmap)
    missing = []
    for cp in codepoints:
        if cp not in cmap:
            missing.append(cp)
            continue
        ch = chr(cp)
        advance = int(round(font.getlength(ch)))
        if cp == 0x20 or advance <= 0:
            glyphs.append((cp, 0, 0, max(advance, 0), 0, 0, b""))
            continue
        bitmap, w, h, dy, dx = rasterize(font, ch, size)
        if w == 0 or h == 0:
            glyphs.append((cp, 0, 0, advance, 0, 0, b""))
            continue
        glyphs.append((cp, w, h, advance, dy, dx, bitmap))

    glyphs.sort(key=lambda g: g[0])

    max_ascent = ascent
    max_descent = descent
    for cp, w, h, advance, dy, dx, bitmap in glyphs:
        if w and h:
            max_ascent = max(max_ascent, dy)
            max_descent = max(max_descent, h - dy)

    header = struct.pack(">6I", len(glyphs), VLW_VERSION,
                         max_ascent + max_descent, 0, max_ascent, max_descent)
    records = bytearray()
    bitmaps = bytearray()
    for cp, w, h, advance, dy, dx, bitmap in glyphs:
        records += struct.pack(">7I", cp, h, w, advance, dy & 0xFFFF,
                               dx & 0xFF, 0)
        bitmaps += bitmap
    data = bytes(header) + bytes(records) + bytes(bitmaps)

    cap_dy = 0
    digit_dy = 0
    ref_dy = 0
    for cp, w, h, advance, dy, dx, bitmap in glyphs:
        if cp == ord("A"):
            cap_dy = dy
        if cp == ord("0"):
            digit_dy = dy
        if cp == ord(REF_CHAR[key]):
            ref_dy = dy
    metrics = {
        "size": size,
        "count": len(glyphs),
        "ascent": max_ascent,
        "descent": max_descent,
        "line": max_ascent + max_descent,
        "cap_dy": cap_dy,
        "digit_dy": digit_dy,
        "ref_dy": ref_dy,
        "cap_top": max_ascent - ref_dy,
        "digit_top": max_ascent - digit_dy,
        "missing": missing,
    }
    return data, metrics


def to_c_array(name, data):
    lines = ["const uint8_t %s[%d] = {" % (name, len(data))]
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        lines.append("    " + ",".join("0x%02X" % b for b in chunk) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    cmap = set(TTFont(str(TTF)).getBestCmap().keys())
    out = []
    out.append("// ВНИМАНИЕ: файл сгенерирован tools/gen_fonts.py — не править вручную.")
    out.append("//")
    out.append("// Шрифт: Archangelsk (Podobin Free Font, 2005), единицы 1000/em,")
    out.append("// Latin + Cyrillic. Источник: tools/fonts/Archangelsk.ttf.")
    out.append("//")
    out.append("// Формат данных — VLW для LovyanGFX (lgfx::VLWfont):")
    out.append("//   заголовок 24 байта: count, version, yAdvance, 0, ascent, descent;")
    out.append("//   далее count записей по 28 байт: unicode, height, width, xAdvance,")
    out.append("//   dY (от базовой линии вверх до верха глифа), dX, резерв;")
    out.append("//   далее битмапы width*height байт (8 бит на пиксель, 0 = прозрачный).")
    out.append("// Все поля — big-endian uint32.")
    out.append("")
    out.append("#pragma once")
    out.append("")
    out.append("#include <stdint.h>")
    out.append("")

    summary = []
    for key, name, size, cps in FONTS:
        data, metrics = build_font(key, size, cps, cmap)
        summary.append((key, name, size, data, metrics))
        out.append(to_c_array(name, data))
        out.append("")

    for key, name, size, data, metrics in summary:
        out.append("// %s: %d px, глифов %d, строка %d px (ascent %d, descent %d), "
                   "%d байт" % (key, size, metrics["count"], metrics["line"],
                                metrics["ascent"], metrics["descent"], len(data)))
    out.append("")
    for key, name, size, data, metrics in summary:
        upper = key.upper()
        out.append("constexpr int FONT_ARCHANGELSK_%s_PX = %d;" % (upper, size))
        out.append("constexpr int FONT_ARCHANGELSK_%s_LINE = %d;"
                   % (upper, metrics["line"]))
        out.append("// От верха ячейки текста до верха прописных букв/цифр.")
        out.append("constexpr int FONT_ARCHANGELSK_%s_CAP_TOP = %d;"
                   % (upper, metrics["cap_top"]))
        out.append("")

    OUT.write_text("\n".join(out), encoding="utf-8", newline="\n")

    for key, name, size, data, metrics in summary:
        print("%-5s %2dpx  glyphs=%3d  line=%2d  asc=%2d  desc=%2d  "
              "cap_top=%d  bytes=%d  missing=%s"
              % (key, size, metrics["count"], metrics["line"],
                 metrics["ascent"], metrics["descent"], metrics["cap_top"],
                 len(data),
                 ",".join("U+%04X" % cp for cp in metrics["missing"]) or "-"))
    print("written:", OUT.relative_to(ROOT), OUT.stat().st_size, "bytes")


if __name__ == "__main__":
    sys.exit(main())

