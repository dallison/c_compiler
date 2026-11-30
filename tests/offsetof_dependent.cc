template <class T>
int off() {
  return (int)__builtin_offsetof(T, a.b);
}

struct Inner {
  int pad;
  int b;
};

struct S {
  int head;
  Inner a;
};

int dependent = off<S>();
int concrete = (int)__builtin_offsetof(S, a.b);
