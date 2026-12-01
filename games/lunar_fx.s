// Lunar Lander engine for lunar.cc: vsync, keys, the LEM's physics and
// touchdown test, composition of the rotated LEM and its flame, camera
// pans, terrain strips, HUD digits, debris and stars. Units are in
// lunar.h.
//
// Only what runs with the shadow screen mapped (the paints, and every
// table or variable they read) sits in .text.blitter below &3000. The
// rest links high in .text.lunar / .bss.lunar and must finish its reads
// before it calls a paint.
//
// Terrain: the world is 256 byte columns. terrain_build turns the height
// map into one strip per world column (the bytes from its highest inked
// row down to the bottom of its crest), kept low in ts_*. Below a strip
// the ground is a texture that repeats every screen row and byte, so a
// camera pan of one byte column only rewrites, for each screen column,
// the rows where the old and new strips differ.

#include "lunar.h"

.set OSBYTE 0xfff4
.set OSWORD 0xfff1
.set SYSVIA_LATCH 0xfe40
.set SYSVIA_DDRA 0xfe43
.set SYSVIA_PORTA 0xfe4f
// User VIA timer 2 is restarted from &FFFF at every vsync (frame_wait) and
// then counts the 2 MHz cycles since the vertical sync pulse.
.set UVIA_T2L 0xfe68
.set UVIA_T2H 0xfe69

// Zero page. davecc owns up to &5C. Z* are scratch for the paints below
// &3000, H* for the high routines that call them; SP/DP/T* (&70-&77)
// are shared scratch with screen1.s.
.set Z0 0x5d
.set Z1 0x5e
.set Z2 0x5f
.set Z3 0x60
.set Z4 0x61
.set Z5 0x62
.set Z6 0x63
.set Z7 0x64
.set Z8 0x65
.set Z9 0x66
.set Z10 0x67
.set H0 0x68
.set H1 0x69
.set H2 0x6a
.set H3 0x6b
.set H4 0x6c
.set H5 0x6d
.set H6 0x6e
.set H7 0x6f
.set SP 0x70
.set DP 0x72
.set T0 0x74
.set T1 0x75
.set T2 0x76
.set T3 0x77

// Sprite slots (lander body and flame, on screen and pending): the first
// nine bytes after VIS are lem_eor's parameters in order.
.set SL_VIS 0
.set SL_LO 1
.set SL_HI 2
.set SL_BX 3
.set SL_TOP 4
.set SL_C0 5
.set SL_C1 6
.set SL_R0 7
.set SL_R1 8
.set SL_ROWS 9
.set SL_ID 10
.set SL_SIZE 11
.set S_BCUR 0
.set S_BNEW 11
.set S_FCUR 22
.set S_FNEW 33

// ===========================================================================
// Below &3000: paints and what they read.
// ===========================================================================

.section ".text.blitter.ll", "ax", @progbits

ll_row_lo:
.byte 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80
.byte 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80
.byte 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80
.byte 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80
ll_row_hi:
.byte 0x30, 0x32, 0x35, 0x37, 0x3a, 0x3c, 0x3f, 0x41
.byte 0x44, 0x46, 0x49, 0x4b, 0x4e, 0x50, 0x53, 0x55
.byte 0x58, 0x5a, 0x5d, 0x5f, 0x62, 0x64, 0x67, 0x69
.byte 0x6c, 0x6e, 0x71, 0x73, 0x76, 0x78, 0x7b, 0x7d

// Colour c of pixel p is ll_pixmask[c * 4 + p].
.global ll_pixmask
ll_pixmask:
.byte 0x00, 0x00, 0x00, 0x00
.byte 0x08, 0x04, 0x02, 0x01
.byte 0x80, 0x40, 0x20, 0x10
.byte 0x88, 0x44, 0x22, 0x11

// Ground texture by scanline (y & 7): white and red specks.
.global ll_tex
ll_tex:
.byte 0x80, 0x00, 0x00, 0x02, 0x00, 0x08, 0x00, 0x00

.global ts_top
ts_top:
.space LL_COLS
// Strip length; bit 7 set when the strip equals the previous column's.
.global ts_len
ts_len:
.space LL_COLS
.global ts_lo
ts_lo:
.space LL_COLS
.global ts_hi
ts_hi:
.space LL_COLS
.global ts_pool
ts_pool:
.space LL_STRIP_POOL

ll_bbuf0:
.space LL_BUF_COLS * LL_BUF_ROWS
ll_bbuf1:
.space LL_BUF_COLS * LL_BUF_ROWS
ll_fbuf0:
.space LL_FL_COLS * LL_FL_ROWS
ll_fbuf1:
.space LL_FL_COLS * LL_FL_ROWS

// Pixels for pix_batch: screen x (0..319), row, colour (0 skips).
.global pb_xl
pb_xl:
.space LL_STARS
.global pb_xh
pb_xh:
.space LL_STARS
.global pb_y
pb_y:
.space LL_STARS
.global pb_c
pb_c:
.space LL_STARS
.global pb_n
pb_n:
.byte 0

// Two-cell glyph staged by glyph_paint: left column then right column.
gp_stage:
.space 16
gp_col:
.byte 0
gp_y:
.byte 0

// lem_eor: buffer address, its screen byte column and top row, the
// inclusive column and row box to paint, the buffer's column height.
eb_lo:
.byte 0
eb_hi:
.byte 0
eb_bx:
.byte 0
eb_top:
.byte 0
eb_c0:
.byte 0
eb_c1:
.byte 0
eb_r0:
.byte 0
eb_r1:
.byte 0
eb_rows:
.byte 0

// strip_pan / strip_full: camera column, pan direction (1 right, 0xff
// left), screen columns [sb_c0, sb_c1).
sb_cam:
.byte 0
sb_dir:
.byte 0
sb_c0:
.byte 0
sb_c1:
.byte 0

// bar_put: columns [bp_c0, bp_c1] of the fuel bar; columns below bp_full
// get bp_ink, column bp_full gets bp_part, the rest are cleared.
bp_c0:
.byte 0
bp_c1:
.byte 0
bp_full:
.byte 0
bp_part:
.byte 0
bp_ink:
.byte 0

// SP = cell of screen column Z0 at pixel row A, Y = its scanline.
sb_addr:
  PHA
  LSR A
  LSR A
  LSR A
  TAX
  LDA Z0
  LSR A
  LSR A
  LSR A
  LSR A
  LSR A
  STA SP+1
  LDA Z0
  ASL A
  ASL A
  ASL A
  CLC
  ADC ll_row_lo, X
  STA SP
  LDA SP+1
  ADC ll_row_hi, X
  STA SP+1
  PLA
  AND #7
  TAY
  RTS

// Below scanline 7 a byte column continues 640 bytes on.
sb_next:
  LDY #0
  LDA SP
  CLC
  ADC #0x80
  STA SP
  LDA SP+1
  ADC #2
  STA SP+1
  RTS

// EOR a box of a composition buffer onto the screen. Rows that would
// fall below pixel row 255 are dropped (past &8000 is sideways RAM).
lem_eor:
  LDA eb_top
  CLC
  ADC eb_r1
  BCC le_fits
  LDA #255
  SEC
  SBC eb_top
  STA eb_r1
le_fits:
  LDA eb_r1
  CMP eb_r0
  BCS le_go
  RTS
le_go:
  LDA eb_top
  CLC
  ADC eb_r0
  STA Z0
  LDA eb_r1
  SEC
  SBC eb_r0
  STA Z1
  INC Z1
  // Z2/Z3 = cell address of column c0 at row Z0
  LDA eb_bx
  CLC
  ADC eb_c0
  STA Z3
  LDA #0
  STA Z4
  LDA Z3
  ASL A
  ROL Z4
  ASL A
  ROL Z4
  ASL A
  ROL Z4
  STA Z2
  LDA Z0
  LSR A
  LSR A
  LSR A
  TAX
  LDA Z2
  CLC
  ADC ll_row_lo, X
  STA Z2
  LDA Z4
  ADC ll_row_hi, X
  STA Z3
  // Z5 = buffer index of (c0, r0)
  LDA eb_r0
  LDX eb_c0
  BEQ le_ix
le_mul:
  CLC
  ADC eb_rows
  DEX
  BNE le_mul
le_ix:
  STA Z5
  LDA eb_lo
  STA le_src+1
  LDA eb_hi
  STA le_src+2
  LDA eb_c0
  STA Z6
  LDA Z0
  AND #7
  STA Z7
  JSR shadow_on
le_col:
  LDA Z2
  STA SP
  LDA Z3
  STA SP+1
  LDX Z5
  LDY Z7
  LDA Z1
  STA Z8
le_seg:
  TYA
  CLC
  ADC Z8
  CMP #8
  BCC le_short
  SBC #8
  STA Z8
  LDA #8
  STA Z9
  BNE le_run
le_short:
  STA Z9
  LDA #0
  STA Z8
le_run:
le_src:
  LDA 0xffff, X
  BEQ le_skip
  EOR (SP), Y
  STA (SP), Y
le_skip:
  INX
  INY
  CPY Z9
  BNE le_run
  LDA Z8
  BEQ le_coldone
  JSR sb_next
  JMP le_seg
le_coldone:
  LDA Z6
  CMP eb_c1
  BEQ le_done
  INC Z6
  LDA Z2
  CLC
  ADC #8
  STA Z2
  BCC le_nc
  INC Z3
le_nc:
  LDA Z5
  CLC
  ADC eb_rows
  STA Z5
  JMP le_col
le_done:
  JMP shadow_off

// One camera step: for each screen column the old world column is the
// neighbour on the side the camera came from.
strip_pan:
  LDA sb_c0
  STA Z0
  LDA #0
  STA Z3
  LDA Z0
  ASL A
  ROL Z3
  ASL A
  ROL Z3
  ASL A
  ROL Z3
  STA Z2
  LDA sb_cam
  CLC
  ADC Z0
  STA Z4
  JSR shadow_on
sp_col:
  LDX Z4
  BIT sb_dir
  BMI sp_lft
  LDA ts_len, X
  BMI sp_skip
  TXA
  TAY
  DEY
  JMP sp_go
sp_lft:
  TXA
  TAY
  INY
  LDA ts_len, Y
  BPL sp_go
sp_skip:
  JMP sp_next
sp_go:
  LDA ts_lo, X
  STA sp_src+1
  LDA ts_hi, X
  STA sp_src+2
  LDA ts_len, X
  AND #0x7f
  STA Z7
  LDA ts_top, X
  STA Z6
  CLC
  ADC Z7
  STA Z8
  LDA ts_len, Y
  AND #0x7f
  CLC
  ADC ts_top, Y
  STA Z9
  LDA ts_top, Y
  CMP Z6
  BCC sp_top
  LDA Z6
sp_top:
  STA Z10
  LSR A
  LSR A
  LSR A
  TAX
  LDA Z2
  CLC
  ADC ll_row_lo, X
  STA SP
  LDA Z3
  ADC ll_row_hi, X
  STA SP+1
  LDA Z10
  AND #7
  TAY
  // Sky above the new strip.
  LDA Z6
  SEC
  SBC Z10
  BEQ sp_band
  TAX
sp_sky:
  LDA #0
  STA (SP), Y
  INY
  CPY #8
  BNE sp_sky1
  JSR sb_next
sp_sky1:
  DEX
  BNE sp_sky
sp_band:
  LDX #0
sp_bl:
sp_src:
  LDA 0xffff, X
  STA (SP), Y
  INY
  CPY #8
  BNE sp_b1
  JSR sb_next
sp_b1:
  INX
  CPX Z7
  BNE sp_bl
  // Texture where the old strip reached lower.
  LDA Z9
  SEC
  SBC Z8
  BEQ sp_next
  BCC sp_next
  TAX
sp_tx:
  LDA ll_tex, Y
  STA (SP), Y
  INY
  CPY #8
  BNE sp_tx1
  JSR sb_next
sp_tx1:
  DEX
  BNE sp_tx
sp_next:
  INC Z4
  LDA Z2
  CLC
  ADC #8
  STA Z2
  BCC sp_nc
  INC Z3
sp_nc:
  INC Z0
  LDA Z0
  CMP sb_c1
  BEQ sp_done
  AND #15
  BEQ sp_irq
  JMP sp_col
sp_irq:
  JSR shadow_off
  JSR shadow_on
  JMP sp_col
sp_done:
  JMP shadow_off

// Whole columns: each strip, then texture down to row 255. The sky above
// is left alone (the screen starts cleared).
strip_full:
  LDA sb_c0
  STA Z0
  JSR shadow_on
sf_col:
  LDA sb_cam
  CLC
  ADC Z0
  TAX
  LDA ts_lo, X
  STA sf_src+1
  LDA ts_hi, X
  STA sf_src+2
  LDA ts_len, X
  AND #0x7f
  STA Z7
  LDA ts_top, X
  STA Z6
  JSR sb_addr
  LDX #0
sf_band:
sf_src:
  LDA 0xffff, X
  STA (SP), Y
  INY
  CPY #8
  BNE sf_b1
  JSR sb_next
sf_b1:
  INX
  CPX Z7
  BNE sf_band
  LDA Z6
  CLC
  ADC Z7
  EOR #0xff
  CLC
  ADC #1
  TAX
sf_tx:
  LDA ll_tex, Y
  STA (SP), Y
  INY
  CPY #8
  BNE sf_tx1
  JSR sb_next
sf_tx1:
  DEX
  BNE sf_tx
  INC Z0
  LDA Z0
  CMP sb_c1
  BEQ sf_done
  AND #7
  BNE sf_col
  JSR shadow_off
  JSR shadow_on
  JMP sf_col
sf_done:
  JMP shadow_off

