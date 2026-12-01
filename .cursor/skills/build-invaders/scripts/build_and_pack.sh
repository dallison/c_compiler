#!/usr/bin/env bash
# Build BBC Master games and pack ~/bbc_micro/games.ssd.
set -euo pipefail

ROOT="${ROOT:-$(cd "$(dirname "$0")/../../../.." && pwd)}"
SUP="$ROOT/6502 support"
WORK="$ROOT/games/build"
DAVECC="${DAVECC:-$ROOT/bazel-bin/davecc}"
SSD="${SSD:-$HOME/bbc_micro/games.ssd}"
ADL="${ADL:-$HOME/bbc_micro/games.adl}"
# Lunar does not fit on games.adl (ADFS-L is full) and is too big for the DFS
# relocation stub, so it gets its own ADFS disc, loaded straight at &E00.
ADL2="${ADL2:-$HOME/bbc_micro/games2.adl}"
TARGET=6502-acorn-bbc-davecc

if [[ ! -x "$DAVECC" ]]; then
  echo "missing davecc at $DAVECC — run: cd \"$ROOT\" && bazel build //:davecc" >&2
  exit 1
fi

mkdir -p "$WORK"
export DAVECC_LIB_DIR="${DAVECC_LIB_DIR:-$ROOT/bazel-bin/libc}"
export DAVECC_INCLUDE_DIR="${DAVECC_INCLUDE_DIR:-$ROOT/libc/include}"

asm() {
  "$DAVECC" -target "$TARGET" -c "$1" -o "$2"
}

asm "$SUP/bbc_vdu.s" "$WORK/bbc_vdu.o"
asm "$SUP/screen1.s" "$WORK/screen1.o"
asm "$SUP/push.s" "$WORK/push.o"
asm "$ROOT/games/sprites.s" "$WORK/sprites.o"
asm "$ROOT/games/invaders_fx.s" "$WORK/invaders_fx.o"
asm "$ROOT/games/snake_fx.s" "$WORK/snake_fx.o"
asm "$ROOT/games/asteroids_fx.s" "$WORK/asteroids_fx.o"
asm "$ROOT/games/galaxians_fx.s" "$WORK/galaxians_fx.o"
asm "$ROOT/games/galaga_fx.s" "$WORK/galaga_fx.o"
asm "$ROOT/games/centipede_fx.s" "$WORK/centipede_fx.o"
asm "$ROOT/games/pacman_fx.s" "$WORK/pacman_fx.o"
asm "$ROOT/games/defender_fx.s" "$WORK/defender_fx.o"
asm "$ROOT/games/lunar_fx.s" "$WORK/lunar_fx.o"

build_game() {
  local src="$1" fx="$2" out="$3"
  "$DAVECC" -target "$TARGET" -std=c++20 -fno-exceptions -Os \
    -ffunction-sections -Wl,--gc-sections \
    -Wl,-T -Wl,"$SUP/bbc_mode2_e00.ld" \
    "$ROOT/games/$src" \
    "$WORK/bbc_vdu.o" "$WORK/screen1.o" "$WORK/sprites.o" "$WORK/$fx" \
    "$WORK/push.o" \
    -o "$WORK/$out"
}

build_game invaders.cc invaders_fx.o invaders.elf
build_game snake.cc snake_fx.o snake.elf
build_game asteroids.cc asteroids_fx.o asteroids.elf
build_game galaxians.cc galaxians_fx.o galaxians.elf
build_game galaga.cc galaga_fx.o galaga.elf
build_game centipede.cc centipede_fx.o centipede.elf
build_game pacman.cc pacman_fx.o pacman.elf
build_game defender.cc defender_fx.o defender.elf
build_game lunar.cc lunar_fx.o lunar.elf

