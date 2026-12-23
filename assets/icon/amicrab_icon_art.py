"""OpenClaw Companion application icon: the 48x48 source pixels.

A small beige CRT monitor with a half-open coral lobster pincer on its
screen and a turquoise speech bubble. The pincer points to the upper right,
with the joint at the lower left: a heavy upper jaw with a curled tip, a slim
lower jaw, and a dark gap between them.

Each character is one pixel. This file is the single source of truth for the
icon imagery. scripts/iconkit.py generates AmiCrab.info and the planar C
data (amicrab_icon_data.h) from it. No external bitmap or template icon is read.
The DiskObject metadata (tool type, stack, ToolTypes) is in
amicrab_icon_meta.py.

Legend (logical colours):
  .  transparent / Workbench background
  K  black outline            W  white highlight
  Q  turquoise bubble         q  dark turquoise bubble shade
  D  dark grey (stand, LED)   M  mid grey (reserved)
  B  beige casing             b  dark beige shade
  L  light beige highlight    C  coral claw
  c  dark coral claw shade    S  dark CRT screen (normal)
  G  lit CRT screen (selected)

Normal: dark screen, coral claw, plain turquoise bubble, LED off.
Selected: lit teal screen with white claw highlights, an ellipsis in the
bubble, and the LED lit.
"""

WIDTH = 48
HEIGHT = 48

# Exact RGB for the OS3.5+/3.2 ColorIcon (IFF FORM ICON) representation.
RGB = {
    "K": (0x00, 0x00, 0x00),
    "W": (0xFF, 0xFF, 0xFF),
    "Q": (0x2F, 0xC8, 0xC0),
    "q": (0x1A, 0x86, 0x82),
    "D": (0x4A, 0x4A, 0x4A),
    "M": (0x8C, 0x8C, 0x8C),
    "B": (0xD8, 0xC8, 0xA0),
    "b": (0xA4, 0x92, 0x74),
    "L": (0xF2, 0xEA, 0xD2),
    "C": (0xFF, 0x7A, 0x63),
    "c": (0xC4, 0x52, 0x40),
    "S": (0x12, 0x1E, 0x20),
    "G": (0x1C, 0x66, 0x62),
}
# Order of ColorIcon palette indices (index 0 = transparent).
COLORICON_ORDER = ".KWQqDMBbLCcSG"

# Classic planar fallback: 3 bitplanes, MagicWB-compatible 8-pen layout
# 0 grey(bg) 1 black 2 white 3 blue 4 dark grey 5 mid grey 6 beige 7 coral.
PLANAR_DEPTH = 3
PLANAR_PEN = {
    ".": 0, "K": 1, "W": 2, "Q": 3, "q": 4, "D": 4, "M": 5,
    "B": 6, "b": 4, "L": 2, "C": 7, "c": 7, "S": 1, "G": 4,
}
# Reference RGB of those pens (MagicWB standard), for previews only.
PLANAR_PREVIEW_RGB = [
    (0x95, 0x95, 0x95), (0x00, 0x00, 0x00), (0xFF, 0xFF, 0xFF), (0x3B, 0x67, 0xA2),
    (0x7B, 0x7B, 0x7B), (0xAF, 0xAF, 0xAF), (0xAA, 0x90, 0x7C), (0xFF, 0xA9, 0x97),
]
# OS 3.1 default 4-colour Workbench (planes 0-1 only), previews only.
FOUR_COLOUR_PREVIEW_RGB = [
    (0xAA, 0xAA, 0xAA), (0x00, 0x00, 0x00), (0xFF, 0xFF, 0xFF), (0x66, 0x88, 0xBB),
]

NORMAL = (
    "................................................",  #  0
    "................................................",  #  1
    "................................................",  #  2
    "................................................",  #  3
    "............................KKKKKKKKKKKKKKKKK...",  #  4
    "...........................KWWWQQQQQQQQQQQQQQK..",  #  5
    "..........................KWQQQQQQQQQQQQQQQQQqK.",  #  6
    "..........................KWQQQQQQQQQQQQQQQQQqK.",  #  7
    "..........................KQQQQQQQQQQQQQQQQQQqK.",  #  8
    "..........................KQQQQQQQQQQQQQQQQQQqK.",  #  9
    "..........................KQQQQQQQQQQQQQQQQQQqK.",  # 10
    "..........................KQQQQQQQQQQQQQQQQQQqK.",  # 11
    "..........................KQQQQQQQQQQQQQQQQQQqK.",  # 12
    "...........................KqQQQQQQQQQQQQQQqqK..",  # 13
    "............................KQQQKKKKKKKKKKKKK...",  # 14
    "............................KQQK................",  # 15
    "...........................KQK..................",  # 16
    "...KKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK.............",  # 17
    "..KKLLLLLLLLLLLLLLLLLLLLLLKKLLLLLLKK............",  # 18
    "..KLBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBbK............",  # 19
    "..KLBBbbbbbbbbbbbbbbbbbbbbbbbbbBBBbK............",  # 20
    "..KLBBbKSSSSSSSSSSSSSSSSSSSSSSKLBBbK............",  # 21
    "..KLBBbSSSSSSSSSSSSCCCCSSSSSSSSLBBbK............",  # 22
    "..KLBBbSSSSSSSSSSSCCCCCCCcSSSSSLBBbK............",  # 23
    "..KLBBbSSSSSSSSSSCCCCCcSSCcSSSSLBBbK............",  # 24
    "..KLBBbSSSSSSSSSCCCCCcSSSSSSSCSLBBbK............",  # 25
    "..KLBBbSSSSSSSSCCCCCcSSSSSSCCcSLBBbK............",  # 26
    "..KLBBbSSSSSSSCCCCCCcSSSSCCCcSSLBBbK............",  # 27
    "..KLBBbSSSSSSCCCCCCCcSSCCCCcSSSLBBbK............",  # 28
    "..KLBBbSSSSSCCCCCCCCCCCCCCcSSSSLBBbK............",  # 29
    "..KLBBbSSScSCCCCCCCCCCCCCccSSSSLBBbK............",  # 30
    "..KLBBbSScCcSCCCCCCCCCcccSSSSSSLBBbK............",  # 31
    "..KLBBbSScCCcScCccccccSSSSSSSSSLBBbK............",  # 32
    "..KLBBbSSSccSSSSSSSSSSSSSSSSSSSLBBbK............",  # 33
    "..KLBBbKSSSSSSSSSSSSSSSSSSSSSSKLBBbK............",  # 34
    "..KLBBBLLLLLLLLLLLLLLLLLLLLLLLLLBBbK............",  # 35
    "..KLBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBbK............",  # 36
    "..KLBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBbK............",  # 37
    "..KLBBbBbBbBbBBBBBBBBBBBBBBBDDBBBBbK............",  # 38
    "..KLBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBbK............",  # 39
    "..KKbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbKK............",  # 40
    "...KKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK.............",  # 41
    "..............KDDDDDDDDK........................",  # 42
    "..........KKKKKKKKKKKKKKKKKK....................",  # 43
    "..........KbbbbbbbbbbbbbbbbK....................",  # 44
    "..........KKKKKKKKKKKKKKKKKK....................",  # 45
    "................................................",  # 46
    "................................................",  # 47
)