// Paint pb_n pixels from pb_*: EOR, or OR when pb_op holds ORA (zp),Y.
.global pix_batch
pix_batch:
  JSR shadow_on
  LDX #0
pb_loop:
  CPX pb_n
  BCS pb_done
  LDA pb_c, X
  BEQ pb_next
  ASL A
  ASL A
  STA Z0
  LDA pb_xl, X
  AND #3
  ORA Z0
  TAY
  LDA ll_pixmask, Y
  STA Z1
  LDA pb_xl, X
  AND #0xfc
  ASL A
  STA SP
  LDA pb_xh, X
  ROL A
  STA SP+1
  LDA pb_y, X
  LSR A
  LSR A
  LSR A
  TAY
  LDA SP
  CLC
  ADC ll_row_lo, Y
  STA SP
  LDA SP+1
  ADC ll_row_hi, Y
  STA SP+1
  LDA pb_y, X
  AND #7
  TAY
  LDA Z1
pb_op:
  EOR (SP), Y
  STA (SP), Y
pb_next:
  INX
  JMP pb_loop
pb_done:
  JMP shadow_off

// Copy gp_stage to the two byte columns at (gp_col, gp_y).
stage_put:
  LDA gp_col
  STA Z0
  LDA gp_y
  JSR sb_addr
  JSR shadow_on
  LDX #0
sg_l0:
  LDA gp_stage, X
  STA (SP), Y
  INY
  CPY #8
  BNE sg_a0
  JSR sb_next
sg_a0:
  INX
  CPX #8
  BNE sg_l0
  INC Z0
  LDA gp_y
  JSR sb_addr
  LDX #8
sg_l1:
  LDA gp_stage, X
  STA (SP), Y
  INY
  CPY #8
  BNE sg_a1
  JSR sb_next
sg_a1:
  INX
  CPX #16
  BNE sg_l1
  JMP shadow_off

bar_put:
  LDA bp_c0
  STA Z0
  JSR shadow_on
bp_col:
  LDA Z0
  CMP bp_full
  BCC bp_solid
  BEQ bp_edge
  LDA #0
  BEQ bp_put
bp_solid:
  LDA bp_ink
  BNE bp_put
bp_edge:
  LDA bp_part
bp_put:
  STA Z1
  LDA #LL_BAR_Y
  JSR sb_addr
  LDA Z1
  STA (SP), Y
  INY
  STA (SP), Y
  INY
  STA (SP), Y
  LDA Z0
  CMP bp_c1
  BEQ bp_done
  INC Z0
  JMP bp_col
bp_done:
  JMP shadow_off
// End of everything read while the shadow screen is mapped (the build checks
// this stays below &3000).
.global ll_low_end
ll_low_end:
  NOP

// ===========================================================================
// High memory: everything that runs with the shadow screen unmapped.
// ===========================================================================

.section ".bss", "aw", @nobits

// Pixel order reversed (for mirrored frames).
ll_rev:
.space 256
// Height map with one byte of wrap before and four after.
ll_hmem:
.space 1
.global ll_hmap
ll_hmap:
.space LL_WORLD_W + 4
.global ll_padbits
ll_padbits:
.space LL_WORLD_W / 8

// Position (16-bit fraction then integer) and velocity (1/65536 px a
// frame, 24-bit signed) of the lander centre.
.global ll_xf
ll_xf:
.space 2
.global ll_x
ll_x:
.space 2
.global ll_yf
ll_yf:
.space 2
.global ll_y
ll_y:
.space 1
.global ll_vx
ll_vx:
.space 3
.global ll_vy
ll_vy:
.space 3
.global ll_ab
ll_ab:
.space 1
ll_rot_t:
.space 1
.global ll_thrust
ll_thrust:
.space 1
.global ll_fuel
ll_fuel:
.space 2
.global ll_grav
ll_grav:
.space 2
.global ll_ctrl
ll_ctrl:
.space 1
.global ll_touch
ll_touch:
.space 1
.global ll_alt
ll_alt:
.space 1
.global ll_hs
ll_hs:
.space 1
.global ll_vs
ll_vs:
.space 1
.global ll_hdir
ll_hdir:
.space 1
.global ll_vdir
ll_vdir:
.space 1
ll_snd_t:
.space 1
.global ll_frame
ll_frame:
.space 1
.global ll_mirror
ll_mirror:
.space 1
.global ll_aa
ll_aa:
.space 1

.global ll_cam
ll_cam:
.space 1
.global ll_pan
ll_pan:
.space 1
.global ll_pan_pend
ll_pan_pend:
.space 1
.global ll_sx
ll_sx:
.space 2
.global ll_zone_top
ll_zone_top:
.space 1
.global ll_show
ll_show:
.space 1
.global ll_err
ll_err:
.space 1

ll_slots:
.space SL_SIZE * 4
// What each composition buffer holds (frame, mirror, shift; 0xff none)
// and the box it last inked.
ll_bkf:
.space 2
ll_bkm:
.space 2
ll_bks:
.space 2
ll_bb_c0:
.space 2
ll_bb_c1:
.space 2
ll_bb_r0:
.space 2
ll_bb_r1:
.space 2
ll_fb_c0:
.space 2
ll_fb_c1:
.space 2
ll_fb_r0:
.space 2
ll_fb_r1:
.space 2
// Buffer addresses (set by ll_init).
ll_buf_lo:
.space 2
ll_buf_hi:
.space 2
ll_fbuf_lo:
.space 2
ll_fbuf_hi:
.space 2
// A mirrored column, and the touchdown profile of frame pf_frame:
// lowest inked row of each window column, 0xff where none.
cm_tmp:
.space LL_WIN
pf_bot:
.space LL_WIN
pf_frame:
.space 1
cm_body:
.space 2
cm_rk:
.space 1
cm_n:
.space 1
cm_c0:
.space 1
cm_nc:
.space 1
cm_r0:
.space 1
cm_nr:
.space 1
cm_data:
.space 2
cm_k:
.space 1
cm_shift:
.space 1
cm_bx:
.space 1
cm_top:
.space 1

.global ll_npads
ll_npads:
.space 1
ll_pad_xl:
.space LL_PADS
ll_pad_xh:
.space LL_PADS
ll_pad_w:
.space LL_PADS
ll_pad_y:
.space LL_PADS
.global ll_pad_lc
ll_pad_lc:
.space LL_PADS
.global ll_pad_ly
ll_pad_ly:
.space LL_PADS
.global ll_pad_m
ll_pad_m:
.space LL_PADS

.global ll_ctl_x
ll_ctl_x:
.space 2 * LL_CTL_MAX
.global ll_ctl_h
ll_ctl_h:
.space LL_CTL_MAX
.global ll_ctl_f
ll_ctl_f:
.space LL_CTL_MAX
.global ll_ctl_n
ll_ctl_n:
.space 1

// level_make: roughness in, and its working state.
.global ll_amp
ll_amp:
.space 1
lm_npts:
.space 1
lm_lasth:
.space 1
lm_starth:
.space 1
lm_x:
.space 2
lm_order:
.space LL_PADS
lm_i:
.space 1
lm_m:
.space 1
lm_w:
.space 1
lm_px:
.space 2
lm_py:
.space 1
lm_inh:
.space 1
lm_outh:
.space 1
lm_kind:
.space 1
lm_ptx:
.space 2
lm_pth:
.space 1
lm_ptf:
.space 1
rg_x1:
.space 2
rg_h1:
.space 1
rg_left:
.space 2
rg_step:
.space 1
rg_lim:
.space 1
rg_neg:
.space 1
// touch_eval results: pad (1 + index, 0 for none), its multiplier, the
// rating (3 perfect .. 1 hard, 0 broke up) and why it broke up (0 off
// the pads, 1 too fast, 2 tilted).
.global ll_land_pad
ll_land_pad:
.space 1
.global ll_land_mult
ll_land_mult:
.space 1
.global ll_land_rate
ll_land_rate:
.space 1
.global ll_land_why
ll_land_why:
.space 1
.global ll_spawn_left
ll_spawn_left:
.space 1
// 1 when the pending lander swap is safe right after vsync (see swap_early).
.global ll_early
ll_early:
.space 1
ll_hud_t:
.space 1
tt_t:
.space 2
ll_bar_px:
.space 2
ll_bar_ink:
.space 1
.global ll_score
ll_score:
.space 2
.global ll_hi
ll_hi:
.space 2
gp_glyph:
.space 1
gp_ink:
.space 1
gp_bg:
.space 1
.global hn_val
hn_val:
.space 2
hn_digits:
.space 1
// What the HUD shows now; hc_force repaints regardless.
hc_force:
.space 1
hc_alt:
.space 1
hc_hs:
.space 1
hc_hdir:
.space 1
hc_vs:
.space 1
hc_vdir:
.space 1
hc_fuel:
.space 2

dv_xf:
.space LL_DEBRIS
dv_yf:
.space LL_DEBRIS
dv_vxl:
.space LL_DEBRIS
dv_vxh:
.space LL_DEBRIS
dv_vyl:
.space LL_DEBRIS
dv_vyh:
.space LL_DEBRIS
dv_rest:
.space LL_DEBRIS

// terrain_build: per pixel of the column being built.
tb_lo:
.space 4
tb_hi:
.space 4
tb_h:
.space 4
tb_k:
.space 4
tb_used:
.space 2
tf_slope:
.space 2
tf_neg:
.space 1
tf_flat:
.space 1
tf_cnt:
.space 1
// flame_compose
fl_nx:
.space 2
fl_ny:
.space 2
fl_dx:
.space 1
fl_dy:
.space 1
fl_px:
.space 2
fl_py:
.space 2
fl_len:
.space 1
fl_k:
.space 1
fl_id:
.space 1

.section ".text.lunar", "ax", @progbits

// round(127 * sin(a * 2pi / 256)) for a = 0..64.
ll_sin:
.byte 0, 3, 6, 9, 12, 16, 19, 22, 25, 28, 31, 34, 37
.byte 40, 43, 46, 49, 51, 54, 57, 60, 63, 65, 68, 71, 73
.byte 76, 78, 81, 83, 85, 88, 90, 92, 94, 96, 98, 100, 102
.byte 104, 106, 107, 109, 111, 112, 113, 115, 116, 117, 118, 120, 121
.byte 122, 122, 123, 124, 125, 125, 126, 126, 126, 127, 127, 127, 127

// Pixels 0..3 of a nibble (bit 3 first) as a Mode 1 mask.
ll_nib:
.byte 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77
.byte 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
// The first n pixels of a byte.
ll_left:
.byte 0x00, 0x88, 0xcc, 0xee

hn_places:
.hword 10000, 1000, 100, 10, 1

// SOUND &10, -10, 6, 3: low white noise on the noise channel.
snd_rumble:
.hword 0x10, 0xfff6, 6, 3

.global rnd_seed
rnd_seed:
.hword 0xace1

.global frame_wait
frame_wait:
  LDA #19
  JSR OSBYTE
  LDA #0xff
  STA UVIA_T2L
  STA UVIA_T2H
  RTS

// ---------------------------------------------------------------------------
// Beam timing. After vsync the beam needs about 2.5 ms (5000 cycles) to
// reach the first scanline of the screen, then 64 us (128 cycles) a line.
// The lander is an EOR sprite, so it must never be swapped (erase + draw)
// while the beam is crossing it:
//  - a sprite whose top is low enough is swapped right after vsync, ahead
//    of the beam (swap_early, C++ runs the view first);
//  - a high one is swapped after the beam has passed its bottom (beam_sync).
// ---------------------------------------------------------------------------

// T0 = first inked row, T1 = last inked row over the visible slots.
bs_scan:
  LDA #255
  STA T0
  LDA #0
  STA T1
  LDX #S_BCUR
  JSR bs_one
  LDX #S_BNEW
  JSR bs_one
  LDX #S_FCUR
  JSR bs_one
  LDX #S_FNEW
bs_one:
  LDA ll_slots+SL_VIS, X
  BEQ bs_out
  LDA ll_slots+SL_TOP, X
  CLC
  ADC ll_slots+SL_R0, X
  BCS bs_bot
  CMP T0
  BCS bs_bot
  STA T0
bs_bot:
  LDA ll_slots+SL_TOP, X
  CLC
  ADC ll_slots+SL_R1, X
  BCC bs_ok
  LDA #255
bs_ok:
  CMP T1
  BCC bs_out
  STA T1
bs_out:
  RTS

// ll_early = 1 when the swap can run now, ahead of the beam.
.global swap_early
swap_early:
  JSR bs_scan
  LDA T0
  CMP #LL_EARLY_Y
  LDA #0
  ROL A
  STA ll_early
  RTS

// Wait until the beam has passed the lowest inked row (only needed when
// the sprite is too high for swap_early).
beam_sync:
  JSR bs_scan
  LDA T0
  CMP #LL_EARLY_Y
  BCS bsy_out
  // limit = 0xffff - (LL_BEAM_BASE + 128 * bottom) in T2/T3
  LDA T1
  LSR A
  STA T2
  LDA #0
  ROR A
  CLC
  ADC #LL_BEAM_BASE & 255
  STA T3
  LDA T2
  ADC #LL_BEAM_BASE >> 8
  EOR #0xff
  STA T2
  LDA T3
  EOR #0xff
  STA T3
bsy_wait:
  LDA UVIA_T2H
  STA T0
  LDA UVIA_T2L
  LDX UVIA_T2H
  CPX T0
  BNE bsy_wait
  CPX T2
  BCC bsy_out
  BNE bsy_wait
  CMP T3
  BCC bsy_out
  BEQ bsy_out
  JMP bsy_wait
bsy_out:
  RTS

