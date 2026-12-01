// Lunar Lander constants for lunar.cc and lunar_fx.s. The assembler reads
// this file too, so it holds plain #defines and nothing else.
//
// Shadow Mode 1: 320x256, four colours, 4 pixels per byte column. The
// world is LL_WORLD_W pixels round and wraps; the camera sits on a byte
// column (LL_COLS of them), so the terrain scrolls 4 px at a time while
// the lander moves a pixel at a time.

#define LL_WORLD_W 1024
#define LL_COLS 256
#define LL_VIEW_COLS 80

// HUD text rows 0-1, fuel bar rows LL_BAR_Y..+2, play below LL_PLAY_Y.
#define LL_BAR_Y 17
#define LL_PLAY_Y 22
// Lander centre stays at or below this row; terrain never rises above
// LL_TERR_TOP and never sinks below LL_TERR_BOT.
#define LL_Y_MIN 36
#define LL_TERR_TOP 112
#define LL_TERR_BOT 246

// Rotated LEM art: LL_FRAMES headings from upright to 90 degrees right
// in a LL_WIN square window centred on the lander's position. Left tilts
// are mirrored at runtime. Angle units are 256 to the circle, so a frame
// is two units. ll_ab holds the angle biased by 128 (128 is upright).
#define LL_FRAMES 33
#define LL_WIN 24
#define LL_ANG_MAX 64
#define LL_AB_MIN 64
#define LL_AB_MAX 192

// Composition buffers, column-major. The LEM window sits at buffer pixel
// (x & 3, 0); the flame's nozzle at (12 + x & 3, 2).
#define LL_BUF_COLS 7
#define LL_BUF_ROWS 24
#define LL_FL_COLS 7
#define LL_FL_ROWS 16

// Camera dead zone (lander screen x) and how far past the middle a pan
// carries the lander before it stops.
#define LL_PAN_LO 96
#define LL_PAN_HI 224
#define LL_PAN_SETTLE 32

#define LL_PADS 5
#define LL_CTL_MAX 120
#define LL_STRIP_POOL 2048
#define LL_DEBRIS 28
#define LL_STARS 44

// Glyphs in k_ll_font after the ten digits.
#define LL_GLYPH_X 10
#define LL_GLYPH_RIGHT 11
#define LL_GLYPH_LEFT 12
#define LL_GLYPH_UP 13
#define LL_GLYPH_DOWN 14
#define LL_GLYPH_BLANK 15

// HUD: byte columns (two per character) of the numbers on rows 0 and 1.
#define LL_HUD_SCORE_COL 12
#define LL_HUD_HI_COL 36
#define LL_HUD_FUEL_COL 66
#define LL_HUD_ALT_COL 8
#define LL_HUD_HSPD_COL 34
#define LL_HUD_HARROW_COL 42
#define LL_HUD_VSPD_COL 64
#define LL_HUD_VARROW_COL 72

// Ink bytes: a Mode 1 colour repeated across a byte's four pixels.
#define LL_INK_RED 0x0f
#define LL_INK_YELLOW 0xf0
#define LL_INK_WHITE 0xff

// Fuel: the bar is fuel / 16 pixels; the HUD turns red below LL_FUEL_LOW.
#define LL_FUEL_MAX 5000
#define LL_FUEL_LOW 400

// Touchdown limits on the HUD speeds (pixels a second) and the tilt
// (angle units either side of upright). Beyond "hard" the LEM breaks up.
#define LL_VS_PERFECT 8
#define LL_VS_GOOD 16
#define LL_VS_HARD 26
#define LL_HS_PERFECT 5
#define LL_HS_GOOD 10
#define LL_HS_HARD 15
#define LL_TILT_PERFECT 2
#define LL_TILT_GOOD 5
#define LL_TILT_HARD 9
// Half the span of the footpads (pixels either side of the centre).
#define LL_FOOT 9

// key_bits from keys_read.
#define KEY_LEFT 1
#define KEY_RIGHT 2
#define KEY_THRUST 4
#define KEY_ESCAPE 8
#define KEY_PAUSE 16
#define KEY_COUNT 12

// ll_ctrl bits: run the physics, and let the keys steer.
#define LL_CTRL_FLY 1
#define LL_CTRL_KEYS 2

// Beam timing (see frame_wait in lunar_fx.s). A lander whose first inked row
// is at or below LL_EARLY_Y is swapped just after vsync; LL_BEAM_BASE is the
// 2 MHz cycle count from vsync to the first scanline, plus a little slack.
#define LL_EARLY_Y 96
#define LL_BEAM_BASE 5200
