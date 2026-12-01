#!/usr/bin/env python3
"""Write games/sprites.s, the Mode 1 bitmaps for invaders and snake.

Pixels: . black, G green (logical 1), R red (logical 2), W white (logical 3).

A Mode 1 byte is four pixels; pixel p (0 = left) is bit 7-p (high colour
bit) and bit 3-p (low bit). A character cell is eight such bytes, one per
scanline, so an 8-row sprite on a character row is column-major: each
byte column is eight consecutive screen bytes, and the columns of one
character row follow each other. The engine copies those cells in one run.

Windows are six byte columns: a blank column either side of a 16-pixel
sprite, so redrawing one 4 px or 2 px further along also wipes the edge it
left. Moving sprites come as a pair, the second shifted 2 px right, which
lets them step 2 px at a time.

Usage: python3 games/sprites.py > games/sprites.s
"""

import math

SQUID = (
    """
    ....WW....WW....
    ...WWWWWWWWWW...
    ..WW.WWW.WWW.WW.
    .WWWWWWWWWWWWWW.
    .WW.W.WWWWWW.W.W
    ....WW....WW....
    ...WW......WW...
    ..W..........W..
    """,
    """
    ....WW....WW....
    ...WWWWWWWWWW...
    ..WW.WWW.WWW.WW.
    .WWWWWWWWWWWWWW.
    .WW.W.WWWWWW.W.W
    ...W.W....W.W...
    ....WW....WW....
    ...W........W...
    """,
)

CRAB = (
    """
    ..R..........R..
    ...R........R...
    ..RRRRRRRRRRRR..
    .RR..RRRRRR..RR.
    RRRRRRRRRRRRRRRR
    ..RRR..RR..RRR..
    .R..R......R..R.
    ..R..........R..
    """,
    """
    ..R..........R..
    .R.R........R.R.
    ..RRRRRRRRRRRR..
    .RR..RRRRRR..RR.
    RRRRRRRRRRRRRRRR
    ...RR..RR..RR...
    ..R.R......R.R..
    .R...R....R...R.
    """,
)

OCTOPUS = (
    """
    ...G........G...
    ....G......G....
    ..GGGGGGGGGGGG..
    .GGG.GG..GG.GGG.
    GGGGGGGGGGGGGGGG
    ..G.GGG..GGG.G..
    ...G........G...
    ..G..........G..
    """,
    """
    ...G........G...
    G...G......G...G
    ..GGGGGGGGGGGG..
    .GGG.GG..GG.GGG.
    GGGGGGGGGGGGGGGG
    ....GG....GG....
    ...G.G....G.G...
    ..G..........G..
    """,
)

CANNON = """
    ......GGGG......
    ......GGGG......
    ......GGGG......
    ....GGGGGGGG....
    ..GGGGGGGGGGGG..
    .GGGGGGGGGGGGGG.
    GGGGGGGGGGGGGGGG
    GGGGGGGGGGGGGGGG
    """

UFO = """
    .....RRRRRR.....
    ...RRRRRRRRRR...
    ..RRRRRRRRRRRR..
    .RR.R.RR.RR.R.RR
    .RRRRRRRRRRRRRR.
    ...RRR....RRR...
    ..R........R....
    ................
    """

BOOM = """
    W...W......W...W
    .W...W....W...W.
    ..W...W..W...W..
    ...W...WW...W...
    ..W...W..W...W..
    .W...W....W...W.
    W...W......W...W
    ................
    """

BOMBS = (
    """
    RR..
    ..RR
    RR..
    ..RR
    RR..
    ..RR
    RR..
    ..RR
    """,
    """
    ..RR
    RR..
    ..RR
    RR..
    ..RR
    RR..
    ..RR
    RR..
    """,
    """
    .RR.
    .RR.
    ..RR
    ..RR
    ..RR
    ..RR
    ..RR
    .RR.
    """,
)

BUNKER = """
    .G.GGGGGGGGGGGGGGGGGG.G.
    GGGGGGGGGGGGGGGGGGGGGGGG
    GGGGGGGGGGGGGGGGGGGGGGGG
    GGGGGGGGGGGGGGGGGGGGGGGG
    GGGGGGGGGGGGGGGGGGGGGGGG
    GGGGGGGGGGGGGGGGGGGGGGGG
    GGGGGGGGGGGGGGGGGGGGGGGG
    GGGGGGGGGGGGGGGGGGGGGGGG
    GGGGGGGGG.G..G.GGGGGGGGG
    GGGGGGGG........GGGGGGGG
    GGGGGGGG........GGGGGGGG
    GGGGGGGG........GGGGGGGG
    GGGGGGGG........GGGGGGGG
    GGGGGGGG........GGGGGGGG
    GGGGGGGG........GGGGGGGG
    GGGGGGGG........GGGGGGGG
    """

# Snake's 8x8 cells: one Mode-1 character cell each (two byte columns).
SN_HEAD_U = """
..GGGG..
.GGGGGG.
GGWWGGGG
GGGGGGGG
GGGGGGGG
.GGGGGG.
..GGGG..
...GG...
"""

SN_HEAD_D = """
...GG...
..GGGG..
.GGGGGG.
GGGGGGGG
GGGGGGGG
GGGGWWGG
.GGGGGG.
..GGGG..
"""

SN_HEAD_L = """
..GGGG..
.GGGGGG.
WWGGGGGG
GGGGGGGG
GGGGGGGG
.GGGGGG.
..GGGG..
...GG...
"""

SN_HEAD_R = """
..GGGG..
.GGGGGG.
GGGGGGWW
GGGGGGGG
GGGGGGGG
.GGGGGG.
..GGGG..
...GG...
"""

SN_BODY = """
..GGGG..
.GGGGGG.
GGGWGGGG
GGGGWGGG
GGGGWGGG
.GGGGGG.
..GGGG..
...GG...
"""

SN_TAIL = """
........
...GG...
..GGGG..
.GGGGGG.
.GGGGGG.
..GGGG..
...GG...
........
"""

SN_APPLE0 = """
...G....
..GG....
.RRRR...
RRWWRR..
.RRRRR..
..RRR...
...R....
........
"""

SN_APPLE1 = """
...G....
..GGG...
.RRRRR..
RRWWRRR.
.RRRRRR.
..RRRR..
...RR...
........
"""

SN_BONUS0 = """
........
.R..R...
.RRRRR..
RRWWRRR.
.RRRRR..
..RRR...
...R....
........
"""

SN_BONUS1 = """
........
R....R..
RRRRRRR.
RWWRWRR.
RRRRRRR.
.RRRRR..
..RRR...
........
"""

SN_ROCK = """
........
..WWWW..
.WW.WWW.
WWWW.WWW
WWW.WWWW
.WWWWWW.
..WWWW..
........
"""

SN_WALL = """
WWWWWWWW
W.W.W.W.
WWWWWWWW
.W.W.W.W
WWWWWWWW
W.W.W.W.
WWWWWWWW
.W.W.W.W
"""

# Asteroids: 16x16 pointy hollow triangles, tip = facing.
# 0=N then clockwise 45°. Shared geometry for all headings.