SELECTED = (
    "................................................",  #  0
    "................................................",  #  1
    "................................................",  #  2
    "................................................",  #  3
    "............................KKKKKKKKKKKKKKKKK...",  #  4
    "...........................KWWWQQQQQQQQQQQQQQK..",  #  5
    "..........................KWQQQQQQQQQQQQQQQQQqK.",  #  6
    "..........................KWQQQQQQQQQQQQQQQQQqK.",  #  7
    "..........................KQQQKKKQQKKKQQKKKQQqK.",  #  8
    "..........................KQQQKKKQQKKKQQKKKQQqK.",  #  9
    "..........................KQQQKKKQQKKKQQKKKQQqK.",  # 10
    "..........................KQQQQQQQQQQQQQQQQQQqK.",  # 11
    "..........................KQQQQQQQQQQQQQQQQQQqK.",  # 12
    "...........................KqQQQQQQQQQQQQQQqqK..",  # 13
    "............................KQQQKKKKKKKKKKKKK...",  # 14
    "............................KQQK................",  # 15
    "...........................KQK..................",  # 16
    "...KKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK.............",  # 17
    "..KKLLLLLLLLLLLLLLLLLLLLLLKKLLLLLLKK............",  # 18
    "..KLBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBbK............",  # 19
    "..KLBBbbbbbbbbbbbbbbbbbbbbbbbbbBBBbK............",  # 20
    "..KLBBbKGGGGGGGGGGGGGGGGGGGGGGKLBBbK............",  # 21
    "..KLBBbGGGGGGGGGGGGWWWWGGGGGGGGLBBbK............",  # 22
    "..KLBBbGGGGGGGGGGGWCCCCCCcGGGGGLBBbK............",  # 23
    "..KLBBbGGGGGGGGGGWCCCCcGGCcGGGGLBBbK............",  # 24
    "..KLBBbGGGGGGGGGWCCCCcGGGGGGGWGLBBbK............",  # 25
    "..KLBBbGGGGGGGGWCCCCcGGGGGGWCcGLBBbK............",  # 26
    "..KLBBbGGGGGGGWCCCCCcGGGGWCCcGGLBBbK............",  # 27
    "..KLBBbGGGGGGWCCCCCCcGGWCCCcGGGLBBbK............",  # 28
    "..KLBBbGGGGGWCCCCCCCCWCCCCcGGGGLBBbK............",  # 29
    "..KLBBbGGGcGCCCCCCCCCCCCCccGGGGLBBbK............",  # 30
    "..KLBBbGGcCcGCCCCCCCCCcccGGGGGGLBBbK............",  # 31
    "..KLBBbGGcCCcGcCccccccGGGGGGGGGLBBbK............",  # 32
    "..KLBBbGGGccGGGGGGGGGGGGGGGGGGGLBBbK............",  # 33
    "..KLBBbKGGGGGGGGGGGGGGGGGGGGGGKLBBbK............",  # 34
    "..KLBBBLLLLLLLLLLLLLLLLLLLLLLLLLBBbK............",  # 35
    "..KLBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBbK............",  # 36
    "..KLBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBbK............",  # 37
    "..KLBBbBbBbBbBBBBBBBBBBBBBBBCCBBBBbK............",  # 38
    "..KLBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBbK............",  # 39
    "..KKbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbKK............",  # 40
    "...KKKKKKKKKKKKKKKKKKKKKKKKKKKKKKKK.............",  # 41
    "..............KDDDDDDDDK........................",  # 42
    "..........KKKKKKKKKKKKKKKKKK....................",  # 43
    "..........KbbbbbbbbbbbbbbbbK....................",  # 44
    "..........KKKKKKKKKKKKKKKKKK....................",  # 45
    "................................................",  # 46
    "................................................",  # 47
)