.global keys_read
keys_read:
  LDA #0
  STA key_bits
  SEI
  LDA #0x7f
  STA SYSVIA_DDRA
  LDA #0x03
  STA SYSVIA_LATCH
  LDX #KEY_COUNT-1
kr_loop:
  LDA key_codes, X
  STA SYSVIA_PORTA
  LDA SYSVIA_PORTA
  BPL kr_up
  LDA key_bits
  ORA key_masks, X
  STA key_bits
kr_up:
  DEX
  BPL kr_loop
  LDA #0x0b
  STA SYSVIA_LATCH
  CLI
  RTS

// 16-bit xorshift; A = a fresh byte.
.global rnd8
rnd8:
  LDA rnd_seed+1
  LSR A
  LDA rnd_seed
  ROR A
  EOR rnd_seed+1
  STA rnd_seed+1
  ROR A
  EOR rnd_seed
  STA rnd_seed
  EOR rnd_seed+1
  STA rnd_seed+1
  RTS

// Tables, and no sprite on screen.
.global ll_init
ll_init:
  LDX #0
li_tab:
  TXA
  STA T0
  LDY #8
li_rev:
  LSR T0
  ROL A
  DEY
  BNE li_rev
  ASL A
  ADC #0x80
  ROL A
  ASL A
  ADC #0x80
  ROL A
  STA ll_rev, X
  INX
  BNE li_tab
  LDA #0xff
  STA pf_frame
  LDA #%lo(ll_bbuf0)
  STA ll_buf_lo
  LDA #%hi(ll_bbuf0)
  STA ll_buf_hi
  LDA #%lo(ll_bbuf1)
  STA ll_buf_lo+1
  LDA #%hi(ll_bbuf1)
  STA ll_buf_hi+1
  LDA #%lo(ll_fbuf0)
  STA ll_fbuf_lo
  LDA #%hi(ll_fbuf0)
  STA ll_fbuf_hi
  LDA #%lo(ll_fbuf1)
  STA ll_fbuf_lo+1
  LDA #%hi(ll_fbuf1)
  STA ll_fbuf_hi+1
  // fall through

// Forget what is on screen (after a CLS) and what the buffers hold.
.global lander_forget
lander_forget:
  LDA #0
  STA ll_slots+S_BCUR+SL_VIS
  STA ll_slots+S_BNEW+SL_VIS
  STA ll_slots+S_FCUR+SL_VIS
  STA ll_slots+S_FNEW+SL_VIS
  STA ll_slots+S_BCUR+SL_ID
  STA ll_slots+S_FCUR+SL_ID
  STA ll_pan_pend
  LDA #0xff
  STA ll_bkf
  STA ll_bkf+1
  LDX #0
  JSR bbuf_wipe
  LDX #1
  JSR bbuf_wipe
  LDX #0
  JSR fbuf_wipe
  LDX #1
  JMP fbuf_wipe

// Zero body buffer X and mark its box empty.
bbuf_wipe:
  LDA ll_buf_lo, X
  STA DP
  LDA ll_buf_hi, X
  STA DP+1
  LDY #LL_BUF_COLS * LL_BUF_ROWS - 1
  LDA #0
bw_l:
  STA (DP), Y
  DEY
  CPY #0xff
  BNE bw_l
  STA ll_bb_c0, X
  STA ll_bb_c1, X
  STA ll_bb_r0, X
  STA ll_bb_r1, X
  RTS

fbuf_wipe:
  LDA ll_fbuf_lo, X
  STA DP
  LDA ll_fbuf_hi, X
  STA DP+1
  LDY #LL_FL_COLS * LL_FL_ROWS - 1
  LDA #0
fw_l:
  STA (DP), Y
  DEY
  CPY #0xff
  BNE fw_l
  STA ll_fb_c0, X
  STA ll_fb_c1, X
  STA ll_fb_r0, X
  STA ll_fb_r1, X
  RTS

// Zero rows r0..r1 of columns c0..c1 of the buffer at DP, column height
// in T2. Entered with the box in T0 (c0), T1 (c1), H6 (r0), H7 (r1).
box_wipe:
  LDA T0
  TAX
  LDA H6
bx_ix:
  CPX #0
  BEQ bx_go
  CLC
  ADC T2
  DEX
  JMP bx_ix
bx_go:
  TAY
bx_col:
  STY T3
  LDA H7
  SEC
  SBC H6
  TAX
  LDA #0
bx_row:
  STA (DP), Y
  INY
  DEX
  BPL bx_row
  LDA T3
  CLC
  ADC T2
  TAY
  LDA T0
  CMP T1
  BEQ bx_done
  INC T0
  JMP bx_col
bx_done:
  RTS

// ll_frame / ll_mirror / ll_aa from ll_ab.
ang_split:
  LDA ll_ab
  SEC
  SBC #128
  LDX #0
  BCS as_pos
  EOR #0xff
  ADC #1
  INX
as_pos:
  STA ll_aa
  STX ll_mirror
  LSR A
  STA ll_frame
  RTS

// DP = frame record for ll_frame (6 bytes each).
frame_rec:
  LDA ll_frame
  ASL A
  STA T0
  ASL A
  CLC
  ADC T0
  CLC
  ADC #%lo(k_ll_frames)
  STA DP
  LDA #%hi(k_ll_frames)
  ADC #0
  STA DP+1
  RTS

// T0/T1 = signed 16-bit A * 8 for thrust (A = 0..127).
thrust_of:
  STA T0
  LDA #0
  STA T1
  ASL T0
  ROL T1
  ASL T0
  ROL T1
  ASL T0
  ROL T1
  RTS

// Negate T0/T1.
neg_t:
  LDA #0
  SEC
  SBC T0
  STA T0
  LDA #0
  SBC T1
  STA T1
  RTS

// ---------------------------------------------------------------------------
// One frame of flight: steering, thrust, gravity, motion, then where the
// feet are against the ground.
// ---------------------------------------------------------------------------
.global lander_step
lander_step:
  LDA ll_ctrl
  BNE ls_go
  RTS
ls_go:
  LDA #0
  STA ll_thrust
  LDA ll_ctrl
  AND #LL_CTRL_KEYS
  BNE ls_keys
  JMP ls_fall
ls_keys:
  LDA key_bits
  AND #KEY_LEFT | KEY_RIGHT
  BNE ls_turn
  STA ll_rot_t
  BEQ ls_thrust
ls_turn:
  LDX ll_rot_t
  CPX #255
  BEQ ls_held
  INX
  STX ll_rot_t
ls_held:
  LDY #1
  CPX #12
  BCC ls_step
  INY
ls_step:
  STY T0
  LSR A
  BCC ls_right
  LDA ll_ab
  SEC
  SBC T0
  CMP #LL_AB_MIN
  BCS ls_setab
  LDA #LL_AB_MIN
  BNE ls_setab
ls_right:
  LDA ll_ab
  CLC
  ADC T0
  CMP #LL_AB_MAX + 1
  BCC ls_setab
  LDA #LL_AB_MAX
ls_setab:
  STA ll_ab
ls_thrust:
  LDA key_bits
  AND #KEY_THRUST
  BEQ ls_quiet_j
  LDA ll_fuel
  ORA ll_fuel+1
  BNE ls_burn
ls_quiet_j:
  JMP ls_quiet
ls_burn:
  LDA ll_fuel
  BNE ls_dec
  DEC ll_fuel+1
ls_dec:
  DEC ll_fuel
  INC ll_thrust
  JSR ang_split
  // Sideways: + sin to the right.
  LDX ll_aa
  LDA ll_sin, X
  JSR thrust_of
  LDA ll_mirror
  BEQ ls_ax
  JSR neg_t
ls_ax:
  LDA ll_vx
  CLC
  ADC T0
  STA ll_vx
  LDA ll_vx+1
  ADC T1
  STA ll_vx+1
  LDA T1
  AND #0x80
  BEQ ls_axp
  LDA #0xff
ls_axp:
  ADC ll_vx+2
  STA ll_vx+2
  // Up: - cos.
  LDA #64
  SEC
  SBC ll_aa
  TAX
  LDA ll_sin, X
  JSR thrust_of
  LDA ll_vy
  SEC
  SBC T0
  STA ll_vy
  LDA ll_vy+1
  SBC T1
  STA ll_vy+1
  LDA ll_vy+2
  SBC #0
  STA ll_vy+2
  // Rumble every fourth frame.
  DEC ll_snd_t
  BPL ls_fall
  LDA #3
  STA ll_snd_t
  LDA #7
  LDX #%lo(snd_rumble)
  LDY #%hi(snd_rumble)
  JSR OSWORD
  JMP ls_fall
ls_quiet:
  LDA #0
  STA ll_snd_t
ls_fall:
  LDA ll_vy
  CLC
  ADC ll_grav
  STA ll_vy
  LDA ll_vy+1
  ADC ll_grav+1
  STA ll_vy+1
  LDA ll_vy+2
  ADC #0
  STA ll_vy+2
  // Speed limit 3 px a frame each way.
  LDX #0
  JSR ls_clamp
  LDX #3
  JSR ls_clamp
  // Move. x wraps at 1024.
  LDA ll_vx+2
  AND #0x80
  BEQ ls_xs
  LDA #0xff
ls_xs:
  STA T0
  LDA ll_xf
  CLC
  ADC ll_vx
  STA ll_xf
  LDA ll_xf+1
  ADC ll_vx+1
  STA ll_xf+1
  LDA ll_x
  ADC ll_vx+2
  STA ll_x
  LDA ll_x+1
  ADC T0
  AND #3
  STA ll_x+1
  LDA ll_yf
  CLC
  ADC ll_vy
  STA ll_yf
  LDA ll_yf+1
  ADC ll_vy+1
  STA ll_yf+1
  LDA ll_y
  ADC ll_vy+2
  STA ll_y
  CMP #LL_Y_MIN
  BCS ls_low
  LDA #LL_Y_MIN
  STA ll_y
  LDA #0
  STA ll_yf
  STA ll_yf+1
  LDA ll_vy+2
  BPL ls_low
  LDA #0
  STA ll_vy
  STA ll_vy+1
  STA ll_vy+2
ls_low:
  JSR ang_split
  JSR ls_feet
  // HUD speeds in px a second: |v| / 256 * 50 / 256.
  LDX #0
  JSR ls_speed
  STA ll_hs
  STY ll_hdir
  LDX #3
  JSR ls_speed
  STA ll_vs
  STY ll_vdir
  RTS

// Clamp the velocity at ll_vx + X to +-3 px a frame.
ls_clamp:
  LDA ll_vx+2, X
  BMI lc_neg
  CMP #3
  BCC lc_ok
  LDA #0xff
  STA ll_vx, X
  STA ll_vx+1, X
  LDA #2
  STA ll_vx+2, X
lc_ok:
  RTS
lc_neg:
  CMP #0xfd
  BCS lc_ok
  LDA #0
  STA ll_vx, X
  STA ll_vx+1, X
  LDA #0xfd
  STA ll_vx+2, X
  RTS

// A = |velocity at ll_vx + X| in px a second, Y = 0 still, 1 for +, 2
// for -.
ls_speed:
  LDY #1
  LDA ll_vx+1, X
  STA T0
  LDA ll_vx+2, X
  STA T1
  BPL lsp_abs
  INY
  JSR neg_t
lsp_abs:
  // T2/T3 = |v| * 2, then add * 16 and * 32 into H0/H1.
  ASL T0
  ROL T1
  LDA T0
  STA H0
  LDA T1
  STA H1
  ASL T0
  ROL T1
  ASL T0
  ROL T1
  ASL T0
  ROL T1
  LDA H0
  CLC
  ADC T0
  STA H0
  LDA H1
  ADC T1
  STA H1
  ASL T0
  ROL T1
  LDA H0
  CLC
  ADC T0
  LDA H1
  ADC T1
  BNE lsp_out
  LDY #0
lsp_out:
  RTS

// Feet against the height map: ll_touch = 1 when any inked column of the
// frame's bottom profile reaches the ground, ll_alt = the clearance.
ls_feet:
  LDA #0
  STA ll_touch
  LDA #255
  STA ll_alt
  LDA ll_frame
  CMP pf_frame
  BEQ lf_have
  STA pf_frame
  JSR pf_build
lf_have:
  LDA #0
  STA H6
lf_col:
  LDX H6
  LDA pf_bot, X
  CMP #0xff
  BEQ lf_next
  // row = y - 12 + bottom
  CLC
  ADC ll_y
  SEC
  SBC #12
  STA H7
  // world x = x - 12 + window column (mirrored: 23 - column)
  LDA H6
  LDX ll_mirror
  BEQ lf_unm
  EOR #0xff
  CLC
  ADC #LL_WIN
lf_unm:
  SEC
  SBC #12
  STA T0
  LDA #0
  SBC #0
  STA T1
  LDA T0
  CLC
  ADC ll_x
  STA T0
  LDA T1
  ADC ll_x+1
  AND #3
  STA T1
  LDA T0
  CLC
  ADC #%lo(ll_hmap)
  STA DP
  LDA T1
  ADC #%hi(ll_hmap)
  STA DP+1
  LDY #0
  LDA (DP), Y
  // clearance = h - row - 1
  CLC
  SBC H7
  BCS lf_above
  LDA #0
  STA ll_alt
  LDA #1
  STA ll_touch
  BNE lf_next
lf_above:
  BNE lf_gap
  LDX #1
  STX ll_touch
lf_gap:
  CMP ll_alt
  BCS lf_next
  STA ll_alt
lf_next:
  INC H6
  LDA H6
  CMP #LL_WIN
  BNE lf_col
  RTS

// pf_bot for frame ll_frame, from the frame's column data.
pf_build:
  LDX #LL_WIN - 1
  LDA #0xff
