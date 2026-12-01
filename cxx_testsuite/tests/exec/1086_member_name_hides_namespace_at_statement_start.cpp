// A namespace name begins a qualified name only when `::` follows it.  A data
// member, local variable or parameter with the same name as a namespace
// (protobuf declares `namespace pb`) can start a statement such as
// `pb->metadata = v;` and must not be taken as the start of a declaration.

namespace pb {
struct CppFeatures {
  int value = 11;
};
}  // namespace pb

struct Buffer {
  int metadata = 0;
};

struct Runtime {
  Buffer* pb;

  void Set(int v) { pb->metadata = v; }
  void Reset();
  int Features() {
    pb::CppFeatures features;
    pb->metadata = features.value;
    return pb->metadata;
  }
};

void Runtime::Reset() { pb->metadata = 0; }

static void SetThroughParameter(Buffer* pb, int v) { pb->metadata = v; }

int main() {
  Buffer b;
  Runtime r{&b};
  r.Set(7);
  if (b.metadata != 7) return 1;
  r.Reset();
  if (b.metadata != 0) return 2;
  if (r.Features() != 11 || b.metadata != 11) return 3;
  SetThroughParameter(&b, 5);
  if (b.metadata != 5) return 4;
  Buffer* pb = &b;
  pb->metadata = 3;
  if (b.metadata != 3) return 5;
  ::pb::CppFeatures qualified;
  return qualified.value == 11 ? 0 : 6;
}
