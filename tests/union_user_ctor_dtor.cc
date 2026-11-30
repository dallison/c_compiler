union U {
  U() {}
  int x;
};

struct M {
  ~M() {}
  U u;
};

int main() {
  M m;
  return m.u.x;
}