def _ship16(n, ne, e, se, s, sw, w, nw, nne):
    g = [line.strip() for line in nne.strip().splitlines()]
    assert len(g) == 16 and all(len(r) == 16 for r in g)
    fx = lambda m: "\n".join(r[::-1] for r in m)
    fy = lambda m: "\n".join(m[::-1])
    fxy = lambda m: "\n".join(r[::-1] for r in m[::-1])
    ene = ["".join(g[15 - x][15 - y] for x in range(16)) for y in range(16)]
    return (
        n,
        "\n".join(g),
        ne,
        "\n".join(ene),
        e,
        fy(ene),
        se,
        fy(g),
        s,
        fxy(g),
        sw,
        fxy(ene),
        w,
        fx(ene),
        nw,
        fx(g),
    )


AS_SHIP = _ship16(
    # N
    """
........G.......
........G.......
.......GG.......
.......G.G......
.......G.G......
.......G.G......
......G..G......
......G..G......
......G..G......
......G...G.....
.....G....G.....
.....GGGGGG.....
................
................
................
................
""",
    # NE
    """
................
................
................
............G...
..........GG....
........GG.G....
......GG..G.....
....GG....G.....
...G.....G......
....G....G......
.....G..G.......
......G.G.......
.......G........
................
................
................
""",
    # E
    """
................
................
................
................
................
....GG..........
....G.GGGG......
....G.....GGG...
....G.......GGG.
....G..GGGGG....
....GGG.........
................
................
................
................
................
""",
    # SE
    """
................
................
................
.......G........
......G.G.......
.....G..G.......
....G....G......
...G.....G......
....GG....G.....
......GG..G.....
........GG.G....
..........GG....
............G...
................
................
................
""",
    # S
    """
................
................
................
................
.....GGGGGG.....
.....G....G.....
......G...G.....
......G..G......
......G..G......
......G..G......
.......G.G......
.......G.G......
.......GG.......
........G.......
........G.......
................
""",
    # SW
    """
................
................
................
........G.......
.......G.G......
.......G..G.....
......G....G....
......G.....G...
.....G....GG....
.....G..GG......
....G.GG........
....GG..........
...G............
................
................
................
""",
    # W
    """
................
................
................
................
................
..........GG....
......GGGG.G....
..GGGG.....G....
GGG........G....
...GGGGGG..G....
.........GGG....
................
................
................
................
................
""",
    # NW
    """
................
................
................
...G............
....GG..........
....G.GG........
.....G..GG......
.....G....GG....
......G.....G...
......G....G....
.......G..G.....
.......G.G......
........G.......
................
................
................
""",
    # NNE (reflected across D4 for ENE, ESE, SSE, SSW, WSW, WNW, NNW)
    """
................
................
..........G.....
.........GG.....
........G.G.....
........G.G.....
.......G..G.....
......G...G.....
......G...G.....
.....G...G......
....G....G......
.....GG..G......
.......GGG......
................
................
................
""",
)

# Same 16 hulls; red/white exhaust on the stern (aft of tip).

AS_SHIP_THRUST = _ship16(
    # N
    """
........G.......
........G.......
.......GG.......
.......G.G......
.......G.G......
.......G.G......
......G..G......
......G..G......
......G..G......
......G...G.....
.....G....G.....
.....GGGGGG.....
.......RWR......
........R.......
........W.......
................
""",
    # NE
    """
................
................
................
............G...
..........GG....
........GG.G....
......GG..G.....
....GG....G.....
...G.....G......
....G....G......
...R.G..G.......
....W.G.G.......
...R.R.G........
..W.............
................
................
""",
    # E
    """
................
................
................
................
................
....GG..........
....G.GGGG......
...RG.....GGG...
.WRWG.......GGG.
...RG..GGGGG....
....GGG.........
................
................
................
................
................
""",
    # SE
    """
................
................
..W.............
...R.R.G........
....W.G.G.......
...R.G..G.......
....G....G......
...G.....G......
....GG....G.....
......GG..G.....
........GG.G....
..........GG....
............G...
................
................
................
""",
    # S
    """
................
.......W........
.......R........
......RWR.......
.....GGGGGG.....
.....G....G.....
......G...G.....
......G..G......
......G..G......
......G..G......
.......G.G......
.......G.G......
.......GG.......
........G.......
........G.......
................
""",
    # SW
    """
................
................
.............W..
........G.R.R...
.......G.G.W....
.......G..G.R...
......G....G....
......G.....G...
.....G....GG....
.....G..GG......
....G.GG........
....GG..........
...G............
................
................
................
""",
    # W
    """
................
................
................
................
................
..........GG....
......GGGG.GR...
..GGGG.....GWRW.
GGG........GR...
...GGGGGG..G....
.........GGG....
................
................
................
................
................
""",
    # NW
    """
................
................
................
...G............
....GG..........
....G.GG........
.....G..GG......
.....G....GG....
......G.....G...
......G....G....
.......G..G.R...
.......G.G.W....
........G.R.R...
.............W..
................
................
""",
    # NNE thrust
    """
................
................
..........G.....
.........GG.....
........G.G.....
........G.G.....
.......G..G.....
......G...G.....
......G...G.....
.....G...G......
....G....G......
.....GG..G......
....R.RGGG......
.....W..........
....R...........
................
""",
)

# Rocks are hollow angular outlines, each a different silhouette
# (the old art was six near-identical solid round blobs). L0 is a
# notched potato, L1 a diagonal shard, M0 a chunky pebble, M1 a
# splinter, S0 a blocky chunk, S1 a crescent chip.
AS_ROCK_L0 = """
................
.....WWWWW......
...WW.....WW....
..W.........WW..
.W...........W..
.W..........W...
W......W...W....
W..........W....
W...........W...
.W...W.......W..
.W...........W..
..W.........W...
...WW.....WW....
....WWWWWWW.....
................
................
"""

AS_ROCK_L1 = """
................
.........WWW....
........W...W...
.......W....WW..
......W......W..
.....WW.....W...
....W...W...W...
...W......W.....
...WW....W......
..W.....W.......
..W....WW.......
...WW..W........
.....WW.........
................
................
................
"""

AS_ROCK_M0 = """
..WWWW..
.W....W.
W..W...W
W......W
.W....W.
..W..WW.
...WW...
........
"""

AS_ROCK_M1 = """
....W...
...W.W..
...W..W.
..W...W.
..W..W..
.W..W...
.WWWW...
........
"""

AS_ROCK_S0 = """
.WWWW...
W....W..
W..W.W..
.W...W..
..WWWW..
........
........
........
"""

AS_ROCK_S1 = """
..WWW...
.W...W..
W....W..
W...W...
.WWW....
........
........
........
"""

# Asteroids missile: 4 horizontal phases (x & 3) as 3-row strips.
# One Mode-1 byte per row; white blob two pixels wide where it fits.
AS_SHOT_PHASES = (
    "WW..\nWW..\nWW..",
    ".WW.\n.WW.\n.WW.",
    "..WW\n..WW\n..WW",
    "...W\n...W\n...W",
)

AS_BOOM0 = """
W...W..W
.W.W.W..
..WWW...
.WWWWW..
..WWW...
.W.W.W..
W...W..W
........
"""

AS_BOOM1 = """
.W.W.W.W
W..W..W.
..W.W...
.W...W..
..W.W...
W..W..W.
.W.W.W.W
........
"""