check_elf() {
  local elf="$1" name="$2"
  python3 - <<PY
import sys
sys.path.insert(0, r"$SUP")
from elf2ssd import read_elf
_, load, img = read_elf(r"$elf")
end = load + len(img)
room = 0x7C00 - end
print(f"$name load=0x{load:x} end=0x{end:x} room_7c00={room}")
if load != 0xE00:
    raise SystemExit("expected load address 0xE00 (bbc_mode2_e00.ld)")
if end > 0x7C00:
    raise SystemExit("$name overlaps soft stack at &7C00")
if room < 512:
    print(f"warning: $name only {room} bytes under &7C00", file=sys.stderr)
PY
}

check_elf "$WORK/invaders.elf" INVADER
check_elf "$WORK/snake.elf" SNAKE
check_elf "$WORK/asteroids.elf" ASTERO
check_elf "$WORK/galaxians.elf" GALAX
check_elf "$WORK/galaga.elf" GALAGA
check_elf "$WORK/centipede.elf" CENTI
check_elf "$WORK/pacman.elf" PACMAN
check_elf "$WORK/defender.elf" DEFEND
check_elf "$WORK/lunar.elf" LUNAR

# Blitter/sprite symbols that survived --gc-sections must stay below &3000
# (readable while the shadow screen is mapped). Unused per-sprite sections
# are dropped, so do not require every sprites.o symbol to appear.
if command -v nm >/dev/null 2>&1; then
  for elf in invaders snake asteroids galaxians galaga centipede pacman defender; do
    case $elf in
      invaders) objs=("$WORK/screen1.o" "$WORK/sprites.o" "$WORK/invaders_fx.o") ;;
      snake) objs=("$WORK/screen1.o" "$WORK/sprites.o" "$WORK/snake_fx.o") ;;
      asteroids) objs=("$WORK/screen1.o" "$WORK/sprites.o" "$WORK/asteroids_fx.o") ;;
      galaxians) objs=("$WORK/screen1.o" "$WORK/sprites.o" "$WORK/galaxians_fx.o") ;;
      galaga) objs=("$WORK/screen1.o" "$WORK/sprites.o" "$WORK/galaga_fx.o") ;;
      centipede) objs=("$WORK/screen1.o" "$WORK/sprites.o" "$WORK/centipede_fx.o") ;;
      pacman) objs=("$WORK/screen1.o" "$WORK/sprites.o" "$WORK/pacman_fx.o") ;;
      defender) objs=("$WORK/screen1.o" "$WORK/sprites.o" "$WORK/defender_fx.o") ;;
    esac
    nm "${objs[@]}" |
      awk 'NF == 3 && $2 ~ /[TDB]/ {print $3}' | sort -u >"$WORK/low_syms_$elf.txt"
    nm "$WORK/$elf.elf" | python3 -c '
import sys
want = set(open(sys.argv[1]).read().split())
found = {}
for line in sys.stdin:
    parts = line.split()
    if len(parts) == 3 and parts[2] in want:
        found[parts[2]] = int(parts[0], 16)
if not found:
    print(sys.argv[2] + " has no low blitter/sprite symbols", file=sys.stderr)
    sys.exit(1)
high = max(found, key=found.get)
print(f"{sys.argv[2]} highest low symbol {high}=0x{found[high]:x} ({len(found)} kept)")
over = sorted(n for n, a in found.items() if a >= 0x3000)
if over:
    print(sys.argv[2] + " at or above &3000: " + " ".join(over), file=sys.stderr)
    sys.exit(1)
' "$WORK/low_syms_$elf.txt" "$elf"
  done
fi

# Lunar keeps its blitter in the first part of lunar_fx.s; everything it reads
# while the shadow screen is mapped must sit below &3000 too.
if command -v nm >/dev/null 2>&1; then
  nm "$WORK/lunar.elf" | python3 -c '
import sys
low = ["ll_tex", "ts_pool", "pb_n", "pix_batch", "k_ll_earth", "ll_low_end"]
found = {}
for line in sys.stdin:
    parts = line.split()
    if len(parts) == 3 and parts[2] in low:
        found[parts[2]] = int(parts[0], 16)