pq_clr:
  STA pf_bot, X
  DEX
  BPL pq_clr
  JSR frame_rec
  LDY #0
  LDA (DP), Y
  STA H2
  INY
  LDA (DP), Y
  STA H3
  LDY #4
  LDA (DP), Y
  STA H4
  INY
  LDA (DP), Y
  STA H5
  LDA H3
  ASL A
  CLC
  ADC H4
  STA H0
  LDA H5
  ADC #0
  STA H1
  LDA #0
  STA H6
pq_col:
  LDA H4
  STA DP
  LDA H5
  STA DP+1
  LDA H6
  ASL A
  TAY
  LDA (DP), Y
  STA T0
  INY
  LDA (DP), Y
  STA T1
  LDA H0
  STA DP
  LDA H1
  STA DP+1
  LDA #0
  STA H7
pq_pix:
  LDX H7
  LDA tb_pmask, X
  STA T2
  LDY T1
pq_scan:
  DEY
  BMI pq_none
  LDA (DP), Y
  AND T2
  BEQ pq_scan
  TYA
  CLC
  ADC T0
  STA T3
  LDA H2
  CLC
  ADC H6
  ASL A
  ASL A
  ORA H7
  TAX
  LDA T3
  STA pf_bot, X
pq_none:
  INC H7
  LDA H7
  CMP #4
  BNE pq_pix
  LDA H0
  CLC
  ADC T1
  STA H0
  BCC pq_nc
  INC H1
pq_nc:
  INC H6
  LDA H6
  CMP H3
  BNE pq_col
  RTS

// ---------------------------------------------------------------------------
// Camera: pan a byte column a frame while the lander is outside the dead
// zone, until it is LL_PAN_SETTLE past the middle. ll_sx = lander screen x.
// ---------------------------------------------------------------------------
.global camera_step
camera_step:
  JSR cam_rel
  LDA ll_pan
  BNE cs_moving
  LDA ll_sx+1
  BMI cs_left
  BNE cs_right
  LDA ll_sx
  CMP #LL_PAN_LO
  BCC cs_left
  CMP #LL_PAN_HI
  BCC cs_out
cs_right:
  LDA #1
  STA ll_pan
  BNE cs_moving
cs_left:
  LDA #0xff
  STA ll_pan
cs_moving:
  LDA ll_pan
  STA ll_pan_pend
  CLC
  ADC ll_cam
  STA ll_cam
  JSR cam_rel
  LDA ll_pan
  BMI cs_lstop
  LDA ll_sx+1
  BNE cs_out
  LDA ll_sx
  CMP #160 - LL_PAN_SETTLE + 1
  BCS cs_out
  BCC cs_stop
cs_lstop:
  LDA ll_sx+1
  BMI cs_out
  BNE cs_stop
  LDA ll_sx
  CMP #160 + LL_PAN_SETTLE
  BCC cs_out
cs_stop:
  LDA #0
  STA ll_pan
cs_out:
  RTS

// ll_sx = lander x - camera, as -512..511.
.global cam_rel
cam_rel:
  LDA ll_cam
  STA T0
  LDA #0
  ASL T0
  ROL A
  ASL T0
  ROL A
  STA T1
  LDA ll_x
  SEC
  SBC T0
  STA ll_sx
  LDA ll_x+1
  SBC T1
  AND #3
  CMP #2
  BCC cr_pos
  ORA #0xfc
cr_pos:
  STA ll_sx+1
  RTS

// ---------------------------------------------------------------------------
// Composition: the pending body and flame slots for the lander at
// (ll_sx, ll_y), reusing a buffer that already holds the right image.
// ---------------------------------------------------------------------------
.global lander_compose
lander_compose:
  JSR ang_split
  LDA ll_sx
  SEC
  SBC #12
  STA T0
  LDA ll_sx+1
  SBC #0
  STA T1
  LDA T0
  AND #3
  STA cm_shift
  LDA T0
  LSR T1
  ROR A
  LSR T1
  ROR A
  STA cm_bx
  LDA ll_y
  SEC
  SBC #12
  STA cm_top
  LDX ll_slots+S_BCUR+SL_ID
  JSR bkey_match
  BEQ lc_have
  TXA
  EOR #1
  TAX
  JSR bkey_match
  BEQ lc_have
  JSR body_compose
lc_have:
  LDA ll_show
  STA ll_slots+S_BNEW+SL_VIS
  LDA ll_buf_lo, X
  STA ll_slots+S_BNEW+SL_LO
  LDA ll_buf_hi, X
  STA ll_slots+S_BNEW+SL_HI
  LDA cm_bx
  STA ll_slots+S_BNEW+SL_BX
  LDA cm_top
  STA ll_slots+S_BNEW+SL_TOP
  LDA ll_bb_c0, X
  STA ll_slots+S_BNEW+SL_C0
  LDA ll_bb_c1, X
  STA ll_slots+S_BNEW+SL_C1
  LDA ll_bb_r0, X
  STA ll_slots+S_BNEW+SL_R0
  LDA ll_bb_r1, X
  STA ll_slots+S_BNEW+SL_R1
  LDA #LL_BUF_ROWS
  STA ll_slots+S_BNEW+SL_ROWS
  STX ll_slots+S_BNEW+SL_ID
  LDA ll_show
  BEQ lc_noflame
  LDA ll_thrust
  BEQ lc_noflame
  JMP flame_compose
lc_noflame:
  LDA #0
  STA ll_slots+S_FNEW+SL_VIS
  RTS

// Z set when body buffer X holds the image wanted now.
bkey_match:
  LDA ll_bkf, X
  CMP ll_frame
  BNE bm_out
  LDA ll_bkm, X
  CMP ll_mirror
  BNE bm_out
  LDA ll_bks, X
  CMP cm_shift
bm_out:
  RTS

// Draw frame ll_frame (mirrored, shifted) into body buffer X. Each
// column is ORed in at its own rows: SP = the buffer column it starts in,
// T2/T3 the next one (for the pixels a shift pushes over), DP its data.
body_compose:
  STX fl_id
  LDA ll_buf_lo, X
  STA DP
  LDA ll_buf_hi, X
  STA DP+1
  LDA ll_bb_c0, X
  STA T0
  LDA ll_bb_c1, X
  STA T1
  LDA ll_bb_r0, X
  STA H6
  LDA ll_bb_r1, X
  STA H7
  LDA #LL_BUF_ROWS
  STA T2
  JSR box_wipe
  JSR frame_rec
  LDY #0
  LDA (DP), Y
  STA cm_c0
  INY
  LDA (DP), Y
  STA cm_nc
  INY
  LDA (DP), Y
  STA cm_r0
  INY
  LDA (DP), Y
  STA cm_nr
  INY
  LDA (DP), Y
  STA cm_data
  INY
  LDA (DP), Y
  STA cm_data+1
  LDX fl_id
  LDA ll_frame
  STA ll_bkf, X
  LDA ll_mirror
  STA ll_bkm, X
  LDA cm_shift
  STA ll_bks, X
  LDA cm_r0
  STA ll_bb_r0, X
  CLC
  ADC cm_nr
  SEC
  SBC #1
  STA ll_bb_r1, X
  LDA cm_c0
  LDY ll_mirror
  BEQ bc_c0
  CLC
  ADC cm_nc
  EOR #0xff
  SEC
  ADC #LL_WIN / 4
bc_c0:
  STA ll_bb_c0, X
  CLC
  ADC cm_nc
  SEC
  SBC #1
  LDY cm_shift
  BEQ bc_c1
  CLC
  ADC #1
bc_c1:
  STA ll_bb_c1, X
  // Column bytes follow the (first row, rows) pairs.
  LDA cm_nc
  ASL A
  CLC
  ADC cm_data
  STA cm_body
  LDA cm_data+1
  ADC #0
  STA cm_body+1
  LDA #0
  STA cm_k
bc_col:
  LDA cm_data
  STA DP
  LDA cm_data+1
  STA DP+1
  LDA cm_k
  ASL A
  TAY
  LDA (DP), Y
  STA cm_rk
  INY
  LDA (DP), Y
  STA cm_n
  LDA cm_c0
  CLC
  ADC cm_k
  LDY ll_mirror
  BEQ bc_dc
  EOR #0xff
  SEC
  ADC #LL_WIN / 4 - 1
bc_dc:
  TAY
  LDX fl_id
  LDA ll_buf_lo, X
  STA SP
  LDA ll_buf_hi, X
  STA SP+1
bc_mul:
  CPY #0
  BEQ bc_madd
  LDA SP
  CLC
  ADC #LL_BUF_ROWS
  STA SP
  BCC bc_mnc
  INC SP+1
bc_mnc:
  DEY
  JMP bc_mul
bc_madd:
  LDA SP
  CLC
  ADC cm_rk
  STA SP
  BCC bc_mnc2
  INC SP+1
bc_mnc2:
  LDA SP
  CLC
  ADC #LL_BUF_ROWS
  STA T2
  LDA SP+1
  ADC #0
  STA T3
  LDA cm_body
  STA DP
  LDA cm_body+1
  STA DP+1
  LDA cm_body
  CLC
  ADC cm_n
  STA cm_body
  BCC bc_bnc
  INC cm_body+1
bc_bnc:
  LDA ll_mirror
  BEQ bc_run
  LDY #0
bc_rev:
  LDA (DP), Y
  TAX
  LDA ll_rev, X
  STA cm_tmp, Y
  INY
  CPY cm_n
  BNE bc_rev
  LDA #%lo(cm_tmp)
  STA DP
  LDA #%hi(cm_tmp)
  STA DP+1
bc_run:
  LDY #0
  LDX cm_shift
  BEQ bc_v0
  DEX
  BEQ bc_v1
  DEX
  BEQ bc_v2
  JMP bc_v3
bc_v0:
  LDA (DP), Y
  STA (SP), Y
  INY
  CPY cm_n
  BNE bc_v0
  JMP bc_cdone
bc_v1:
  LDA (DP), Y
  LSR A
  AND #0x77
  ORA (SP), Y
  STA (SP), Y
  LDA (DP), Y
  ASL A
  ASL A
  ASL A
  AND #0x88
  ORA (T2), Y
  STA (T2), Y
  INY
  CPY cm_n
  BNE bc_v1
  JMP bc_cdone
bc_v2:
  LDA (DP), Y
  LSR A
  LSR A
  AND #0x33
  ORA (SP), Y
  STA (SP), Y
  LDA (DP), Y
  ASL A
  ASL A
  AND #0xcc
  ORA (T2), Y
  STA (T2), Y
  INY
  CPY cm_n
  BNE bc_v2
  JMP bc_cdone
bc_v3:
  LDA (DP), Y
  LSR A
  LSR A
  LSR A
  AND #0x11
  ORA (SP), Y
  STA (SP), Y
  LDA (DP), Y
  ASL A
  AND #0xee
  ORA (T2), Y
  STA (T2), Y
  INY
  CPY cm_n
  BNE bc_v3
bc_cdone:
  INC cm_k
  LDA cm_k
  CMP cm_nc
  BEQ bc_out
  JMP bc_col
bc_out:
  LDX fl_id
  RTS

// The flame: a flickering plume out of the nozzle, 5 px below the centre
// along the LEM's axis. Positions are in 1/64 px.
flame_compose:
  LDA ll_slots+S_FCUR+SL_ID
  EOR #1
  STA fl_id
  TAX
  LDA ll_fbuf_lo, X
  STA DP
  LDA ll_fbuf_hi, X
  STA DP+1
  LDA ll_fb_c0, X
  STA T0
  LDA ll_fb_c1, X
  STA T1
  LDA ll_fb_r0, X
  STA H6
  LDA ll_fb_r1, X
  STA H7
  LDA #LL_FL_ROWS
  STA T2
  JSR box_wipe
  LDX fl_id
  LDA #LL_FL_COLS
  STA ll_fb_c0, X
  LDA #LL_FL_ROWS
  STA ll_fb_r0, X
  LDA #0
  STA ll_fb_c1, X
  STA ll_fb_r1, X
  // Direction per pixel step: (-sin, cos) * 64, about 1 px.
  LDX ll_aa
  LDA ll_sin, X
  LSR A
  STA fl_dx
  LDA #64
  SEC
  SBC ll_aa
  TAX
  LDA ll_sin, X
  LSR A
  STA fl_dy
  // Nozzle offset = 5 steps.
  LDA fl_dx
  JSR fl_times5
  LDA ll_mirror
  BNE fl_nxp
  JSR neg_t
fl_nxp:
  LDA T0
  STA fl_nx
  LDA T1
  STA fl_nx+1
  LDA fl_dy
  JSR fl_times5
  LDA T0
  STA fl_ny
  LDA T1
  STA fl_ny+1
  // Buffer origin: nozzle - (12, 2) px, then down to a byte column.
  // T2/T3 = floor(nx / 64).
  LDA ll_sx
  STA T0
  LDA ll_sx+1
  STA T1
  LDA fl_nx
  STA T2
  LDA fl_nx+1
  STA T3
  LDX #6
fl_sh:
  LDA T3
  CMP #0x80
  ROR T3
  ROR T2
  DEX
  BNE fl_sh
  LDA T0
  CLC
  ADC T2
  STA T0
  LDA T1
  ADC T3
  STA T1
  LDA T0
  SEC
  SBC #12
  STA T0
  LDA T1
  SBC #0
  STA T1
  // flame byte column and where the nozzle sits inside the buffer
  LDA T0
  AND #3
  CLC
  ADC #12
  STA H0
  LDA T0
  LSR T1
  ROR A
  LSR T1
  ROR A
  STA ll_slots+S_FNEW+SL_BX
  // nozzle y in whole px -> top = y + ny - 2
  LDA fl_ny+1
  STA T3
  LDA fl_ny
  LDX #6