# Galaxian convoy: flagship (yellow/white), red escort, blue troop.
GX_FLAG = (
    """
    ......WWWW......
    ....WWWWWWWW....
    ...WW.WWWW.WW...
    ..WWWWWWWWWWWW..
    .WW.W.WWWW.W.WW.
    WW..WWWWWWWW..WW
    ....RR....RR....
    ...R........R...
    """,
    """
    ......WWWW......
    ....WWWWWWWW....
    ...WW.WWWW.WW...
    ..WWWWWWWWWWWW..
    .WW.W.WWWW.W.WW.
    WW..WWWWWWWW..WW
    ...RR......RR...
    ..R..........R..
    """,
)

GX_RED = (
    """
    ......RRRR......
    ....RRRRRRRR....
    ...RR.RRRR.RR...
    ..RRRRRRRRRRRR..
    .RR.R.RRRR.R.RR.
    ....RR....RR....
    ...R.R....R.R...
    ..R..........R..
    """,
    """
    ......RRRR......
    ....RRRRRRRR....
    ...RR.RRRR.RR...
    ..RRRRRRRRRRRR..
    .RR.R.RRRR.R.RR.
    ...R.R....R.R...
    ....RR....RR....
    ...R........R...
    """,
)

GX_BLUE = (
    """
    ......GGGG......
    ....GGGGGGGG....
    ...GG.GGGG.GG...
    ..GGGGGGGGGGGG..
    .GG.G.GGGG.G.GG.
    ....GG....GG....
    ...G..G..G..G...
    ..G..........G..
    """,
    """
    ......GGGG......
    ....GGGGGGGG....
    ...GG.GGGG.GG...
    ..GGGGGGGGGGGG..
    .GG.G.GGGG.G.GG.
    ...G.G....G.G...
    ....GG....GG....
    ...G........G...
    """,
)

GX_SHIP = """
    ......WWWW......
    ......WWWW......
    ....WWWWWWWW....
    ..WWWWWWWWWWWW..
    .WWWWWWWWWWWWWW.
    WWWW.WWWWWW.WWWW
    WW....WWWW....WW
    ......GGGG......
    """

# Defender / Planetoid (Shadow Mode 2, 160x256, 8 steady colours):
#   12x12 delta fighter (coast + 2 animated plasma thruster frames, mirrored left),
#   12x12 2-stage ship blast, 8x12 lander / mutant / bomber / blast (pair2),
#   6x12 walking humanoid / twinkling star-mine (pair2), 6x8 HUD icons.
DF_SHIP_R = (
    """
    ...WW.......
    ...BWW......
    ....BWWW....
    ...BBWWCC...
    ..RBWWWWCCW.
    ..YWWWWWWWWW
    ..RBWWWWWWYR
    ...BBWWWW...
    ....BWWW....
    ...BWW......
    ...WW.......
    ............
    """,
    """
    ...WW.......
    ...BWW......
    ....BWWW....
    ...BBWWCC...
    .RYBWWWWCCW.
    RYWWWWWWWWWW
    .RYBWWWWWWYR
    ...BBWWWW...
    ....BWWW....
    ...BWW......
    ...WW.......
    ............
    """,
    """
    ...WW.......
    ...BWW......
    ....BWWW....
    ..RBBWWCC...
    RYWBWWWWCCW.
    YWWWWWWWWWWW
    RYWBWWWWWWYR
    ..RBBWWWW...
    ....BWWW....
    ...BWW......
    ...WW.......
    ............
    """,
)

DF_SBOOM = (
    """
    ..R..YY..R..
    .Y.RYWWYR.Y.
    ..RWWWWWWY..
    .RYWWWWWWYR.
    RYWWWWWWWWYR
    YWWWWWWWWWWY
    RYWWWWWWWWYR
    .RYWWWWWWYR.
    ..YWWWWWWR..
    .R.RYWWYR.Y.
    ..Y..RR..R..
    ............
    """,
    """
    R...Y..C...M
    ..M......R..
    .R..Y..R..Y.
    ...RYYYYR...
    C.RYWWWWYR.R
    ..YWW..WWY..
    R.RYWWWWYR.C
    ...RYYYYR...
    .Y..R..Y..R.
    ..R......M..
    M...C..Y...R
    ............
    """,
)

DF_LANDER = (
    """
    ..YYYY..
    .GGGGGG.
    GYYGGYYG
    GWRGGRWG
    GGGGGGGG
    .GGGGGG.
    ..YYYY..
    .GG..GG.
    GG.GG.GG
    G..GG..G
    G......G
    ........
    """,
    """
    ..YYYY..
    .GGGGGG.
    GGYYYYGG
    GRWGGRWG
    GGGGGGGG
    .GGGGGG.
    ..YYYY..
    ..G..G..
    .G.GG.G.
    .G....G.
    G..GG..G
    ........
    """,
)

DF_MUTANT = (
    """
    M.M..M.M
    .MMMMMM.
    MCCMMCCM
    MYWRRWYM
    .CCCCCC.
    .MMCCMM.
    ..RRRR..
    .M.MM.M.
    M..RR..M
    M......M
    .R....R.
    ........
    """,
    """
    .M.MM.M.
    M.MMMM.M
    MCMMMMCM
    MWYRRYWM
    .CCCCCC.
    ..MCCM..
    .R.RR.R.
    M..MM..M
    .R....R.
    ..M..M..
    R......R
    ........
    """,
)

DF_BOMBER = (
    """
    .BBBBBB.
    BBBBBBBB
    BBMMMMBB
    BMYWWYMB
    BMWWWWMB
    BMYWWYMB
    BBMMMMBB
    BBBBBBBB
    .BBBBBB.
    ..M..M..
    ........
    ........
    """,
    """
    .BBBBBB.
    BBBBBBBB
    BBCCCCBB
    BCMWWMCB
    BCWWWWCB
    BCYWWYCB
    BBMMMMBB
    BBBBBBBB
    .BBBBBB.
    .M....M.
    ........
    ........
    """,
)

DF_HUMAN = (
    """
    ..WW..
    .WCCW.
    ..WW..
    .MMMM.
    MMMMMM
    .MMMM.
    ..MM..
    .M..M.
    .M..M.
    .Y..Y.
    YY..YY
    ......
    """,
    """
    ..WW..
    .WCCW.
    ..WW..
    .MMMM.
    .MMMM.
    MMMMMM
    ..MM..
    ..MM..
    .M..M.
    ..YY..
    .Y..Y.
    ......
    """,
)

DF_BOMB = (
    """
    ......
    ..CC..
    ..WW..
    ..WW..
    CWWWWC
    CWWWWC
    ..WW..
    ..WW..
    ..CC..
    ......
    ......
    ......
    """,
    """
    ......
    R....R
    .Y..Y.
    ..RR..
    .YWWY.
    .YWWY.
    ..RR..
    .Y..Y.
    R....R
    ......
    ......
    ......
    """,
)

