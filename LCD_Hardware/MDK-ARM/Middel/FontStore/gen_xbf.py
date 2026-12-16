# -*- coding: utf-8 -*-
"""
生成 emWin XBF PROP 格式中文字库（1bpp, 16x16）。

来源：Windows GDI (SimSun 宋体) 提取点阵。
输出：FontData_XBF.c / FontData_XBF.h，供 FontStore 中间层写入 W25Q128。

字符集由 CHARSET_MODE 决定：
  "GB2312_FULL" : 完整 GB2312（一级/二级汉字 + 图形符号，约 7445 个码点）
                  + ASCII 0x20~0x7E + SRC_TITLE，支持在界面上显示任意 GB2312 中文
  "TITLE"       : 仅 ASCII + SRC_TITLE（早期版本行为，字库约 160KB）

XBF PROP 格式（经 SEGGER 样例 ExtBinFont.xbf 反推 + 安富莱 font16 头对照）:
  [0..3]   'G','U','I','X'
  [4..5]   YSize
  [6..7]   (FontCvt 16px=16)
  [8..9]   (FontCvt 16px=14)
  [10..11] (FontCvt 16px=7)
  [12..13] (FontCvt 16px=11)
  [14..15] FirstChar
  [16..17] LastChar
  索引表: 每字符 6 字节 = U32 字模地址 + U16 字模长度
          索引 i 对应字符 FirstChar + i
  字模:   U16 XSize + U16 BytesPerLine + YSize 行点阵（MSB first, top-down）

索引表是"按 Unicode 码点连续范围"的稀疏表：未收录的码点索引项为 0。
因此 LAST_CHAR 由字符集最大码点自动决定，扩字符集会线性增加索引表大小。
"""
import ctypes
import os
import struct
from ctypes import wintypes

SRC_TITLE = "你好杨凯凯"
FONT_FACE = "SimSun"
FONT_H = 16

CHARSET_MODE = "GB2312_FULL"        # "GB2312_FULL" | "TITLE"
FIRST_CHAR = 0x20
FLASH_FONT_SIZE = 1024 * 1024       # 与 FontStore_Config.h 的 FONT_STORE_FLASH_FONT_SIZE 同步


def build_chars():
    """返回 {unicode_codepoint: char}"""
    chars = {}

    # ASCII 可打印字符始终收录
    for code in range(0x20, 0x7F):
        chars[code] = chr(code)

    # 完整 GB2312：遍历双字节区，用 gb2312 解码得到 Unicode 码点
    if CHARSET_MODE == "GB2312_FULL":
        for hi in range(0xA1, 0xF8):
            for lo in range(0xA1, 0xFF):
                try:
                    ch = bytes([hi, lo]).decode("gb2312")
                except UnicodeDecodeError:
                    continue
                chars.setdefault(ord(ch), ch)

    # 演示标题里的字符必定收录
    for ch in SRC_TITLE:
        chars.setdefault(ord(ch), ch)

    return chars


chars = build_chars()
LAST_CHAR = max(chars)
assert FIRST_CHAR <= LAST_CHAR <= 0xFFFF, "LastChar 必须能放进 U16 字段"

# ---------------------------------------------------------------- GDI 点阵
gdi = ctypes.windll.gdi32
user = ctypes.windll.user32

gdi.TextOutW.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int,
                         ctypes.c_wchar_p, ctypes.c_int]
gdi.TextOutW.restype = wintypes.BOOL
gdi.GetTextExtentPoint32W.argtypes = [wintypes.HDC, ctypes.c_wchar_p,
                                      ctypes.c_int, ctypes.c_void_p]
gdi.GetTextExtentPoint32W.restype = wintypes.BOOL
gdi.GetDIBits.argtypes = [wintypes.HDC, wintypes.HBITMAP, ctypes.c_uint,
                          ctypes.c_uint, ctypes.c_void_p, ctypes.c_void_p,
                          ctypes.c_uint]
gdi.GetDIBits.restype = ctypes.c_int


class LOGFONT(ctypes.Structure):
    _fields_ = [
        ("lfHeight", ctypes.c_long), ("lfWidth", ctypes.c_long),
        ("lfEscapement", ctypes.c_long), ("lfOrientation", ctypes.c_long),
        ("lfWeight", ctypes.c_long), ("lfItalic", ctypes.c_byte),
        ("lfUnderline", ctypes.c_byte), ("lfStrikeOut", ctypes.c_byte),
        ("lfCharSet", ctypes.c_byte), ("lfOutPrecision", ctypes.c_byte),
        ("lfClipPrecision", ctypes.c_byte), ("lfQuality", ctypes.c_byte),
        ("lfPitchAndFamily", ctypes.c_byte), ("lfFaceName", ctypes.c_wchar * 32),
    ]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wintypes.DWORD), ("biWidth", wintypes.LONG),
        ("biHeight", wintypes.LONG), ("biPlanes", wintypes.WORD),
        ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
        ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", wintypes.LONG),
        ("biYPelsPerMeter", wintypes.LONG), ("biClrUsed", wintypes.DWORD),
        ("biClrImportant", wintypes.DWORD),
    ]