fl_shy:
  LSR T3
  ROR A
  DEX
  BNE fl_shy
  CLC
  ADC ll_y
  SEC
  SBC #2
  STA ll_slots+S_FNEW+SL_TOP
  // Local nozzle position: (H0 + nx frac, 2 + ny frac) in 1/64 px.
  LDA fl_nx
  AND #63
  STA fl_px
  LDA H0
  LDX #6
  STX T2
  LDX #0
  STX T3
fl_pxs:
  ASL A
  ROL T3
  DEC T2
  BNE fl_pxs
  ORA fl_px
  STA fl_px
  LDA T3
  STA fl_px+1
  LDA fl_ny
  AND #63
  ORA #128
  STA fl_py
  LDA #0
  STA fl_py+1
  // Length 4..10 px, changing every frame.
  JSR rnd8
  AND #3
  STA T0
  JSR rnd8
  AND #3
  CLC
  ADC T0
  ADC #4
  STA fl_len
  LDA #0
  STA fl_k
fl_step:
  // Next point along the axis.
  LDA fl_dx
  LDX ll_mirror
  BNE fl_xr
  LDA fl_px
  SEC
  SBC fl_dx
  STA fl_px
  LDA fl_px+1
  SBC #0
  STA fl_px+1
  JMP fl_ya
fl_xr:
  CLC
  ADC fl_px
  STA fl_px
  LDA fl_px+1
  ADC #0
  STA fl_px+1
fl_ya:
  LDA fl_py
  CLC
  ADC fl_dy
  STA fl_py
  LDA fl_py+1
  ADC #0
  STA fl_py+1
  // Width and colour by distance from the nozzle.
  LDA fl_k
  LDX #3
  LDY #2
  CMP #2
  BCC fl_wide
  LDX #2
  LDY #1
  CMP #4
  BCC fl_wide
  LDY #0
  LDA fl_len
  SEC
  SBC fl_k
  CMP #3
  BCS fl_wide
  LDX #1
fl_wide:
  STX H1
  STY H2
  // Centre, then the pixels either side across the axis; the outer
  // ring of the wide part is yellow.
  LDA #0
  STA H3
  STA H4
  JSR fl_plot
  LDA #1
  STA H7
fl_side:
  LDA H2
  CMP H7
  BCC fl_next
  LDA H3
  CLC
  ADC fl_dy
  STA H3
  LDA H4
  CLC
  ADC fl_dx
  STA H4
  LDA H1
  PHA
  LDA H7
  CMP #2
  BNE fl_inner
  LDA #2
  STA H1
fl_inner:
  JSR fl_plot_pair
  PLA
  STA H1
  INC H7
  BNE fl_side
fl_next:
  INC fl_k
  LDA fl_k
  CMP fl_len
  BEQ fl_done
  JMP fl_step
fl_done:
  LDX fl_id
  LDA #1
  STA ll_slots+S_FNEW+SL_VIS
  LDA ll_fbuf_lo, X
  STA ll_slots+S_FNEW+SL_LO
  LDA ll_fbuf_hi, X
  STA ll_slots+S_FNEW+SL_HI
  LDA ll_fb_c0, X
  STA ll_slots+S_FNEW+SL_C0
  LDA ll_fb_c1, X
  STA ll_slots+S_FNEW+SL_C1
  LDA ll_fb_r0, X
  STA ll_slots+S_FNEW+SL_R0
  LDA ll_fb_r1, X
  STA ll_slots+S_FNEW+SL_R1
  LDA #LL_FL_ROWS
  STA ll_slots+S_FNEW+SL_ROWS
  STX ll_slots+S_FNEW+SL_ID
  LDA ll_fb_c1, X
  CMP ll_fb_c0, X
  BCS fl_any
  // Nothing inked (all clipped): an empty box that is safe to wipe.
  LDA #0
  STA ll_slots+S_FNEW+SL_VIS
  STA ll_fb_c0, X
  STA ll_fb_c1, X
  STA ll_fb_r0, X
  STA ll_fb_r1, X
fl_any:
  RTS

// T0/T1 = A * 5.
fl_times5:
  STA T0
  LDA #0
  STA T1
  LDA T0
  ASL A
  ROL T1
  ASL A
  ROL T1
  CLC
  ADC T0
  STA T0
  LDA T1
  ADC #0
  STA T1
  RTS

// Plot the axis point offset by +(H3,H4) and -(H3,H4) across the axis.
// Across is (cos, sin): x gets +H3 when unmirrored... the perpendicular of
// (-s, c) is (c, s); mirrored, s flips sign, so y gets -H4.
fl_plot_pair:
  LDA H3
  STA H5
  LDA H4
  LDX ll_mirror
  BEQ fl_pp
  EOR #0xff
  CLC
  ADC #1
fl_pp:
  STA H6
  JSR fl_plot_off
  LDA #0
  SEC
  SBC H5
  STA H5
  LDA #0
  SEC
  SBC H6
  STA H6
  JMP fl_plot_off

fl_plot:
  LDA #0
  STA H5
  STA H6
// Plot at axis point + signed (H5, H6)/64 in colour H1.
fl_plot_off:
  LDA H5
  LDX #0
  CMP #0x80
  BCC fl_ox
  DEX
fl_ox:
  CLC
  ADC fl_px
  STA T0
  TXA
  ADC fl_px+1
  STA T1
  LDA H6
  LDX #0
  CMP #0x80
  BCC fl_oy
  DEX
fl_oy:
  CLC
  ADC fl_py
  STA T2
  TXA
  ADC fl_py+1
  STA T3
  // Whole pixels.
  LDX #6
fl_ws:
  LSR T1
  ROR T0
  LSR T3
  ROR T2
  DEX
  BNE fl_ws
  LDA T1
  BNE fl_clip
  LDA T3
  BNE fl_clip
  LDA T0
  CMP #LL_FL_COLS * 4
  BCS fl_clip
  LDA T2
  CMP #LL_FL_ROWS
  BCS fl_clip
  // byte = (x >> 2) * 16 + y
  LDA T0
  LSR A
  LSR A
  TAX
  LDY fl_id
  CMP ll_fb_c0, Y
  BCS fl_bc0
  STA ll_fb_c0, Y
fl_bc0:
  CMP ll_fb_c1, Y
  BCC fl_bc1
  STA ll_fb_c1, Y
fl_bc1:
  LDA T2
  CMP ll_fb_r0, Y
  BCS fl_br0
  STA ll_fb_r0, Y
fl_br0:
  CMP ll_fb_r1, Y
  BCC fl_br1
  STA ll_fb_r1, Y
fl_br1:
  TXA
  ASL A
  ASL A
  ASL A
  ASL A
  ORA T2
  STA T2
  LDA H1
  ASL A
  ASL A
  STA T1
  LDA T0
  AND #3
  ORA T1
  TAX
  LDY T2
  LDA ll_pixmask, X
  ORA (DP), Y
  STA (DP), Y
fl_clip:
  RTS

// ---------------------------------------------------------------------------
// Paint the pending frame: pan the terrain if the camera moved, and swap
// the lander's body and flame. When the lander is down among the terrain
// it is lifted off first so the strips don't cut through it.
// ---------------------------------------------------------------------------
.global scene_paint
scene_paint:
  JSR beam_sync
  LDA ll_pan_pend
  BNE sc_pan
  JMP sc_swap
sc_pan:
  JSR sc_low
  BCS sc_lowpan
  JSR sc_swap
  JMP sc_terrain
sc_lowpan:
  LDX #S_BCUR
  JSR slot_eor
  LDX #S_FCUR
  JSR slot_eor
  JSR sc_terrain
  LDX #S_BNEW
  JSR slot_eor
  LDX #S_FNEW
  JSR slot_eor
  LDX #S_BNEW
  LDY #S_BCUR
  JSR slot_copy
  LDX #S_FNEW
  LDY #S_FCUR
  JMP slot_copy

sc_terrain:
  LDA ll_cam
  SEC
  SBC ll_pan_pend
  LDX #0
  JSR labels_paint
  LDA ll_cam
  STA sb_cam
  LDA ll_pan_pend
  STA sb_dir
  LDA #0
  STA sb_c0
  STA ll_pan_pend
  LDA #LL_VIEW_COLS
  STA sb_c1
  JSR strip_pan
  LDA ll_cam
  LDX #1
  JMP labels_paint

// Erase what changed, draw what replaces it.
sc_swap:
  LDX #S_BCUR
  LDY #S_BNEW
  JSR slot_same
  BEQ sc_flame
  LDX #S_BCUR
  JSR slot_eor
  LDX #S_BNEW
  JSR slot_eor
  LDX #S_BNEW
  LDY #S_BCUR
  JSR slot_copy
sc_flame:
  LDX #S_FCUR
  LDY #S_FNEW
  JSR slot_same
  BEQ sc_out
  LDX #S_FCUR
  JSR slot_eor
  LDX #S_FNEW
  JSR slot_eor
  LDX #S_FNEW
  LDY #S_FCUR
  JMP slot_copy
sc_out:
  RTS

// Carry set when any visible slot reaches the terrain zone.
sc_low:
  LDX #S_BCUR
  JSR sl_bottom
  BCS sl_out
  LDX #S_BNEW
  JSR sl_bottom
  BCS sl_out
  LDX #S_FCUR
  JSR sl_bottom
  BCS sl_out
  LDX #S_FNEW
sl_bottom:
  CLC
  LDA ll_slots+SL_VIS, X
  BEQ sl_out
  LDA ll_slots+SL_TOP, X
  CLC
  ADC ll_slots+SL_R1, X
  BCS sl_out
  CMP ll_zone_top
sl_out:
  RTS

slot_eor:
  LDA ll_slots+SL_VIS, X
  BEQ se_out
  LDY #0
se_cp:
  LDA ll_slots+SL_LO, X
  STA eb_lo, Y
  INX
  INY
  CPY #9
  BNE se_cp
  JMP lem_eor
se_out:
  RTS

// Z set when slots X and Y match (both hidden counts as a match).
slot_same:
  LDA ll_slots+SL_VIS, X
  ORA ll_slots+SL_VIS, Y
  BEQ ss_out
  STY T0
  LDA #SL_SIZE
  STA T1
ss_l:
  LDA ll_slots, X
  LDY T0
  CMP ll_slots, Y
  BNE ss_out
  INX
  INC T0
  DEC T1
  BNE ss_l
ss_out:
  RTS

slot_copy:
  LDA #SL_SIZE
  STA T1
sy_l:
  LDA ll_slots, X
  STA ll_slots, Y
  INX
  INY
  DEC T1
  BNE sy_l
  RTS

// ---------------------------------------------------------------------------
// Pad labels ("x5") under the pads, for camera column A: X = 0 paints
// them out with texture, X = 1 paints them in.
// ---------------------------------------------------------------------------
.global labels_paint
labels_paint:
  STA H0
  STX H1
  LDA #1
  STA gp_bg
  LDA #LL_INK_YELLOW
  STA gp_ink
  LDA #0
  STA H2
lp_pad:
  LDA H2
  CMP ll_npads
  BCS lp_out
  LDA #0
  STA H3
lp_glyph:
  LDX H2
  LDA ll_pad_lc, X
  CLC
  ADC H3
  SEC
  SBC H0
  CMP #LL_VIEW_COLS - 1
  BCS lp_skip
  STA gp_col
  LDA ll_pad_ly, X
  STA gp_y
  LDA #LL_GLYPH_BLANK
  LDY H1
  BEQ lp_set
  LDA #LL_GLYPH_X
  LDY H3
  BEQ lp_set
  LDA ll_pad_m, X
lp_set:
  STA gp_glyph
  JSR glyph_paint
lp_skip:
  LDA H3
  CLC
  ADC #2
  STA H3
  CMP #4
  BNE lp_glyph
  INC H2
  BNE lp_pad
lp_out:
  RTS

// Glyph gp_glyph in gp_ink at (gp_col, gp_y), on black or (gp_bg) on the
// ground texture.
.global glyph_paint
glyph_paint:
  LDA gp_glyph
  ASL A
  ASL A
  ASL A
  TAX
  LDY #0
gl_row:
  LDA #0
  STA T0
  LDA gp_bg
  BEQ gl_bg
  TYA
  CLC
  ADC gp_y
  AND #7
  STX T3
  TAX
  LDA ll_tex, X
  STA T0
  LDX T3
gl_bg:
  LDA k_ll_font, X
  LSR A
  LSR A
  LSR A
  LSR A
  STX T3
  TAX
  LDA ll_nib, X
  STA T1
  LDA gp_ink
  EOR T0
  AND T1
  EOR T0
  STA gp_stage, Y
  LDX T3
  LDA k_ll_font, X
  AND #15
  TAX
  LDA ll_nib, X
  STA T1
  LDA gp_ink
  EOR T0
  AND T1
  EOR T0
  STA gp_stage+8, Y
  LDX T3
  INX
  INY
  CPY #8
  BNE gl_row
  JMP stage_put

// ---------------------------------------------------------------------------
// HUD. hud_step repaints one of altitude, horizontal speed, vertical
// speed and fuel each frame; hud_all paints them all, and the score.
// ---------------------------------------------------------------------------

// hn_val as hn_digits digits from gp_col, row gp_y, in gp_ink.
hud_num:
  LDA #0
  STA gp_bg
  LDA #5
  SEC
  SBC hn_digits
  ASL A
  STA H0
hn_place:
  LDY #0
  LDX H0
hn_sub:
  LDA hn_val
  SEC
  SBC hn_places, X
  STA T0
  LDA hn_val+1
  SBC hn_places+1, X
  BCC hn_digit
  STA hn_val+1
  LDA T0
  STA hn_val
  INY
  CPY #9
  BCC hn_sub