DF_BOOM = (
    """
    .R..Y..R
    ..Y..R..
    .RYWWYR.
    ..WWWW..
    RYWWWWYR
    .WWWWWW.
    RYWWWWYR
    ..WWWW..
    .RYWWYR.
    ..R..Y..
    .Y..R..R
    ........
    """,
    """
    R......Y
    ..M..C..
    .R....R.
    Y..RR..M
    ..RYYR..
    .C.YY.R.
    ..RYYR..
    M..RR..Y
    .R....R.
    ..C..M..
    Y......R
    ........
    """,
)

DF_LIFE = """
    .W....
    .BW...
    RBWWC.
    YWWWWW
    RBWWYR
    .BW...
    .W....
    ......
    """

DF_SBOMB = """
    ..YY..
    .BBBB.
    BWYYWB
    BWWWWB
    BWYYWB
    .BBBB.
    ..RR..
    ......
    """

# Pac-Man (Shadow Mode 2, 160x256, 8 steady colours):
#   . = 0 black / transparent
#   R = 1 red     (Blinky)
#   G = 2 green   (Clyde)
#   Y = 3 yellow  (Pac-Man, power pills)
#   B = 4 blue    (maze walls, pupils, frightened ghost)
#   M = 5 magenta (Pinky, ghost-house gate)
#   C = 6 cyan    (Inky)
#   W = 7 white   (pellets, eyes, frightened flash)
# Each tile/sprite is 8 Mode-2 pixels (4 byte-cols) by 12 scanlines = 48 bytes.

PM_PAC_CLOSED = """
..YYYY..
.YYYYYY.
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
.YYYYYY.
..YYYY..
"""

PM_PAC_R0 = """
..YYYY..
.YYYYYY.
YYYYYYYY
YYYYYY..
YYYY....
YYY.....
YYY.....
YYYY....
YYYYYY..
YYYYYYYY
.YYYYYY.
..YYYY..
"""

PM_PAC_R1 = """
..YYYY..
.YYYYYY.
YYYYYY..
YYYY....
YYY.....
YY......
YY......
YYY.....
YYYY....
YYYYYY..
.YYYYYY.
..YYYY..
"""

PM_PAC_L0 = """
..YYYY..
.YYYYYY.
YYYYYYYY
..YYYYYY
....YYYY
.....YYY
.....YYY
....YYYY
..YYYYYY
YYYYYYYY
.YYYYYY.
..YYYY..
"""

PM_PAC_L1 = """
..YYYY..
.YYYYYY.
..YYYYYY
....YYYY
.....YYY
......YY
......YY
.....YYY
....YYYY
..YYYYYY
.YYYYYY.
..YYYY..
"""

PM_PAC_U0 = """
..Y..Y..
.YY..YY.
YYY..YYY
YYY..YYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
.YYYYYY.
..YYYY..
"""

PM_PAC_U1 = """
.Y....Y.
YY....YY
YY....YY
YYY..YYY
YYY..YYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
.YYYYYY.
..YYYY..
"""

PM_PAC_D0 = """
..YYYY..
.YYYYYY.
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYY..YYY
YYY..YYY
.YY..YY.
..Y..Y..
"""

PM_PAC_D1 = """
..YYYY..
.YYYYYY.
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYYYYYYY
YYY..YYY
YYY..YYY
YY....YY
YY....YY
.Y....Y.
"""

PM_DIE0 = """
........
........
Y......Y
YY....YY
YYY..YYY
YYYYYYYY
YYYYYYYY
.YYYYYY.
..YYYY..
........
........
........
"""

PM_DIE1 = """
........
Y......Y
YY....YY
.YY..YY.
..YYYY..
...YY...
...YY...
..YYYY..
........
........
........
........
"""

PM_DIE2 = """
..Y..Y..
........
.Y....Y.
...YY...
Y......Y
...YY...
.Y....Y.
........
..Y..Y..
........
........
........
"""

PM_GHOST_T0 = """
..XXXX..
.XXXXXX.
XXXXXXXX
XWWXXWWX
XWBXXWBX
XWWXXWWX
XXXXXXXX
XXXXXXXX
XXXXXXXX
XXXXXXXX
XX.XX.XX
X..XX..X
"""

PM_GHOST_T1 = """
..XXXX..
.XXXXXX.
XXXXXXXX
XWWXXWWX
XBWXXBWX
XWWXXWWX
XXXXXXXX
XXXXXXXX
XXXXXXXX
XXXXXXXX
.XX..XX.
.X....X.
"""

PM_GHOST_F0 = """
..BBBB..
.BBBBBB.
BBBBBBBB
BBBBBBBB
BBYBBYBB
BBYBBYBB
BBBBBBBB
BBBBBBBB
B.YY.YYB
BY..Y..B
BB.BB.BB
B..BB..B
"""

PM_GHOST_F1 = """
..WWWW..
.WWWWWW.
WWWWWWWW
WWWWWWWW
WWRWWRWW
WWRWWRWW
WWWWWWWW
WWWWWWWW
W.RR.RRW
WR..R..W
.WW..WW.
.W....W.
"""

PM_EYES = """
........
........
........
.WW..WW.
WWB..WWB
.WW..WW.
........
........
........
........
........
........
"""

PM_PELLET = """
........
........
........
........
........
...WW...
...WW...
........
........
........
........
........
"""

PM_POWER = """
........
........
........
..YYYY..
.YYWWYY.
.YWWWWY.
.YWWWWY.
.YYWWYY.
..YYYY..
........
........
........
"""

PM_GATE = """
........
........
........
........
........
MMMMMMMM
MMMMMMMM
........
........
........
........
........
"""

# Galaga (Shadow Mode 2, 160x256, 8 steady colours). 8 Mode-2 px wide x 8
# scanlines, the same physical size as the 16-px Mode-1 Galaxian art. Padded
# to a 6 byte-column window (".." + 8 px art + "..") so a 1-column convoy sway
# self-wipes. Colours: boss yellow/green/cyan, butterfly red/magenta,
# bee blue/cyan, fighter white/cyan.
GA_BOSS = (
    """
    ..G..G..
    Y.GGGG.Y
    YGGCCGGY
    YGCGGCGY
    .GGGGGG.
    .G.GG.G.
    G.G..G.G
    .G....G.
    """,
    """
    G.G..G.G
    .GGGGGG.
    YGGCCGGY
    YGCGGCGY
    .GGGGGG.
    ..G..G..
    .GG..GG.
    G..GG..G
    """,
)

GA_FLY = (
    """
    M......M
    MR....RM
    .MRRRRM.
    .RMRRMR.
    RRRRRRRR
    .R.RR.R.
    M.R..R.M
    .M....M.
    """,
    """
    .M....M.
    M.R..R.M
    .MRRRRM.
    .RMRRMR.
    RRRRRRRR
    MRRRRRRM
    M.R..R.M
    M......M
    """,
)

GA_BEE = (
    """
    ..C..C..
    C.CBBC.C
    .CBBBBC.
    CBBBBBBC
    .BCBBCB.
    .BBBBBB.
    C.B..B.C
    .C....C.
    """,
    """
    C.C..C.C
    .CBBBBC.
    CBBBBBBC
    .BCBBCB.
    .BBBBBB.
    ..BBBB..
    .CB..BC.
    C......C
    """,
)

GA_SHIP = """
    ...WW...
    ...WW...
    ..WWWW..
    .WWCCWW.
    WWWWWWWW
    WWCWWCWW
    .W.WW.W.
    ........
    """