class RGBQUAD(ctypes.Structure):
    _fields_ = [("rgbBlue", ctypes.c_byte), ("rgbGreen", ctypes.c_byte),
                ("rgbRed", ctypes.c_byte), ("rgbReserved", ctypes.c_byte)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", RGBQUAD * 2)]


class SIZE(ctypes.Structure):
    _fields_ = [("cx", ctypes.c_long), ("cy", ctypes.c_long)]


_hdc = user.GetDC(0)
_lf = LOGFONT()
_lf.lfHeight = -FONT_H
_lf.lfWidth = 0
_lf.lfWeight = 400
_lf.lfCharSet = 0
_lf.lfFaceName = FONT_FACE
_hfont = gdi.CreateFontIndirectW(ctypes.byref(_lf))
_oldfont = gdi.SelectObject(_hdc, _hfont)


def render_glyph(ch):
    """返回 (XSize, BytesPerLine, rows)，rows 为 top-down 的字节列表"""
    sz = SIZE()
    gdi.GetTextExtentPoint32W(_hdc, ch, 1, ctypes.byref(sz))
    xsize = max(1, sz.cx)
    if xsize > FONT_H:
        xsize = FONT_H
    bpl = (xsize + 7) // 8

    hdc_mem = gdi.CreateCompatibleDC(_hdc)
    hbmp = gdi.CreateBitmap(FONT_H, FONT_H, 1, 1, None)
    oldbmp = gdi.SelectObject(hdc_mem, hbmp)
    gdi.SetBkColor(hdc_mem, 0x000000)
    gdi.SetTextColor(hdc_mem, 0xFFFFFF)
    gdi.PatBlt(hdc_mem, 0, 0, FONT_H, FONT_H, 0x00000042)  # BLACKNESS

    if ch != " ":
        gdi.TextOutW(hdc_mem, 0, 0, ch, 1)

    bmi = BITMAPINFO()
    bmi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bmi.bmiHeader.biWidth = FONT_H
    bmi.bmiHeader.biHeight = FONT_H
    bmi.bmiHeader.biPlanes = 1
    bmi.bmiHeader.biBitCount = 1
    bmi.bmiHeader.biCompression = 0

    stride = ((FONT_H + 31) // 32) * 4
    buf = (ctypes.c_ubyte * (stride * FONT_H))()
    gdi.GetDIBits(hdc_mem, hbmp, 0, FONT_H, buf, ctypes.byref(bmi), 0)

    gdi.SelectObject(hdc_mem, oldbmp)
    gdi.DeleteObject(hbmp)
    gdi.DeleteDC(hdc_mem)

    # GetDIBits 是 bottom-up，转为 top-down；每行只取前 bpl 字节
    raw = []
    for y in range(FONT_H):
        off = y * stride
        raw.append(bytes(buf[off:off + bpl]))
    rows = list(reversed(raw))
    return xsize, bpl, rows


# ---------------------------------------------------------------- 生成字模
print("字符集模式:", CHARSET_MODE)
print("字符数:", len(chars), "索引范围: U+%04X ~ U+%04X" % (FIRST_CHAR, LAST_CHAR))

glyphs = {}
for code, ch in sorted(chars.items()):
    xsize, bpl, rows = render_glyph(ch)
    data = bytearray()
    data += struct.pack("<H", xsize)
    data += struct.pack("<H", bpl)
    for row in rows:
        data += row
    glyphs[code] = bytes(data)

# ---------------------------------------------------------------- 组装 XBF
header = bytearray()
header += b"GUIX"
header += struct.pack("<H", FONT_H)   # YSize
header += struct.pack("<H", FONT_H)   # 16px FontCvt
header += struct.pack("<H", 14)       # 16px FontCvt
header += struct.pack("<H", 7)        # 16px FontCvt
header += struct.pack("<H", 11)       # 16px FontCvt
header += struct.pack("<H", FIRST_CHAR)
header += struct.pack("<H", LAST_CHAR)
assert len(header) == 18

n_index = LAST_CHAR - FIRST_CHAR + 1
table_size = n_index * 6
data_start = 18 + table_size

index_table = bytearray(table_size)
data_area = bytearray()

for code, gdata in sorted(glyphs.items()):
    assert FIRST_CHAR <= code <= LAST_CHAR
    idx = (code - FIRST_CHAR) * 6
    struct.pack_into("<I", index_table, idx, data_start + len(data_area))
    struct.pack_into("<H", index_table, idx + 4, len(gdata))
    data_area += gdata

xbf = bytes(header) + bytes(index_table) + bytes(data_area)

gdi.SelectObject(_hdc, _oldfont)
gdi.DeleteObject(_hfont)
user.ReleaseDC(0, _hdc)

print("XBF 总大小: %d 字节 (%.1f KB) = 头 18 + 索引表 %d + 字模 %d" %
      (len(xbf), len(xbf) / 1024, table_size, len(data_area)))
print("字库区上限 %d，余量 %d (%.1f KB)" %
      (FLASH_FONT_SIZE, FLASH_FONT_SIZE - len(xbf), (FLASH_FONT_SIZE - len(xbf)) / 1024))
print("头部:", header.hex(" "))

# 字库必须完整放进 W25Q128 字库保留区，否则会覆盖后面的标记扇区
assert len(xbf) <= FLASH_FONT_SIZE, "XBF 超出 FONT_STORE_FLASH_FONT_SIZE，请增大字库区"

# ---------------------------------------------------------------- 自校验
def check(code, expect_len):
    idx = (code - FIRST_CHAR) * 6
    addr, ln = struct.unpack_from("<IH", xbf, 18 + idx)
    if addr == 0 or ln != expect_len or addr + ln > len(xbf):
        return False
    xs, bpl = struct.unpack_from("<HH", xbf, addr)
    return (0 < xs <= FONT_H) and (bpl == (xs + 7) // 8)


sample = [0x41] + [ord(c) for c in SRC_TITLE] + [0x4E2D, 0x6587, 0xFF0C, LAST_CHAR]
for code in sorted(set(c for c in sample if c in glyphs)):
    gd = glyphs[code]
    xs, bpl = struct.unpack_from("<HH", gd, 0)
    print("校验 U+%04X (XSize=%d, BPL=%d): %s" %
          (code, xs, bpl, "OK" if check(code, len(gd)) else "FAIL"))
    assert check(code, len(gd))

# ---------------------------------------------------------------- 输出 C 文件
BASE = os.path.dirname(os.path.abspath(__file__))
C_PATH = os.path.join(BASE, "FontData_XBF.c")
H_PATH = os.path.join(BASE, "FontData_XBF.h")

with open(C_PATH, "w", encoding="utf-8") as f:
    f.write('#include "FontData_XBF.h"\n\n')
    f.write("/*\n")
    f.write(" * XBF GB2312 16x16 字库（Unicode 编码）\n")
    f.write(" *\n")
    f.write(" * 来源：Windows GDI 从 SimSun 宋体提取 16x16 单色点阵，\n")
    f.write(" *       按 emWin XBF PROP 格式（1bpp）生成。\n")
    f.write(" * 字符集：%s\n" %
            ("完整 GB2312（汉字 + 图形符号）+ ASCII 0x20~0x7E + 演示标题"
             if CHARSET_MODE == "GB2312_FULL" else "ASCII 0x20~0x7E + 中文标题"))
    f.write(" *          \"%s\"，共 %d 个码点\n" % (SRC_TITLE, len(chars)))
    f.write(" * 索引范围：U+%04X ~ U+%04X（稀疏索引，未收录码点索引为空）\n" %
            (FIRST_CHAR, LAST_CHAR))
    f.write(" * 大小：%d 字节（索引表 %d，字模 %d），写入 W25Q128 字库区 0x%08X\n" %
            (len(xbf), table_size, len(data_area), 0))
    f.write(" *\n")
    f.write(" * 由 gen_xbf.py 生成，请勿手工编辑；增删字符改 CHARSET_MODE / SRC_TITLE 重跑。\n")
    f.write(" * FONT_STORE_EMBED_INTERNAL_IMAGE=0（默认）时整段数组不参与编译，省约 647KB\n")
    f.write(" * 内部 Flash；字库已存于外部 W25Q128。设 1 才把镜像编进内部 Flash 用于自写库。\n")
    f.write(" */\n")
    f.write('#include "FontStore_Config.h"\n')
    f.write('#if FONT_STORE_EMBED_INTERNAL_IMAGE\n')
    f.write("const uint8_t g_fontXbfImage[] = {\n")
    for i in range(0, len(xbf), 32):
        chunk = xbf[i:i + 32]
        f.write("    " + ", ".join("0x%02X" % b for b in chunk) + ",\n")
    f.write("};\n")
    f.write('#endif /* FONT_STORE_EMBED_INTERNAL_IMAGE */\n\n')
    f.write("/* 外部字库标记校验用的期望大小，仅 4 字节，始终编译（不随镜像开关消失） */\n")
    f.write("const uint32_t g_fontXbfImageSize = %dU;\n" % len(xbf))

with open(H_PATH, "w", encoding="utf-8") as f:
    f.write("#ifndef FONTDATA_XBF_H\n")
    f.write("#define FONTDATA_XBF_H\n\n")
    f.write("#include <stdint.h>\n\n")
    f.write("/* XBF GB2312 16x16 字库镜像（位于内部 Flash，首次上电写入 W25Q128） */\n")
    f.write("extern const uint8_t g_fontXbfImage[];\n")
    f.write("extern const uint32_t g_fontXbfImageSize;\n\n")
    f.write("#endif /* FONTDATA_XBF_H */\n")

print("已生成:", C_PATH, H_PATH)