hn_digit:
  STY gp_glyph
  JSR glyph_paint
  LDA gp_col
  CLC
  ADC #2
  STA gp_col
  INC H0
  INC H0
  LDA H0
  CMP #10
  BNE hn_place
  RTS

// hn_val in decimal through OSWRCH, without leading zeros.
.global text_num
text_num:
  LDA #0
  STA H0
  STA H1
tn_place:
  LDY #0
  LDX H0
tn_sub:
  LDA hn_val
  SEC
  SBC hn_places, X
  STA T0
  LDA hn_val+1
  SBC hn_places+1, X
  BCC tn_digit
  STA hn_val+1
  LDA T0
  STA hn_val
  INY
  BNE tn_sub
tn_digit:
  CPX #8
  BEQ tn_put
  TYA
  ORA H1
  BEQ tn_skip
tn_put:
  LDA #1
  STA H1
  TYA
  ORA #0x30
  JSR 0xffee
tn_skip:
  INC H0
  INC H0
  LDA H0
  CMP #10
  BNE tn_place
  RTS

// gp_ink for speed A against limits X (good) and Y (hard).
hud_speed_ink:
  STX T0
  STY T1
  LDX #LL_INK_WHITE
  CMP T0
  BCC hs_ink
  BEQ hs_ink
  LDX #LL_INK_YELLOW
  CMP T1
  BCC hs_ink
  BEQ hs_ink
  LDX #LL_INK_RED
hs_ink:
  STX gp_ink
  RTS

.global hud_step
hud_step:
  // Skip the HUD when the frame is already late (> ~15 ms after vsync).
  LDA UVIA_T2H
  CMP #0x8b
  BCC hud_out
  INC ll_hud_t
  LDA ll_hud_t
  AND #3
  BEQ hud_alt
  CMP #1
  BNE hud_s2
  JMP hud_hspd
hud_s2:
  CMP #2
  BNE hud_s3
  JMP hud_vspd
hud_s3:
  JMP hud_fuel

hud_out:
  RTS

hud_alt:
  LDA ll_alt
  LDX hc_force
  BNE ha_go
  CMP hc_alt
  BEQ hud_out
ha_go:
  STA hc_alt
  STA hn_val
  LDA #0
  STA hn_val+1
  LDA #3
  STA hn_digits
  LDA #LL_HUD_ALT_COL
  STA gp_col
  LDA #8
  STA gp_y
  LDA #LL_INK_WHITE
  STA gp_ink
  JMP hud_num

hud_hspd:
  LDA hc_force
  BNE hh_go
  LDA ll_hs
  CMP hc_hs
  BNE hh_go
  LDA ll_hdir
  CMP hc_hdir
  BEQ hud_out
hh_go:
  LDA ll_hs
  STA hc_hs
  LDA ll_hdir
  STA hc_hdir
  LDA ll_hs
  LDX #LL_HS_GOOD
  LDY #LL_HS_HARD
  JSR hud_speed_ink
  LDA ll_hs
  STA hn_val
  LDA #0
  STA hn_val+1
  LDA #3
  STA hn_digits
  LDA #LL_HUD_HSPD_COL
  STA gp_col
  LDA #8
  STA gp_y
  JSR hud_num
  LDX ll_hdir
  LDA hud_harrows, X
  JMP hud_arrow
hud_out2:
  RTS

hud_vspd:
  LDA hc_force
  BNE hv_go
  LDA ll_vs
  CMP hc_vs
  BNE hv_go
  LDA ll_vdir
  CMP hc_vdir
  BEQ hud_out2
hv_go:
  LDA ll_vs
  STA hc_vs
  LDA ll_vdir
  STA hc_vdir
  LDA ll_vs
  LDX #LL_VS_GOOD
  LDY #LL_VS_HARD
  JSR hud_speed_ink
  LDA ll_vs
  STA hn_val
  LDA #0
  STA hn_val+1
  LDA #3
  STA hn_digits
  LDA #LL_HUD_VSPD_COL
  STA gp_col
  LDA #8
  STA gp_y
  JSR hud_num
  LDX ll_vdir
  LDA hud_varrows, X
hud_arrow:
  STA gp_glyph
  JMP glyph_paint

hud_harrows:
.byte LL_GLYPH_BLANK, LL_GLYPH_RIGHT, LL_GLYPH_LEFT
hud_varrows:
.byte LL_GLYPH_BLANK, LL_GLYPH_DOWN, LL_GLYPH_UP

hud_out3:
  RTS

hud_fuel:
  LDA hc_force
  BNE hf_go
  LDA ll_fuel
  CMP hc_fuel
  BNE hf_go
  LDA ll_fuel+1
  CMP hc_fuel+1
  BEQ hud_out3
hf_go:
  LDA ll_fuel
  STA hc_fuel
  LDA ll_fuel+1
  STA hc_fuel+1
  LDX #LL_INK_WHITE
  LDA ll_fuel+1
  CMP #LL_FUEL_LOW >> 8
  BCC hf_low
  BNE hf_ink
  LDA ll_fuel
  CMP #LL_FUEL_LOW & 255
  BCS hf_ink
hf_low:
  LDX #LL_INK_RED
hf_ink:
  STX gp_ink
  LDA ll_fuel
  STA hn_val
  LDA ll_fuel+1
  STA hn_val+1
  LDA #4
  STA hn_digits
  LDA #LL_HUD_FUEL_COL
  STA gp_col
  LDA #0
  STA gp_y
  JSR hud_num
  // Bar: fuel / 16 pixels, at most 320.
  LDA ll_fuel+1
  STA T1
  LDA ll_fuel
  LDX #4
hf_sh:
  LSR T1
  ROR A
  DEX
  BNE hf_sh
  STA T0
  LDA T1
  BEQ hf_fit
  CMP #2
  BCS hf_cap
  LDA T0
  CMP #64
  BCC hf_fit
hf_cap:
  LDA #64
  STA T0
  LDA #1
  STA T1
hf_fit:
  // T0/T1 = new length. Columns from min(old,new)/4 to max/4.
  LDX gp_ink
  CPX ll_bar_ink
  BEQ hf_same
  STX ll_bar_ink
  LDA #0
  STA bp_c0
  LDA #LL_VIEW_COLS - 1
  STA bp_c1
  JMP hf_put
hf_same:
  LDA T0
  CMP ll_bar_px
  BNE hf_diff
  LDA T1
  CMP ll_bar_px+1
  BNE hf_diff
  RTS
hf_diff:
  LDA ll_bar_px
  STA T2
  LDA ll_bar_px+1
  STA T3
  JSR hf_col
  STA bp_c0
  LDA T0
  STA T2
  LDA T1
  STA T3
  JSR hf_col
  CMP bp_c0
  BCS hf_order
  LDX bp_c0
  STA bp_c0
  TXA
hf_order:
  STA bp_c1
hf_put:
  LDA T0
  STA ll_bar_px
  LDA T1
  STA ll_bar_px+1
  LDA T0
  AND #3
  TAX
  LDA ll_left, X
  AND ll_bar_ink
  STA bp_part
  LDA ll_bar_ink
  STA bp_ink
  JSR hf_full
  STA bp_full
  JMP bar_put

// A = column of pixel T2/T3, at most 79.
hf_col:
  LDA T3
  LSR A
  LDA T2
  ROR A
  LSR A
  CMP #LL_VIEW_COLS
  BCC hc_ok
  LDA #LL_VIEW_COLS - 1
hc_ok:
  RTS

// A = new length / 4 (80 when full).
hf_full:
  LDA T1
  LSR A
  LDA T0
  ROR A
  LSR A
  RTS

.global hud_all
hud_all:
  LDA #0xff
  STA ll_bar_ink
  LDA #1
  STA hc_force
  JSR hud_alt
  JSR hud_hspd
  JSR hud_vspd
  JSR hud_fuel
  LDA #0
  STA hc_force
  // fall through

.global hud_score
hud_score:
  LDA #LL_INK_WHITE
  STA gp_ink
  LDA ll_score
  STA hn_val
  LDA ll_score+1
  STA hn_val+1
  LDA #5
  STA hn_digits
  LDA #LL_HUD_SCORE_COL
  STA gp_col
  LDA #0
  STA gp_y
  JSR hud_num
  LDA #LL_INK_YELLOW
  STA gp_ink
  LDA ll_hi
  STA hn_val
  LDA ll_hi+1
  STA hn_val+1
  LDA #5
  STA hn_digits
  LDA #LL_HUD_HI_COL
  STA gp_col
  JMP hud_num

// ---------------------------------------------------------------------------
// Terrain.
// ---------------------------------------------------------------------------

// Height map and pad bits from the control points: straight lines
// between them, roughened by a pixel here and there off the pads.
.global terrain_fill
terrain_fill:
  LDX #LL_WORLD_W / 8 - 1
  LDA #0
tf_clr:
  STA ll_padbits, X
  DEX
  BPL tf_clr
  LDA #0
  STA H0
tf_seg:
  LDA H0
  CLC
  ADC #1
  CMP ll_ctl_n
  BCC tf_more
  JMP tf_wrap
tf_more:
  // DP = hmap + x0; T0 = dx; T1 = h0; T2 = h1.
  LDA H0
  ASL A
  TAX
  LDA ll_ctl_x, X
  STA H2
  CLC
  ADC #%lo(ll_hmap)
  STA DP
  LDA ll_ctl_x+1, X
  STA H3
  ADC #%hi(ll_hmap)
  STA DP+1
  LDA ll_ctl_x+2, X
  SEC
  SBC H2
  STA tf_cnt
  LDX H0
  LDA ll_ctl_f, X
  STA tf_flat
  LDA ll_ctl_h, X
  STA T1
  LDA ll_ctl_h+1, X
  STA T2
  // slope = |h1 - h0| * 256 / dx
  LDA #0
  STA tf_neg
  LDA T2
  SEC
  SBC T1
  BCS tf_up
  EOR #0xff
  ADC #1
  INC tf_neg
tf_up:
  STA H5
  LDA #0
  STA H4
  // H4/H5 / tf_cnt -> H6/H7 (16 / 8 bit)
  LDA #0
  STA H6
  STA H7
  STA T3
  LDX #16
tf_div:
  ASL H4
  ROL H5
  ROL T3
  BCS tf_dsub
  LDA T3
  CMP tf_cnt
  BCC tf_d0
tf_dsub:
  LDA T3
  SBC tf_cnt
  STA T3
  INC H4
tf_d0:
  DEX
  BNE tf_div
  LDA H4
  STA tf_slope
  LDA H5
  STA tf_slope+1
  // acc = h0 * 256 + 128 in H6/H7
  LDA #128
  STA H6
  LDA T1
  STA H7
  LDY #0
tf_px:
  LDA H7
  LDX tf_flat
  BNE tf_put
  STA T0
  JSR rnd8
  TAX
  AND #3
  BNE tf_smooth
  TXA
  AND #4
  BEQ tf_dn
  INC T0
  INC T0
tf_dn:
  DEC T0
tf_smooth:
  LDA T0
  CMP #LL_TERR_TOP
  BCS tf_lo
  LDA #LL_TERR_TOP
tf_lo:
  CMP #LL_TERR_BOT + 1
  BCC tf_put
  LDA #LL_TERR_BOT
tf_put:
  STA (DP), Y
  LDA tf_flat
  BEQ tf_acc
  // pad bit for x0 + Y
  TYA
  CLC
  ADC H2
  STA T0
  LDA H3
  ADC #0
  STA T1
  LDA T0
  AND #7
  TAX
  LDA tf_bit, X
  STA T3
  LDA T0
  LSR T1
  ROR A
  LSR T1
  ROR A
  LSR T1
  ROR A
  TAX
  LDA ll_padbits, X
  ORA T3
  STA ll_padbits, X
tf_acc:
  LDA tf_neg
  BNE tf_sub
  LDA H6
  CLC
  ADC tf_slope
  STA H6
  LDA H7
  ADC tf_slope+1
  STA H7
  JMP tf_inc
tf_sub:
  LDA H6
  SEC
  SBC tf_slope
  STA H6
  LDA H7
  SBC tf_slope+1
  STA H7
tf_inc:
  INY
  CPY tf_cnt
  BEQ tf_segdone
  JMP tf_px
tf_segdone:
  INC H0
  JMP tf_seg
tf_wrap:
  LDX #3
tf_w:
  LDA ll_hmap, X
  STA ll_hmap + LL_WORLD_W, X
  DEX
  BPL tf_w
  LDA ll_hmap + LL_WORLD_W - 1
  STA ll_hmem
  RTS

tf_bit:
.byte 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80

// Pad bit of world pixel T0/T1 (any value; wraps) -> A nonzero if set.
tb_padbit:
  LDA T1
  AND #3
  STA T1
  LDA T0
  AND #7
  TAX
  LDA tf_bit, X
  STA T2
  LDA T0
  LSR T1
  ROR A
  LSR T1
  ROR A
  LSR T1
  ROR A
  TAX
  LDA ll_padbits, X
  AND T2
  RTS

// Strips from the height map. ll_err = 1 if the pool overflows.
.global terrain_build
terrain_build:
  LDA #0
  STA ll_err
  STA tb_used
  STA tb_used+1
  LDA #255
  STA ll_zone_top
  LDA #0
  STA H0
tb_col:
  // Per pixel p: h, crest top lo, crest bottom hi, kind (0 ground, 1
  // pad, 2 pad end post).
  LDA #0
  STA H1
