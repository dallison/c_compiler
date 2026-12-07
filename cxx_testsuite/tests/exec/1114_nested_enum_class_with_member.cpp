// A scoped enum defined in the same declaration as a member is a nested
// type.  `View::Kind::Empty` names that enumerator.
struct View {
  enum class Kind { Msg, Empty, Err } kind = Kind::Empty;
};

int main() {
  View v;
  if (v.kind != View::Kind::Empty) {
    return 1;
  }
  v.kind = View::Kind::Msg;
  if (v.kind != View::Kind::Msg) {
    return 2;
  }
  View::Kind err = View::Kind::Err;
  if (err != View::Kind::Err) {
    return 3;
  }
  return 0;
}
