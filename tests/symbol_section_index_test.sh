#!/usr/bin/env bash
# In a linked file every defined symbol's st_shndx names the section that
# holds its address, and a symbol that a shared library supplies is
# undefined (SHN_UNDEF) in .symtab as well as in .dynsym.
set -euo pipefail

if [[ $# -lt 1 ]]; then
  echo "usage: $0 davecc" >&2
  exit 2
fi

DAVECC="$1"
WORK="${TEST_TMPDIR:-/tmp}/symbol_section_index"
mkdir -p "$WORK"

cat > "$WORK/lib.c" <<'SRC'
int imported_value = 7;
int Helper(int x) { return x + 1; }
int Imported(int x) { return Helper(x) + imported_value; }
SRC

cat > "$WORK/main.c" <<'SRC'
extern int Imported(int x);
extern int imported_value;
int local_data = 3;
int local_zero;
const int local_constant = 5;
int Helper(int x) { return x * local_constant + local_zero; }
int main(void) { return Imported(Helper(local_data)) + imported_value; }
SRC

TARGET=aarch64-unknown-linux-davecc
"$DAVECC" -target "$TARGET" -nostdinc -fpic -shared \
  "$WORK/lib.c" -o "$WORK/libimported.so"

# check FILE NAMES SECTIONS IMPORTS: each of NAMES is defined in the section
# at the same place in SECTIONS, and each of IMPORTS is undefined.
check() {
  python3 - "$@" <<'PY'
import struct, sys
path = sys.argv[1]
p = open(path, "rb").read()
def u16(o): return struct.unpack_from("<H", p, o)[0]
def u32(o): return struct.unpack_from("<I", p, o)[0]
def u64(o): return struct.unpack_from("<Q", p, o)[0]
def cstr(o): return p[o:p.index(b"\0", o)].decode()
shoff, shentsize, shnum, shstrndx = u64(40), u16(58), u16(60), u16(62)
sections = []
for i in range(shnum):
  o = shoff + i * shentsize
  sections.append(dict(name=u32(o), type=u32(o + 4), flags=u64(o + 8),
                       addr=u64(o + 16), off=u64(o + 24), size=u64(o + 32),
                       link=u32(o + 40)))
for s in sections:
  s["name"] = cstr(sections[shstrndx]["off"] + s["name"])
bad = 0
seen = {}
for table in sections:
  if table["type"] not in (2, 11):  # SHT_SYMTAB, SHT_DYNSYM
    continue
  strtab = sections[table["link"]]
  dyn_names = []
  if table["type"] == 11 and u32(table["off"]) != 0:
    sys.exit(f"{path}: .dynsym null symbol has a name")
  for o in range(table["off"] + 24, table["off"] + table["size"], 24):
    if table["type"] == 11:
      offset = u32(o)
      name = cstr(strtab["off"] + offset)
      dyn_names.append((offset, name, u16(o + 6)))
    seen[(table["name"], cstr(strtab["off"] + u32(o)))] = (u16(o + 6),
                                                           u64(o + 8))
  if table["type"] == 11 and sys.argv[4]:
    # .dynstr begins with tag strings, followed by all import names,
    # then shared definitions (including linker-defined boundaries).
    ordered = sorted(dyn_names)
    imports = [n for _, n, index in dyn_names if not index]
    assert [n for _, n, _ in ordered[:len(imports)]] == imports
    offsets = {name: off for off, name, _ in ordered}
    assert offsets["Helper"] < min(offsets["main"], offsets["local_data"],
                                   offsets["local_constant"]), ordered
    for (off, name, _), (following, _, _) in zip(ordered, ordered[1:]):
      assert following == off + len(name) + 1, (path, name)
def complain(table, name, what):
  global bad
  print("%s: %s: %s %s" % (path, table, name, what), file=sys.stderr)
  bad += 1
# The symbols the sources define. Linker-made boundary symbols (_etext and
# the like) are left out: they are given a section index by rule, not by
# address.
defined = (sys.argv[2].split(","), sys.argv[3].split(","))
for name, section in zip(*defined):
  for table in (".symtab", ".dynsym"):
    if (table, name) not in seen:
      if table == ".symtab":
        complain(table, name, "is missing")
      continue
    shndx, value = seen[(table, name)]
    if shndx == 0 or shndx >= shnum:
      complain(table, name, "has section index %d" % shndx)
      continue
    s = sections[shndx]
    if s["name"] != section or not (s["addr"] <= value < s["addr"] + s["size"]):
      complain(table, name, "at %#x is given section %d (%s, %#x..%#x), not %s" %
               (value, shndx, s["name"], s["addr"], s["addr"] + s["size"],
                section))
for name in filter(None, sys.argv[4].split(",")):
  for table in (".symtab", ".dynsym"):
    if (table, name) not in seen:
      complain(table, name, "is missing")
    elif seen[(table, name)][0] != 0:
      complain(table, name,
               "comes from the shared library and has section index %d, not 0" %
               seen[(table, name)][0])
sys.exit(1 if bad else 0)
PY
}

MAIN_NAMES=Helper,main,local_data
MAIN_SECTIONS=.text,.text,.data

# Position-dependent and position-independent executables place .interp
# differently among the sections, so check both.
"$DAVECC" -target "$TARGET" -nostdinc -nostdlib -fpic \
  -Wl,-e -Wl,main -rpath "$WORK" \
  "$WORK/main.c" "$WORK/libimported.so" -o "$WORK/main.exe"
check "$WORK/main.exe" "$MAIN_NAMES" "$MAIN_SECTIONS" Imported,imported_value

"$DAVECC" -target "$TARGET" -nostdinc -nostdlib -fpic -pie \
  -Wl,-e -Wl,main -rpath "$WORK" \
  "$WORK/main.c" "$WORK/libimported.so" -o "$WORK/main.pie"
check "$WORK/main.pie" "$MAIN_NAMES" "$MAIN_SECTIONS" Imported,imported_value

check "$WORK/libimported.so" Imported,imported_value .text,.data ""

# DaveOS C++ initializer code should be adjacent across translation units,
# without changing the .init_array order or moving ordinary code with it.
TARGET=aarch64-unknown-daveos-davecc
for unit in a b; do
  cat >"$WORK/$unit.cc" <<SRC
extern "C" int get_${unit}() { return 7; }
int global_${unit} = get_${unit}();
SRC
  "$DAVECC" -target "$TARGET" -nostdinc -fPIC -c "$WORK/$unit.cc" -o "$WORK/$unit.o"
done
cat >"$WORK/gap.s" <<'SRC'
.text
.global _start
_start:
  ret
  .space 65536
SRC
"$DAVECC" -target "$TARGET" -nostdinc -c "$WORK/gap.s" -o "$WORK/gap.o"
"$DAVECC" -target "$TARGET" -nostdinc -nostdlib -static -Wl,-e -Wl,_start \
  "$WORK/a.o" "$WORK/gap.o" "$WORK/b.o" -o "$WORK/init.elf"
python3 - "$WORK/init.elf" <<'PY'
import struct, sys
elf = open(sys.argv[1], "rb").read()
shoff, = struct.unpack_from("<Q", elf, 40)
size, count, names = struct.unpack_from("<HHH", elf, 58)
def section(i):
    return struct.unpack_from("<IIQQQQ", elf, shoff + i * size)
strings = section(names)[4]
for i in range(count):
    name, _, _, _, off, length = section(i)
    if elf.startswith(b".init_array\0", strings + name):
        assert length == 16
        a, b = struct.unpack_from("<QQ", elf, off)
        assert 0 < b - a < 4096, (hex(a), hex(b))
        break
else:
    sys.exit("missing .init_array")
PY
echo "symbol section indexes ok"