tb_pix:
  // H2/H3 = world x = 4 * col + p
  LDA H0
  STA H2
  LDA #0
  ASL H2
  ROL A
  ASL H2
  ROL A
  STA H3
  LDA H2
  ORA H1
  STA H2
  LDA H2
  CLC
  ADC #%lo(ll_hmap)
  STA DP
  LDA H3
  ADC #%hi(ll_hmap)
  STA DP+1
  LDY #1
  LDA (DP), Y
  STA T3
  LDY #0
  LDA (DP), Y
  LDX H1
  STA tb_h, X
  STA tb_lo, X
  STA tb_hi, X
  // Left neighbour: DP - 1 (hmem holds the wrap).
  LDA DP
  BNE tb_dl
  DEC DP+1
tb_dl:
  DEC DP
  LDA (DP), Y
  // Reach up to one above a higher neighbour so steep slopes join.
  SEC
  SBC #1
  CMP tb_hi, X
  BCC tb_l1
  STA tb_hi, X
tb_l1:
  LDA T3
  SEC
  SBC #1
  CMP tb_hi, X
  BCC tb_r1
  STA tb_hi, X
tb_r1:
  LDA #0
  STA tb_k, X
  LDA H2
  STA T0
  LDA H3
  STA T1
  JSR tb_padbit
  BEQ tb_pdone
  LDX H1
  INC tb_k, X
  LDA tb_h, X
  CLC
  ADC #1
  CMP tb_hi, X
  BCC tb_p1
  STA tb_hi, X
tb_p1:
  // A post where either neighbour is off the pad.
  LDA H2
  SEC
  SBC #1
  STA T0
  LDA H3
  SBC #0
  STA T1
  JSR tb_padbit
  BEQ tb_post
  LDA H2
  CLC
  ADC #1
  STA T0
  LDA H3
  ADC #0
  STA T1
  JSR tb_padbit
  BNE tb_pdone
tb_post:
  LDX H1
  INC tb_k, X
  LDA tb_h, X
  SEC
  SBC #3
  STA tb_lo, X
tb_pdone:
  INC H1
  LDA H1
  CMP #4
  BEQ tb_span
  JMP tb_pix
tb_span:
  // top = min lo, bottom = max hi
  LDA tb_lo
  LDX #3
tb_mn:
  CMP tb_lo, X
  BCC tb_mn1
  LDA tb_lo, X
tb_mn1:
  DEX
  BNE tb_mn
  STA H4
  LDA tb_hi
  LDX #3
tb_mx:
  CMP tb_hi, X
  BCS tb_mx1
  LDA tb_hi, X
tb_mx1:
  DEX
  BNE tb_mx
  SEC
  SBC H4
  CLC
  ADC #1
  STA H5
  LDX H0
  LDA H4
  STA ts_top, X
  CMP ll_zone_top
  BCS tb_z
  STA ll_zone_top
tb_z:
  LDA H5
  STA ts_len, X
  // room?
  LDA tb_used
  CLC
  ADC H5
  STA T0
  LDA tb_used+1
  ADC #0
  STA T1
  LDA T0
  CMP #LL_STRIP_POOL & 255
  LDA T1
  SBC #LL_STRIP_POOL >> 8
  BCC tb_room
  JMP tb_full
tb_room:
  LDA tb_used
  CLC
  ADC #%lo(ts_pool)
  STA DP
  STA ts_lo, X
  LDA tb_used+1
  ADC #%hi(ts_pool)
  STA DP+1
  STA ts_hi, X
  LDA T0
  STA tb_used
  LDA T1
  STA tb_used+1
  // Rows H4 .. H4 + H5 - 1.
  LDY #0
tb_row:
  TYA
  CLC
  ADC H4
  STA H6
  LDA #0
  STA H7
  LDX #3
tb_rp:
  LDA H6
  CMP tb_lo, X
  BCC tb_rnext
  LDA tb_hi, X
  CMP H6
  BCC tb_rtex
  // In the crest: post red above h, pad yellow, ground white.
  LDA tb_k, X
  BEQ tb_white
  CMP #2
  BNE tb_yellow
  LDA H6
  CMP tb_h, X
  BCS tb_yellow
  LDA #1
  BNE tb_ink
tb_white:
  LDA #3
  BNE tb_ink
tb_yellow:
  LDA #2
tb_ink:
  ASL A
  ASL A
  STA T0
  TXA
  ORA T0
  STX T1
  TAX
  LDA ll_pixmask, X
  LDX T1
  ORA H7
  STA H7
  JMP tb_rnext
tb_rtex:
  LDA H6
  AND #7
  STX T1
  TAX
  LDA ll_tex, X
  LDX T1
  AND tb_pmask, X
  ORA H7
  STA H7
tb_rnext:
  DEX
  BPL tb_rp
  LDA H7
  STA (DP), Y
  INY
  CPY H5
  BNE tb_row
  INC H0
  BEQ tb_same
  JMP tb_col
tb_full:
  LDA #1
  STA ll_err
  RTS
// Flag strips equal to their left neighbour.
tb_same:
  LDX #0
ts_l:
  TXA
  TAY
  DEY
  LDA ts_top, X
  CMP ts_top, Y
  BNE ts_no
  LDA ts_len, X
  EOR ts_len, Y
  AND #0x7f
  BNE ts_no
  LDA ts_len, X
  AND #0x7f
  STA H5
  LDA ts_lo, X
  STA DP
  LDA ts_hi, X
  STA DP+1
  LDA ts_lo, Y
  STA T0
  LDA ts_hi, Y
  STA T1
  STX H0
  LDY #0
ts_cmp:
  LDA (DP), Y
  CMP (T0), Y
  BNE ts_neq
  INY
  CPY H5
  BNE ts_cmp
  LDX H0
  LDA ts_len, X
  ORA #0x80
  STA ts_len, X
  JMP ts_no
ts_neq:
  LDX H0
ts_no:
  INX
  BNE ts_l
  RTS

tb_pmask:
.byte 0x88, 0x44, 0x22, 0x11

// Paint the whole view at ll_cam: terrain, then pad labels.
.global terrain_draw
terrain_draw:
  LDA ll_cam
  STA sb_cam
  LDA #0
  STA sb_c0
  LDA #LL_VIEW_COLS
  STA sb_c1
  JSR strip_full
  LDA ll_cam
  LDX #1
  JMP labels_paint

// ---------------------------------------------------------------------------
// Stars (ORed, so a repaint is harmless) and debris (EORed).
// ---------------------------------------------------------------------------

// Stars from a fixed seed in the sky above the terrain.
.global stars_draw
stars_draw:
  LDA rnd_seed
  PHA
  LDA rnd_seed+1
  PHA
  LDA #0x5a
  STA rnd_seed
  LDA #0x3c
  STA rnd_seed+1
  LDX #0
sd_l:
  STX H0
  JSR rnd8
  STA T0
  JSR rnd8
  AND #63
  CLC
  ADC T0
  LDX H0
  STA pb_xl, X
  LDA #0
  ADC #0
  STA pb_xh, X
  // rows LL_PLAY_Y + 4 .. zone top - 12
  LDA ll_zone_top
  SEC
  SBC #LL_PLAY_Y + 16
  STA T1
sd_y:
  JSR rnd8
  CMP T1
  BCS sd_y
  CLC
  ADC #LL_PLAY_Y + 4
  LDX H0
  STA pb_y, X
  JSR rnd8
  AND #7
  TAY
  LDA sd_colours, Y
  STA pb_c, X
  INX
  CPX #LL_STARS
  BNE sd_l
  STX pb_n
  PLA
  STA rnd_seed+1
  PLA
  STA rnd_seed
  LDA #0x11
  STA pb_op
  JSR pix_batch
  LDA #0x51
  STA pb_op
  RTS

sd_colours:
.byte 3, 3, 3, 3, 3, 1, 2, 3

// Debris from the lander at (ll_sx, ll_y).
.global debris_start
debris_start:
  LDX #0
ds_l:
  STX H0
  JSR rnd8
  AND #15
  CLC
  ADC ll_sx
  SEC
  SBC #8
  STA pb_xl, X
  LDA ll_sx+1
  SBC #0
  STA pb_xh, X
  JSR rnd8
  AND #15
  CLC
  ADC ll_y
  SEC
  SBC #8
  LDX H0
  STA pb_y, X
  LDA #0
  STA dv_xf, X
  STA dv_yf, X
  STA dv_rest, X
  // vx -1.5..1.5, vy -2.5..-0.5 px a frame (8.8)
  JSR rnd8
  LDX H0
  STA dv_vxl, X
  ASL A
  LDA #0
  BCC ds_vxp
  LDA #0xff
ds_vxp:
  STA dv_vxh, X
  LDA dv_vxl, X
  ASL A
  ROL dv_vxh, X
  STA dv_vxl, X
  JSR rnd8
  LDX H0
  EOR #0xff
  STA dv_vyl, X
  LDA #0xfe
  STA dv_vyh, X
  JSR rnd8
  AND #3
  BNE ds_c
  LDA #3
ds_c:
  LDX H0
  STA pb_c, X
  INX
  CPX #LL_DEBRIS
  BNE ds_l
  STX pb_n
  JMP pix_batch

// Erase, fall, settle on the ground, draw.
.global debris_step
debris_step:
  JSR pix_batch
  LDX #0
dst_l:
  LDA pb_c, X
  BEQ dst_next
  LDA dv_rest, X
  BNE dst_next
  LDA dv_vyl, X
  CLC
  ADC #12
  STA dv_vyl, X
  BCC dst_g
  INC dv_vyh, X
dst_g:
  LDA dv_xf, X
  CLC
  ADC dv_vxl, X
  STA dv_xf, X
  LDA pb_xl, X
  ADC dv_vxh, X
  STA pb_xl, X
  LDA dv_vxh, X
  AND #0x80
  BEQ dst_xp
  LDA #0xff
dst_xp:
  ADC pb_xh, X
  STA pb_xh, X
  BMI dst_kill
  CMP #1
  BCC dst_xin
  BNE dst_kill
  LDA pb_xl, X
  CMP #64
  BCS dst_kill
dst_xin:
  LDA dv_yf, X
  CLC
  ADC dv_vyl, X
  STA dv_yf, X
  LDA pb_y, X
  ADC dv_vyh, X
  STA pb_y, X
  CMP #LL_PLAY_Y + 2
  BCC dst_kill
  JSR dst_ground
  JMP dst_next
dst_kill:
  LDA #0
  STA pb_c, X
dst_next:
  INX
  CPX pb_n
  BNE dst_l
  JMP pix_batch

// Stop the piece of debris X on the ground under it.
dst_ground:
  STX H0
  LDA ll_cam
  STA T0
  LDA #0
  ASL T0
  ROL A
  ASL T0
  ROL A
  STA T1
  LDA T0
  CLC
  ADC pb_xl, X
  STA T0
  LDA T1
  ADC pb_xh, X
  AND #3
  STA T1
  LDA T0
  CLC
  ADC #%lo(ll_hmap)
  STA DP
  LDA T1
  ADC #%hi(ll_hmap)
  STA DP+1
  LDY #0
  LDA (DP), Y
  SEC
  SBC #1
  CMP pb_y, X
  BCS dg_out
  STA pb_y, X
  LDA #1
  STA dv_rest, X
dg_out:
  LDX H0
  RTS

// Take the debris off the screen.
.global debris_clear
debris_clear:
  JSR pix_batch
  LDA #0
  STA pb_n
  RTS

// The Earth, low in the black sky.
.global earth_draw
earth_draw:
  LDX #0
ed_l:
  STX H0
  TXA
  CLC
  ADC #60
  STA fx_col
  LDA #40
  STA fx_y
  LDA #16
  STA fx_len
  LDA H0
  ASL A
  ASL A
  ASL A
  ASL A
  CLC
  ADC #%lo(k_ll_earth)
  STA fx_src
  LDA #%hi(k_ll_earth)
  ADC #0
  STA fx_src+1
  JSR fx_strip
  LDX H0
  INX
  CPX #4
  BNE ed_l
  RTS

// ---------------------------------------------------------------------------
// Levels: five pads, one in each fifth of the world, the narrow ones on
// mesas or down canyons, joined by rough ground. ll_amp sets how rough.
// ---------------------------------------------------------------------------

lm_padw:
.byte 0, 52, 40, 34, 28, 24
lm_base_lo:
.byte 0, 204, 152, 100, 48
lm_base_hi:
.byte 0, 0, 1, 2, 3

// A = floor(rnd8 * A / 256), so 0 .. A - 1.
rnd_n:
  STA T0
  JSR rnd8
  STA T1
  LDA #0
  LDX #8
rn_l:
  LSR T1
  BCC rn_s
  CLC
  ADC T0
rn_s:
  ROR A
  ROR T2
  DEX
  BNE rn_l
  RTS

// H4/H5 = T0 * T1.
mul8:
  LDA #0
  LDX #8
m8_l:
  LSR T1
  BCC m8_s
  CLC
  ADC T0
m8_s:
  ROR A
  ROR H4
  DEX
  BNE m8_l
  STA H5
  RTS

// H4/H5 /= T2 (remainder in T3).
div16:
  LDA #0
  STA T3
  LDX #16
dv_l:
  ASL H4
  ROL H5
  ROL T3
  BCS dv_s
  LDA T3
  CMP T2
  BCC dv_n
dv_s:
  LDA T3
  SBC T2
  STA T3
  INC H4
dv_n:
  DEX
  BNE dv_l
  RTS

// A = signed T0/T1 clamped to the terrain's rows.
lm_clamp:
  LDA T1
  BMI lc_lo
  BNE lc_hi
  LDA T0
  CMP #LL_TERR_TOP + 4
  BCC lc_lo
  CMP #LL_TERR_BOT + 1
  BCS lc_hi
  RTS
