// A `const T&` parameter bound to a bit-field binds to a temporary holding the
// bit-field's value ([dcl.init.ref]/5), never to the storage unit the bits
// share with their neighbours.  Abseil's CHECK_EQ macros take their operands
// this way (protobuf's `ABSL_DCHECK_EQ(is_repeated_, ...)`).
struct Flags {
  bool has_default : 1;
  bool is_extension : 1;
  bool is_repeated : 1;
  unsigned char label : 2;
  unsigned char type;
  unsigned wide : 20;
  signed small : 3;
};

template <typename T>
const T& Referenceable(const T& value) {
  return value;
}

template <typename T>
bool Equal(const T& a, const T& b) {
  return a == b;
}

static int ReadBool(const bool& value) { return value ? 1 : 0; }
static unsigned ReadUnsigned(const unsigned& value) { return value; }
static int ReadInt(const int& value) { return value; }
static long ReadLong(const long& value) { return value; }

int main() {
  Flags f{};
  f.has_default = true;
  f.is_extension = true;
  f.is_repeated = false;
  f.label = 1;
  f.type = 14;
  f.wide = 0xABCDE;
  f.small = -2;

  if (ReadBool(f.is_repeated) != 0) return 1;
  if (ReadBool(f.has_default) != 1) return 2;
  if (Referenceable(f.is_repeated) != false) return 3;
  if (!Equal(f.is_repeated, f.label == 3)) return 4;
  if (Referenceable(f.label) != 1) return 5;
  if (ReadUnsigned(f.wide) != 0xABCDEu) return 6;
  if (ReadInt(f.small) != -2) return 7;
  if (ReadLong(f.small) != -2) return 8;
  return 0;
}