GA_BLAST = """
    R..R..R.
    .RYYYYR.
    R.YWWY.R
    .RYWWYR.
    R.YWWY.R
    .RYYYYR.
    R..R..R.
    ........
    """

GA_BOOM = """
    Y..Y..Y.
    .RYYYYR.
    .YWWWWY.
    RWWWWWWR
    .YWWWWY.
    .RYYYYR.
    Y..Y..Y.
    ........
    """

# Galaga bomb: 1 byte-column (2 Mode-2 px) vertical drip, two frames.
GA_BOMB = (
    """
    YY
    YY
    RR
    RR
    YY
    YY
    RR
    RR
    """,
    """
    RR
    RR
    YY
    YY
    RR
    RR
    YY
    YY
    """,
)

# Centipede: 8x8 cells on a character-cell grid (like Snake).
CE_HEAD_L = """
..GGGG..
.GGWWGG.
GGWWWWGG
GGGGGGGG
.GGGGGG.
..GGGG..
G.G.....
G.......
"""

CE_HEAD_R = """
..GGGG..
.GGWWGG.
GGWWWWGG
GGGGGGGG
.GGGGGG.
..GGGG..
.....G.G
.......G
"""

CE_BODY = """
..GGGG..
.GGGGGG.
GGWGGWGG
GGGGGGGG
.GGGGGG.
..GGGG..
........
........
"""

CE_MUSH0 = """
...RR...
..RRRR..
.RRWWRR.
RRRWWRRR
.RRRRRR.
..RRRR..
...RR...
........
"""

CE_MUSH1 = """
...RR...
..RRRR..
.RR..RR.
RRR..RRR
.RRRRRR.
..RRRR..
...RR...
........
"""

CE_MUSH2 = """
...RR...
..R..R..
.R....R.
RR....RR
.RR..RR.
..RRRR..
...RR...
........
"""

CE_MUSH3 = """
...RR...
........
.R....R.
........
.R....R.
..R..R..
...RR...
........
"""

CE_SPIDER0 = """
W......W
.W....W.
..WWWW..
.WWWWWW.
WW.WW.WW
.WWWWWW.
W.W..W.W
........
"""

CE_SPIDER1 = """
.W....W.
W......W
..WWWW..
.WWWWWW.
WW.WW.WW
.WWWWWW.
.W.WW.W.
........
"""

CE_SHIP = """
    ......GGGG......
    ......GGGG......
    ....GGGGGGGG....
    ..GGGGGGGGGGGG..
    .GGGGGGGGGGGGGG.
    GGGG..GGGG..GGGG
    GG......GG......
    ......WWWW......
    """

# Lunar Lander: the LEM is drawn as vector shapes (pixel units, y down,
# origin = rotation centre) and rasterised at every heading from upright to
# 90 degrees right, 128 headings to the full circle. The art is left-right
# symmetric, so lunar_fx.s mirrors these frames for left tilts. Everything
# stays inside radius 12 so a 24x24 window holds any rotation.
# Shapes are painted in order; later ones cover earlier ones.
LL_HEADINGS = 128
LL_WIN = 24


def _ll_shapes():
    shapes = []

    def poly(colour, pts, mirror=False):
        shapes.append(("poly", colour, pts))
        if mirror:
            shapes.append(("poly", colour, [(-x, y) for x, y in pts]))

    def line(colour, a, b, width, mirror=False):
        shapes.append(("line", colour, (a, b, width)))
        if mirror:
            shapes.append(("line", colour, ((-a[0], a[1]), (-b[0], b[1]), width)))

    # Legs: main strut from the descent stage to the pad, a brace, a pad.
    line(3, (5.2, 0.0), (7.9, 6.9), 1.2, mirror=True)
    line(3, (3.4, 2.0), (7.4, 5.4), 0.85, mirror=True)
    poly(3, [(6.4, 6.6), (9.2, 6.6), (8.8, 7.7), (6.8, 7.7)], mirror=True)
    # Engine bell.
    poly(1, [(-1.4, 1.8), (1.4, 1.8), (2.4, 4.8), (-2.4, 4.8)])
    # Descent stage: gold octagonal box.
    poly(2, [(-6.2, -3.0), (6.2, -3.0), (6.9, -2.0), (6.9, 1.2),
             (6.0, 2.2), (-6.0, 2.2), (-6.9, 1.2), (-6.9, -2.0)])
    # Ascent stage: a narrower faceted cabin.
    poly(3, [(-4.4, -3.0), (4.4, -3.0), (5.2, -5.0), (4.6, -7.6),
             (2.8, -9.2), (-2.8, -9.2), (-4.6, -7.6), (-5.2, -5.0)])
    # Docking hatch and the twin antennas.
    poly(3, [(-1.3, -9.0), (1.3, -9.0), (1.1, -10.6), (-1.1, -10.6)])
    line(3, (2.6, -9.0), (4.2, -10.8), 0.8, mirror=True)
    # Triangular front windows.
    poly(0, [(-3.7, -7.8), (-1.2, -7.8), (-1.2, -5.6)], mirror=True)
    # RCS thruster quads on the cabin shoulders.
    poly(1, [(-6.9, -7.4), (-5.1, -7.4), (-5.1, -5.6), (-6.9, -5.6)], mirror=True)
    return shapes


def _ll_inside(shape, x, y):
    kind, _, geo = shape
    if kind == "poly":
        inside = False
        n = len(geo)
        for i in range(n):
            x1, y1 = geo[i]
            x2, y2 = geo[(i + 1) % n]
            if (y1 > y) != (y2 > y):
                t = (y - y1) / (y2 - y1)
                if x < x1 + t * (x2 - x1):
                    inside = not inside
        return inside
    (ax, ay), (bx, by), w = geo
    dx, dy = bx - ax, by - ay
    t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
    px, py = ax + t * dx - x, ay + t * dy - y
    return px * px + py * py <= (w / 2) ** 2


def _ll_raster(theta, win):
    """One win x win frame (rows of colours 0-3) at heading theta (radians,
    clockwise). Supersampled 6x6; a pixel takes the commonest ink when that
    ink covers enough of it, so 1 px struts survive every rotation."""
    shapes = _ll_shapes()
    c, s = math.cos(theta), math.sin(theta)
    ss = 6
    half = win / 2
    out = []
    for py in range(win):
        row = []
        for px in range(win):
            cover = [0, 0, 0, 0]
            for sy in range(ss):
                for sx in range(ss):
                    x = px + (sx + 0.5) / ss - half
                    y = py + (sy + 0.5) / ss - half
                    # Screen point back into LEM space (undo the rotation).
                    lx = c * x + s * y
                    ly = -s * x + c * y
                    ink = None
                    for shape in shapes:
                        if _ll_inside(shape, lx, ly):
                            ink = shape[1]
                    if ink is not None:
                        cover[ink] += 1
            total = ss * ss
            best = max((1, 2, 3), key=lambda k: cover[k])
            painted = cover[1] + cover[2] + cover[3]
            if cover[best] * 100 >= total * 30 and cover[best] >= cover[0] * 0.6:
                row.append(best)
            elif painted * 100 >= total * 45:
                row.append(best)
            else:
                row.append(0)
        out.append(row)
    return out