lc_lo:
  LDA #LL_TERR_TOP + 4
  RTS
lc_hi:
  LDA #LL_TERR_BOT
  RTS

lm_point:
  LDX lm_npts
  CPX #LL_CTL_MAX
  BCS lp_full
  LDA lm_pth
  STA ll_ctl_h, X
  LDA lm_ptf
  STA ll_ctl_f, X
  TXA
  ASL A
  TAX
  LDA lm_ptx
  STA ll_ctl_x, X
  LDA lm_ptx+1
  STA ll_ctl_x+1, X
  INC lm_npts
lp_full:
  RTS

// Points from (lm_x, lm_lasth) towards (rg_x1, rg_h1), rg_x1 left out:
// each step drifts its share of the way there plus a random jolt, at
// most two pixels of rise a pixel.
lm_rough:
  LDA rg_x1
  SEC
  SBC lm_x
  STA rg_left
  LDA rg_x1+1
  SBC lm_x+1
  STA rg_left+1
  BMI rg_done
  BNE rg_go
  LDA rg_left
  CMP #29
  BCC rg_done
rg_go:
  LDA lm_npts
  CMP #LL_CTL_MAX - 8
  BCC rg_room
rg_done:
  RTS
rg_room:
  LDA #16
  JSR rnd_n
  CLC
  ADC #8
  STA rg_step
  ASL A
  STA rg_lim
  LDA lm_x
  CLC
  ADC rg_step
  STA lm_x
  BCC rg_xnc
  INC lm_x+1
rg_xnc:
  LDA rg_left+1
  BEQ rg_div
  LDA #255
  STA rg_left
rg_div:
  // pull = |h1 - h| * step / left, signed
  LDA #0
  STA rg_neg
  LDA rg_h1
  SEC
  SBC lm_lasth
  BCS rg_up
  EOR #0xff
  ADC #1
  INC rg_neg
rg_up:
  STA T0
  LDA rg_step
  STA T1
  JSR mul8
  LDA rg_left
  STA T2
  JSR div16
  // T0/T1 = signed pull + jolt
  LDA H4
  STA T0
  LDA #0
  STA T1
  LDA rg_neg
  BEQ rg_pos
  JSR neg_t
rg_pos:
  LDA T0
  PHA
  LDA T1
  PHA
  LDA ll_amp
  ASL A
  CLC
  ADC #1
  JSR rnd_n
  SEC
  SBC ll_amp
  STA T2
  PLA
  STA T1
  PLA
  CLC
  ADC T2
  STA T0
  LDA T2
  AND #0x80
  BEQ rg_jp
  LDA #0xff
rg_jp:
  ADC T1
  STA T1
  // clamp to +- rg_lim
  BMI rg_dneg
  BNE rg_chi
  LDA T0
  CMP rg_lim
  BCC rg_dok
  BEQ rg_dok
rg_chi:
  LDA rg_lim
  STA T0
  LDA #0
  STA T1
  BEQ rg_dok
rg_dneg:
  LDA #0
  SEC
  SBC T0
  STA T2
  LDA #0
  SBC T1
  BNE rg_clo
  LDA T2
  CMP rg_lim
  BCC rg_dok
  BEQ rg_dok
rg_clo:
  LDA #0
  SEC
  SBC rg_lim
  STA T0
  LDA #0xff
  STA T1
rg_dok:
  LDA T0
  CLC
  ADC lm_lasth
  STA T0
  LDA T1
  ADC #0
  STA T1
  JSR lm_clamp
  STA lm_lasth
  STA lm_pth
  LDA lm_x
  STA lm_ptx
  LDA lm_x+1
  STA lm_ptx+1
  LDA #0
  STA lm_ptf
  JSR lm_point
  JMP lm_rough

// Ground under a mesa, over a canyon, or near a plain pad.
lt_below:
  LDA #30
  JSR rnd_n
  CLC
  ADC #45
  CLC
  ADC lm_py
  STA T0
  LDA #0
  ROL A
  STA T1
  JMP lm_clamp
lt_above:
  LDA #30
  JSR rnd_n
  CLC
  ADC #45
  STA T2
  LDA lm_py
  SEC
  SBC T2
  STA T0
  LDA #0
  SBC #0
  STA T1
  JMP lm_clamp
lt_near:
  LDA #16
  JSR rnd_n
  CLC
  ADC lm_py
  SEC
  SBC #8
  STA T0
  LDA #0
  STA T1
  JMP lm_clamp

// A new landscape (height map, strips, pads) from rnd_seed and ll_amp.
.global level_make
level_make:
  JSR level_try
  LDA ll_err
  BEQ lm_made
  LSR ll_amp
  JMP level_make
lm_made:
  RTS

level_try:
  LDX #LL_PADS - 1
lt_o:
  TXA
  CLC
  ADC #1
  STA lm_order, X
  DEX
  BPL lt_o
  LDA #LL_PADS - 1
  STA lm_i
lt_sh:
  LDA lm_i
  CLC
  ADC #1
  JSR rnd_n
  TAY
  LDX lm_i
  LDA lm_order, X
  PHA
  LDA lm_order, Y
  STA lm_order, X
  PLA
  STA lm_order, Y
  DEC lm_i
  BNE lt_sh
  LDA #50
  JSR rnd_n
  CLC
  ADC #165
  STA lm_starth
  STA lm_lasth
  STA lm_pth
  LDA #0
  STA lm_npts
  STA lm_x
  STA lm_x+1
  STA lm_ptx
  STA lm_ptx+1
  STA lm_ptf
  JSR lm_point
  LDA #0
  STA lm_i
lt_pad:
  LDX lm_i
  LDA lm_order, X
  STA lm_m
  TAY
  LDA lm_padw, Y
  STA lm_w
  LDA #144
  SEC
  SBC lm_w
  JSR rnd_n
  CLC
  ADC #30
  LDX lm_i
  CLC
  ADC lm_base_lo, X
  STA lm_px
  LDA lm_base_hi, X
  ADC #0
  STA lm_px+1
  LDA #0
  STA lm_kind
  LDA lm_m
  CMP #3
  BCC lt_kind
  CLC
  ADC lm_i
  AND #1
  CLC
  ADC #1
  STA lm_kind
lt_kind:
  LDA lm_kind
  BEQ lt_plain
  CMP #1
  BEQ lt_canyon
  LDA #30
  JSR rnd_n
  CLC
  ADC #LL_TERR_TOP + 14
  STA lm_py
  JSR lt_below
  STA lm_inh
  JSR lt_below
  STA lm_outh
  JMP lt_build
lt_canyon:
  LDA #34
  JSR rnd_n
  CLC
  ADC #200
  STA lm_py
  JSR lt_above
  STA lm_inh
  JSR lt_above
  STA lm_outh
  JMP lt_build
lt_plain:
  LDA #60
  JSR rnd_n
  CLC
  ADC #155
  STA lm_py
  JSR lt_near
  STA lm_inh
  JSR lt_near
  STA lm_outh
lt_build:
  LDA lm_px
  SEC
  SBC #14
  STA rg_x1
  LDA lm_px+1
  SBC #0
  STA rg_x1+1
  LDA lm_inh
  STA rg_h1
  JSR lm_rough
  LDA rg_x1
  STA lm_ptx
  LDA rg_x1+1
  STA lm_ptx+1
  LDA lm_inh
  STA lm_pth
  LDA #0
  STA lm_ptf
  JSR lm_point
  LDA lm_px
  STA lm_ptx
  LDA lm_px+1
  STA lm_ptx+1
  LDA lm_py
  STA lm_pth
  LDA #1
  STA lm_ptf
  JSR lm_point
  LDA lm_px
  CLC
  ADC lm_w
  STA lm_ptx
  LDA lm_px+1
  ADC #0
  STA lm_ptx+1
  LDA #0
  STA lm_ptf
  JSR lm_point
  LDA lm_ptx
  CLC
  ADC #14
  STA lm_x
  STA lm_ptx
  LDA lm_ptx+1
  ADC #0
  STA lm_x+1
  STA lm_ptx+1
  LDA lm_outh
  STA lm_pth
  STA lm_lasth
  JSR lm_point
  LDX lm_i
  LDA lm_px
  STA ll_pad_xl, X
  LDA lm_px+1
  STA ll_pad_xh, X
  LDA lm_w
  STA ll_pad_w, X
  LDA lm_m
  STA ll_pad_m, X
  LDA lm_py
  STA ll_pad_y, X
  CLC
  ADC #4
  STA ll_pad_ly, X
  LDA lm_w
  LSR A
  CLC
  ADC lm_px
  STA T0
  LDA lm_px+1
  ADC #0
  LSR A
  ROR T0
  LSR A
  ROR T0
  LDA T0
  SEC
  SBC #2
  STA ll_pad_lc, X
  INC lm_i
  LDA lm_i
  CMP #LL_PADS
  BEQ lt_end
  JMP lt_pad
lt_end:
  LDA #0
  STA rg_x1
  LDA #LL_WORLD_W >> 8
  STA rg_x1+1
  LDA lm_starth
  STA rg_h1
  JSR lm_rough
  LDA #0
  STA lm_ptx
  STA lm_ptf
  LDA #LL_WORLD_W >> 8
  STA lm_ptx+1
  LDA lm_starth
  STA lm_pth
  JSR lm_point
  LDA #LL_PADS
  STA ll_npads
  LDA lm_npts
  STA ll_ctl_n
  JSR terrain_fill
  JMP terrain_build

// ---------------------------------------------------------------------------
// Touchdown: which pad both feet are on, and how well it went.
// ---------------------------------------------------------------------------

te_lim:
.byte LL_VS_PERFECT, LL_VS_GOOD, LL_VS_HARD
.byte LL_HS_PERFECT, LL_HS_GOOD, LL_HS_HARD
.byte LL_TILT_PERFECT, LL_TILT_GOOD, LL_TILT_HARD

.global touch_eval
touch_eval:
  LDA #0
  STA ll_land_pad
  STA ll_land_rate
  STA ll_land_why
  LDX #0
te_pad:
  // feet span x - FOOT .. x + FOOT inside the posts at either end
  LDA ll_x
  SEC
  SBC #LL_FOOT + 1
  STA T0
  LDA ll_x+1
  SBC #0
  STA T1
  LDA T0
  SEC
  SBC ll_pad_xl, X
  STA T0
  LDA T1
  SBC ll_pad_xh, X
  AND #3
  BNE te_next
  LDA ll_pad_w, X
  SEC
  SBC #2 * LL_FOOT + 3
  CMP T0
  BCC te_next
  LDA ll_y
  CLC
  ADC #11
  CMP ll_pad_y, X
  BCC te_next
  LDA ll_pad_m, X
  STA ll_land_mult
  INX
  STX ll_land_pad
  JMP te_rate
te_next:
  INX
  CPX ll_npads
  BNE te_pad
  RTS
te_rate:
  LDA #3
  STA ll_land_rate
  LDA ll_vs
  LDX #0
  JSR te_class
  LDA ll_hs
  LDX #3
  JSR te_class
  LDA ll_aa
  LDX #6
  JSR te_class
  LDA ll_land_rate
  BNE te_out
  LDX #1
  LDA ll_aa
  CMP #LL_TILT_HARD + 1
  BCC te_why
  INX
te_why:
  STX ll_land_why
te_out:
  RTS

// ll_land_rate = min(ll_land_rate, class of A against te_lim + X).
te_class:
  LDY #3
tc_l:
  CMP te_lim, X
  BCC tc_got
  BEQ tc_got
  INX
  DEY
  BNE tc_l
tc_got:
  CPY ll_land_rate
  BCS tc_keep
  STY ll_land_rate
tc_keep:
  RTS

// The lander at the top of the view, drifting in from the left (or from
// the right with ll_spawn_left), upright, the keys not yet live.
.global lander_place
lander_place:
  LDA ll_cam
  STA T0
  LDA #0
  ASL T0
  ROL A
  ASL T0
  ROL A
  STA T1
  LDA #104
  LDX ll_spawn_left
  BEQ lpl_x
  LDA #216
lpl_x:
  CLC
  ADC T0
  STA ll_x
  LDA T1
  ADC #0
  AND #3
  STA ll_x+1
  LDA #0
  STA ll_xf
  STA ll_xf+1
  STA ll_yf
  STA ll_yf+1
  STA ll_vx
  STA ll_vy
  STA ll_vy+1
  STA ll_vy+2
  STA ll_thrust
  STA ll_touch
  STA ll_ctrl
  STA ll_pan
  STA ll_rot_t
  LDA #0x80
  STA ll_vx+1
  LDA #0
  LDX ll_spawn_left
  BEQ lpl_v
  LDA #0xff
lpl_v:
  STA ll_vx+2
  LDA #44
  STA ll_y
  LDA #128
  STA ll_ab
  LDA #1
  STA ll_show
  JSR cam_rel
  JMP lander_compose

// Title-screen demo: sway the lander between +-32 units of tilt,
// bob it over four rows and blip the flame, then recompose.
.global title_step
title_step:
  INC tt_t
  BNE tt_go
  INC tt_t+1
tt_go:
  LDA tt_t+1
  LSR A
  LDA tt_t
  ROR A
  TAX
  AND #0x7f
  CPX #0x80
  BCC tt_up
  EOR #0x7f
tt_up:
  LSR A
  CLC
  ADC #96
  STA ll_ab
  LDA tt_t
  AND #0x60
  BEQ tt_fl
  LDA #1
tt_fl:
  STA ll_thrust
  LDA tt_t
  LSR A
  LSR A
  LSR A
  LSR A
  LSR A
  AND #3
  CLC
  ADC #122
  STA ll_y
  JMP lander_compose