missing = [n for n in low if n not in found]
if missing:
    print("lunar low symbols missing: " + " ".join(missing), file=sys.stderr)
    sys.exit(1)
high = max(found, key=found.get)
print(f"lunar highest low symbol {high}=0x{found[high]:x}")
over = sorted(n for n, a in found.items() if a >= 0x3000)
if over:
    print("lunar at or above &3000: " + " ".join(over), file=sys.stderr)
    sys.exit(1)
'
fi

python3 "$SUP/elf2ssd.py" "$SSD" \
  "SNAKE=$WORK/snake.elf" "INVADER=$WORK/invaders.elf" \
  "ASTERO=$WORK/asteroids.elf" "GALAX=$WORK/galaxians.elf" \
  "GALAGA=$WORK/galaga.elf" \
  "CENTI=$WORK/centipede.elf" "PACMAN=$WORK/pacman.elf" \
  "DEFEND=$WORK/defender.elf"

# DFS *RUN loads the reloc wrapper at PAGE (&1F00). Mode-7 HIMEM is &7C00;
# past that MOS returns "Bad program" before the reloc stub can run.

python3 - <<PY
# Confirm catalog entries fit under mode-7 HIMEM (&7C00).
ssd = open(r"$SSD", "rb").read()
himem = 0x7C00
nfiles = ssd[0x105] // 8
bad = []
for i in range(nfiles):
    raw = ssd[8 + i * 8 : 16 + i * 8]
    name = raw[:7].decode("ascii", "replace").rstrip()
    if name.startswith("!"):
        continue
    meta = ssd[0x108 + i * 8 : 0x110 + i * 8]
    # BeebWiki DFS byte14: load high in bits 2-3, length high in bits 4-5,
    # start sector high in bits 0-1, exec high in bits 6-7.
    load = meta[0] | (meta[1] << 8) | ((meta[6] & 0x0C) << 14)
    length = meta[4] | (meta[5] << 8) | ((meta[6] & 0x30) << 12)
    start = meta[7] | ((meta[6] & 0x03) << 8)
    end = load + length
    print(
        f"{name} DFS load={load:#x} len={length} end={end:#x} "
        f"start_sec={start} room_7c00={himem - end}"
    )
    if end > himem:
        bad.append(name)
if bad:
    raise SystemExit("DFS image past HIMEM &7C00 (Bad program): " + ", ".join(bad))
PY

echo "packed $SSD"
echo "On the emulator (DFS): *CAT then *RUN INVADER / SNAKE / ASTERO / GALAX / GALAGA / CENTI / PACMAN / DEFEND."
echo "(LUNAR is too big for the DFS reloc stub; it is on games2.adl only.)"

# Double-sided 80-track ADFS-L (.adl): binaries in $, sources under $.Source.
# Needs beebtools (pip install --user beebtools).
python3 "$SUP/elf2adl.py" "$ADL" \
  "SNAKE=$WORK/snake.elf" "INVADER=$WORK/invaders.elf" \
  "ASTERO=$WORK/asteroids.elf" "GALAX=$WORK/galaxians.elf" \
  "GALAGA=$WORK/galaga.elf" \
  "CENTI=$WORK/centipede.elf" "PACMAN=$WORK/pacman.elf" \
  "DEFEND=$WORK/defender.elf" \
  --source-root "$ROOT/games" \
  --title "DAVECC"

echo "packed $ADL"
echo "On the emulator (ADFS): *ADFS then *CAT; *RUN INVADER / ... ; *DIR Source"

# Second ADFS-L disc: Lunar Lander (binary + sources + shared sprite sources).
python3 "$SUP/elf2adl.py" "$ADL2" \
  "LUNAR=$WORK/lunar.elf" \
  --source-root "$ROOT/games" \
  --title "DAVECC2"

echo "packed $ADL2"
echo "On the emulator (ADFS, games2): *ADFS then *CAT; *RUN LUNAR; *DIR Source"