def ll_lem_frames():
    n = LL_HEADINGS // 4 + 1
    frames = []
    for i in range(n):
        big = _ll_raster(2 * math.pi * i / LL_HEADINGS, LL_WIN + 4)
        if any(big[0]) or any(big[1]) or any(big[-1]) or any(big[-2]) or any(
            r[0] or r[1] or r[-1] or r[-2] for r in big
        ):
            raise SystemExit("LEM frame %d does not fit the window" % i)
        frames.append([r[2:-2] for r in big[2:-2]])
    return frames


def _ll_encode_rows(frame):
    """Colour rows -> Mode 1 bytes, LL_WIN // 4 per row."""
    out = []
    for r in frame:
        row = []
        for b in range(0, LL_WIN, 4):
            v = 0
            for p in range(4):
                c = r[b + p]
                v |= ((c >> 1) & 1) << (7 - p)
                v |= (c & 1) << (3 - p)
            row.append(v)
        out.append(row)
    return out


LL_ART = ".data.ll_art"


def ll_emit_lem():
    """Frames cropped to their inked byte columns. Each frame's data is a
    (first row, rows) pair per column, then the columns' bytes top down.
    Record: first byte column, byte columns, first row and rows of the
    whole frame, data address."""
    frames = ll_lem_frames()
    recs = []
    for i, f in enumerate(frames):
        rows_b = _ll_encode_rows(f)
        inked = [y for y in range(LL_WIN) if any(rows_b[y])]
        cols = [c for c in range(LL_WIN // 4) if any(rows_b[y][c] for y in range(LL_WIN))]
        c0, c1 = cols[0], cols[-1]
        heads, body = [], []
        for c in range(c0, c1 + 1):
            ys = [y for y in range(LL_WIN) if rows_b[y][c]] or [inked[0]]
            heads += [ys[0], ys[-1] - ys[0] + 1]
            body += [rows_b[y][c] for y in range(ys[0], ys[-1] + 1)]
        emit("k_ll_lem%d" % i, heads + body, section=LL_ART, flags="aw")
        recs.append((c0, c1 - c0 + 1, inked[0], inked[-1] - inked[0] + 1, i))
    print('.section "%s.k_ll_frames", "aw", @progbits' % LL_ART)
    print(".global k_ll_frames")
    print("k_ll_frames:")
    for c0, nc, r0, nr, i in recs:
        print("  .byte %d, %d, %d, %d" % (c0, nc, r0, nr))
        print("  .hword k_ll_lem%d" % i)
    print()


# 1-bit glyphs for the lunar HUD and pad labels, a row per byte (bit 7
# left): the Master's digits, then x, right, left, up and down arrows and
# a blank. lunar_fx.s inks them in any colour.
def ll_font():
    extra = (
        "00 00 66 3C 18 3C 66 00",  # x
        "00 08 0C 7E 7E 0C 08 00",  # right
        "00 10 30 7E 7E 30 10 00",  # left
        "18 3C 7E 18 18 18 18 00",  # up
        "18 18 18 18 7E 3C 18 00",  # down
        "00 00 00 00 00 00 00 00",  # blank
    )
    return [int(h, 16) for g in DIGITS + extra for h in g.split()]


# Earth hanging in the black sky: a lit crescent, 16x16.
LL_EARTH = """
    ......WWWW......
    ....WWWWWW......
    ...WWWWWR.......
    ..WWWWWW........
    .WWWWYW.........
    .WWWWW..........
    WWWYWW..........
    WWWWWW..........
    WWYWWW..........
    WWWWWW..........
    .WWWWW..........
    .WWWWWW.........
    ..WWWWWW........
    ...WWWWWW.......
    ....WWWWWW......
    ......WWWW......
"""

# Lunar's own palette: 1 red, 2 yellow, 3 white.
LL_COLOUR = {".": 0, "R": 1, "Y": 2, "W": 3}


def ll_cell(art):
    """Column-major Mode 1 bytes in lunar's palette."""
    out = []
    for r in rows(art):
        row = []
        for i in range(0, len(r), 4):
            v = 0
            for p, ch in enumerate(r[i : i + 4]):
                c = LL_COLOUR[ch]
                v |= ((c >> 1) & 1) << (7 - p)
                v |= (c & 1) << (3 - p)
            row.append(v)
        out.append(row)
    return column_major(out)


# The Master's 8x8 digits, a row per byte (bit 7 left), so the HUD digits
# drawn from here match the OS text beside them.
DIGITS = (
    "3C 66 6E 7E 76 66 3C 00",
    "18 38 18 18 18 18 7E 00",
    "3C 66 06 0C 18 30 7E 00",
    "3C 66 06 1C 06 66 3C 00",
    "0C 1C 3C 6C 7E 0C 0C 00",
    "7E 60 7C 06 06 66 3C 00",
    "1C 30 60 7C 66 66 3C 00",
    "7E 06 0C 18 30 30 30 00",
    "3C 66 66 3C 66 66 3C 00",
    "3C 66 66 3E 06 0C 38 00",
)

COLOUR = {".": 0, "G": 1, "R": 2, "W": 3}
COLOUR2 = {
    ".": 0,
    "R": 1,
    "G": 2,
    "Y": 3,
    "B": 4,
    "M": 5,
    "C": 6,
    "W": 7,
}


def rows(art):
    return [line.strip() for line in art.strip().splitlines()]


def encode(pixels):
    out = []
    for i in range(0, len(pixels), 4):
        value = 0
        for p, ch in enumerate(pixels[i : i + 4]):
            c = COLOUR[ch]
            value |= ((c >> 1) & 1) << (7 - p)
            value |= (c & 1) << (3 - p)
        out.append(value)
    return out


def column_major(byte_rows):
    return [byte_rows[r][c] for c in range(len(byte_rows[0])) for r in range(len(byte_rows))]


def cell(art):
    return column_major([encode(r) for r in rows(art)])


def cell16(art):
    """16x16 art as two character-row windows (32 + 32 bytes)."""
    r = rows(art)
    top = column_major([encode(line) for line in r[:8]])
    bot = column_major([encode(line) for line in r[8:16]])
    return top + bot


def window(art, shift):
    padded = ["...." + "." * shift + r + "." * (4 - shift) for r in rows(art)]
    return column_major([encode(r) for r in padded])


def pair(art):
    return window(art, 0) + window(art, 2)


def soft16(art, shift):
    """16x16 rock as 6x16 column-major strips (blank | art | blank), 2px shift."""
    out = []
    for r in rows(art):
        line = "...." + ("." * shift) + r + ("." * (4 - shift))
        if len(line) != 24:
            raise ValueError("soft16 width %d" % len(line))
        out.append(line)
    return column_major([encode(line) for line in out])


def soft16_pair(art):
    return soft16(art, 0) + soft16(art, 2)


def soft8(art, shift):
    """8x8 rock as 4x8 column-major strips with side blanks and 2px shift."""
    out = ["...." + ("." * shift) + r + ("." * (4 - shift)) for r in rows(art)]
    return column_major([encode(line) for line in out])


def soft8_pair(art):
    return soft8(art, 0) + soft8(art, 2)


def strip(art):
    return [0, 0] + [encode(r)[0] for r in rows(art)]


def glyph(hex_rows, ink="W"):
    bits = [int(h, 16) for h in hex_rows.split()]
    art = "\n".join(
        "".join(ink if b & (0x80 >> p) else "." for p in range(8)) for b in bits
    )
    return cell(art)


def encode2(pixels):
    """BBC Mode 2: 2 pixels per byte (16 colours, using steady 0..7)."""
    out = []
    for i in range(0, len(pixels), 2):
        value = 0
        for p, ch in enumerate(pixels[i : i + 2]):
            c = COLOUR2[ch]
            value |= ((c >> 3) & 1) << (7 - p)
            value |= ((c >> 2) & 1) << (5 - p)
            value |= ((c >> 1) & 1) << (3 - p)
            value |= (c & 1) << (1 - p)
        out.append(value)
    return out


def cell2(art):
    """Mode-2 column-major strips (e.g. 8x12 -> 4 strips of 12 scanlines = 48 bytes)."""
    return column_major([encode2(r) for r in rows(art)])


def pair2(art):
    """Mode-2 1-pixel shift pair: shift 0 (art + '..') then shift 1 ('.' + art + '.')."""
    r = rows(art)
    s0 = column_major([encode2(line + "..") for line in r])
    s1 = column_major([encode2("." + line + ".") for line in r])
    return s0 + s1


def glyph2(hex_rows, ink="W"):
    """Mode-2 8x8 HUD digit (4 byte-cols x 8 scanlines = 32 bytes)."""
    bits = [int(h, 16) for h in hex_rows.split()]
    art = "\n".join(
        "".join(ink if b & (0x80 >> p) else "." for p in range(8)) for b in bits
    )
    return cell2(art)


def win2(art, shift):
    """Mode-2 6 byte-column window: ('..' + shift + 8 px art + rest) = 12 px,
    so a 1-column (2 px) convoy sway self-wipes on the blank side columns.
    48 bytes (6 cols x 8 scanlines)."""
    out = []
    for r in rows(art):
        line = ".." + ("." * shift) + r + ("." * (2 - shift))
        if len(line) != 12:
            raise ValueError("win2 width %d" % len(line))
        out.append(line)
    return column_major([encode2(line) for line in out])


def pair2win(art):
    """Mode-2 window pair: shift 0 then shift 1 px (96 bytes) for sub-pixel
    diver/cannon placement, like the Galaxian Mode-1 pairs."""
    return win2(art, 0) + win2(art, 1)


def strip2(art):
    """Mode-2 1 byte-column vertical strip with two blank lead rows, like the
    Galaxian bomb strip()."""
    return [0, 0] + [encode2(r)[0] for r in rows(art)]


def pm_wall_tile(mask):
    """Neighbor-connected hollow blue Mode-2 wall tile (mask bits: 1=N, 2=E, 4=S, 8=W)."""
    N = bool(mask & 1)
    E = bool(mask & 2)
    S = bool(mask & 4)
    W = bool(mask & 8)

    def in_r(x, y):
        if y < 0:
            return N and (1 <= x <= 6)
        if y > 11:
            return S and (1 <= x <= 6)
        if x < 0:
            return W and (2 <= y <= 9)
        if x > 7:
            return E and (2 <= y <= 9)
        if 1 <= x <= 6 and 2 <= y <= 9:
            return True
        if N and 1 <= x <= 6 and y < 2:
            return True
        if S and 1 <= x <= 6 and y > 9:
            return True
        if W and 2 <= y <= 9 and x < 1:
            return True
        if E and 2 <= y <= 9 and x > 6:
            return True
        return False

    lines = []
    for y in range(12):
        row = []
        for x in range(8):
            if not in_r(x, y):
                row.append(".")
            else:
                interior = all(
                    in_r(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)
                )
                row.append("." if interior else "B")
        lines.append("".join(row))
    return cell2("\n".join(lines))


def emit(name, data, per_line=8, section=".text.blitter", flags="ax"):
    # One section per bitmap so --gc-sections can drop Invaders/Snake art
    # from ASTERO (shared sprites.o was blowing the DFS HIMEM load budget).
    # Art only read while the shadow screen is unmapped can go in .data,
    # which links after all the code (the linker keeps each file's .text
    # sections together, so another .text name would still land low).
    print('.section "%s.%s", "%s", @progbits' % (section, name, flags))
    print(".global %s" % name)
    print("%s:" % name)
    # Decimal and tightly packed: sprites.s is shipped on the ADFS disc and
    # space there is tight.
    per_line = max(per_line, 24)
    for i in range(0, len(data), per_line):
        print(".byte " + ",".join("%d" % b for b in data[i : i + per_line]))
    print()


def main():
    print("// Generated by games/sprites.py; edit the art there and rerun it.")
    print("// Parked in .text.blitter.* with the screen helpers so they stay below")
    print("// &3000, where they can be read while the shadow screen is mapped.")
    print()
    for name, frames in (("squid", SQUID), ("crab", CRAB), ("oct", OCTOPUS)):
        for frame, art in enumerate(frames):
            emit("k_%s%d" % (name, frame), window(art, 0))
    emit("k_cannon", pair(CANNON))
    emit("k_cannon_red", pair(CANNON.replace("G", "R")))
    emit("k_blast", pair(BOOM))
    emit("k_ufo", pair(UFO))
    emit("k_boom", cell(BOOM))
    bunker = rows(BUNKER)
    emit("k_bunker_top", column_major([encode(r) for r in bunker[:8]]))
    emit("k_bunker_base", column_major([encode(r) for r in bunker[8:]]))
    for frame, art in enumerate(BOMBS):
        emit("k_bomb%d" % frame, strip(art), per_line=10)
    emit("k_digits", [b for d in DIGITS for b in glyph(d)])
    # Snake board cells — one character cell (16 bytes) each.
    emit("k_sn_head_u", cell(SN_HEAD_U))
    emit("k_sn_head_d", cell(SN_HEAD_D))
    emit("k_sn_head_l", cell(SN_HEAD_L))
    emit("k_sn_head_r", cell(SN_HEAD_R))
    emit("k_sn_body", cell(SN_BODY))
    emit("k_sn_tail", cell(SN_TAIL))
    emit("k_sn_apple0", cell(SN_APPLE0))
    emit("k_sn_apple1", cell(SN_APPLE1))
    emit("k_sn_bonus0", cell(SN_BONUS0))
    emit("k_sn_bonus1", cell(SN_BONUS1))
    emit("k_sn_rock", cell(SN_ROCK))
    emit("k_sn_wall", cell(SN_WALL))
    # Ship is 4x16 column-major (cell over 16 rows) so rock_blit can
    # wipe+draw it in one shadow pass, like the rocks. Same 64 bytes
    # per heading as the old cell16 layout, just column-ordered.
    for i, art in enumerate(AS_SHIP):
        emit("k_as_ship%d" % i, cell(art))
    for i, art in enumerate(AS_SHIP_THRUST):
        emit("k_as_ship_t%d" % i, cell(art))
    # Each rock is a pair: shift 0 then shift 2 px, so X moves in 2 px
    # steps (byte column + phase) instead of 4 px jumps.
    emit("k_as_rock_l0", soft16_pair(AS_ROCK_L0))
    emit("k_as_rock_l1", soft16_pair(AS_ROCK_L1))
    emit("k_as_rock_m0", soft8_pair(AS_ROCK_M0))
    emit("k_as_rock_m1", soft8_pair(AS_ROCK_M1))
    emit("k_as_rock_s0", soft8_pair(AS_ROCK_S0))
    emit("k_as_rock_s1", soft8_pair(AS_ROCK_S1))
    for i, art in enumerate(AS_SHOT_PHASES):
        emit("k_as_shot%d" % i, [encode(r)[0] for r in rows(art)], per_line=3)
    emit("k_as_boom0", cell(AS_BOOM0))
    emit("k_as_boom1", cell(AS_BOOM1))
    # Galaxian convoy + divers (96B 2px-phase pairs) + player.
    for frame, art in enumerate(GX_FLAG):
        emit("k_gx_flag%d" % frame, pair(art))
    for frame, art in enumerate(GX_RED):
        emit("k_gx_red%d" % frame, pair(art))
    for frame, art in enumerate(GX_BLUE):
        emit("k_gx_blue%d" % frame, pair(art))
    emit("k_gx_ship", pair(GX_SHIP))
    emit("k_gx_ship_red", pair(GX_SHIP.replace("W", "R").replace("G", "R")))
    # Galaga (Mode 2): colourful convoy (96B 1px-shift window pairs) + fighter,
    # explosions, bomb strips, and Mode-2 HUD digits.
    for frame, art in enumerate(GA_BOSS):
        emit("k_ga_boss%d" % frame, pair2win(art))
    for frame, art in enumerate(GA_FLY):
        emit("k_ga_fly%d" % frame, pair2win(art))
    for frame, art in enumerate(GA_BEE):
        emit("k_ga_bee%d" % frame, pair2win(art))
    emit("k_ga_ship", pair2win(GA_SHIP))
    emit("k_ga_ship_red", pair2win(GA_SHIP.replace("W", "R").replace("C", "R")))
    emit("k_ga_blast", pair2win(GA_BLAST))
    emit("k_ga_boom", cell2(GA_BOOM))
    for frame, art in enumerate(GA_BOMB):
        emit("k_ga_bomb%d" % frame, strip2(art), per_line=10)
    emit("k_ga_digits", [b for d in DIGITS for b in glyph2(d)])
    # Centipede: 8x8 cells (head/body/mushroom/spider) + 16x8 player.
    emit("k_ce_head_l", cell(CE_HEAD_L))
    emit("k_ce_head_r", cell(CE_HEAD_R))
    emit("k_ce_body", cell(CE_BODY))
    emit("k_ce_mush0", cell(CE_MUSH0))
    emit("k_ce_mush1", cell(CE_MUSH1))
    emit("k_ce_mush2", cell(CE_MUSH2))
    emit("k_ce_mush3", cell(CE_MUSH3))
    emit("k_ce_spider0", cell(CE_SPIDER0))
    emit("k_ce_spider1", cell(CE_SPIDER1))
    emit("k_ce_ship", pair(CE_SHIP))
    emit("k_ce_ship_red", pair(CE_SHIP.replace("G", "R")))
    # Defender (Mode 2): 12x12 fighter, 8x12 / 6x12 1px-shift pairs, HUD icons + packed digits.
    for frame, art in enumerate(DF_SHIP_R):
        emit("k_df_ship_r%d" % frame, cell2(art), per_line=12)
        emit(
            "k_df_ship_l%d" % frame,
            cell2("\n".join(r[::-1] for r in rows(art))),
            per_line=12,
        )
    for frame, art in enumerate(DF_LANDER):
        emit("k_df_lander%d" % frame, pair2(art), per_line=12)
    for frame, art in enumerate(DF_MUTANT):
        emit("k_df_mutant%d" % frame, pair2(art), per_line=12)
    for frame, art in enumerate(DF_BOMBER):
        emit("k_df_bomber%d" % frame, pair2(art), per_line=12)
    for frame, art in enumerate(DF_HUMAN):
        emit("k_df_human%d" % frame, pair2(art), per_line=12)
    for frame, art in enumerate(DF_BOMB):
        emit("k_df_bomb%d" % frame, pair2(art), per_line=12)
    for frame, art in enumerate(DF_BOOM):
        emit("k_df_boom%d" % frame, pair2(art), per_line=12)
    emit("k_df_life", cell2(DF_LIFE))
    emit("k_df_sbomb", cell2(DF_SBOMB))
    df_digs = []
    for d in DIGITS:
        rb = [int(h, 16) for h in d.split()]
        for c in range(4):
            for half in (0, 4):
                packed = 0
                for s in range(4):
                    pair_bits = (rb[half + s] >> (6 - 2 * c)) & 3
                    packed = (packed << 2) | pair_bits
                df_digs.append(packed)
    emit("k_df_digits", df_digs)
    # Pac-Man (Mode 2): 8x12 sprites/tiles (48 bytes) + Mode-2 HUD digits.
    emit("k_pm_digits", [b for d in DIGITS for b in glyph2(d)])
    emit("k_pm_pac_closed", cell2(PM_PAC_CLOSED))
    emit("k_pm_pac_r0", cell2(PM_PAC_R0))
    emit("k_pm_pac_r1", cell2(PM_PAC_R1))
    emit("k_pm_pac_l0", cell2(PM_PAC_L0))
    emit("k_pm_pac_l1", cell2(PM_PAC_L1))
    emit("k_pm_pac_u0", cell2(PM_PAC_U0))
    emit("k_pm_pac_u1", cell2(PM_PAC_U1))
    emit("k_pm_pac_d0", cell2(PM_PAC_D0))
    emit("k_pm_pac_d1", cell2(PM_PAC_D1))
    emit("k_pm_die0", cell2(PM_DIE0))
    emit("k_pm_die1", cell2(PM_DIE1))
    emit("k_pm_die2", cell2(PM_DIE2))
    for role, ink in (("blinky", "R"), ("pinky", "M"), ("inky", "C"), ("clyde", "G")):
        emit("k_pm_%s0" % role, cell2(PM_GHOST_T0.replace("X", ink)))
        emit("k_pm_%s1" % role, cell2(PM_GHOST_T1.replace("X", ink)))
    emit("k_pm_ghost_f0", cell2(PM_GHOST_F0))
    emit("k_pm_ghost_f1", cell2(PM_GHOST_F1))
    emit("k_pm_eyes", cell2(PM_EYES))
    emit("k_pm_pellet", cell2(PM_PELLET))
    emit("k_pm_power", cell2(PM_POWER))
    emit("k_pm_gate", cell2(PM_GATE))
    emit("k_pm_wall", [b for m in range(16) for b in pm_wall_tile(m)], per_line=12)
    # Lunar Lander (Mode 1): rotated LEM frames (read while the shadow
    # screen is unmapped, so linked high), 1-bit HUD/label font, Earth.
    ll_emit_lem()
    emit("k_ll_font", ll_font(), section=LL_ART, flags="aw")
    emit("k_ll_earth", ll_cell(LL_EARTH))


if __name__ == "__main__":
    main()
