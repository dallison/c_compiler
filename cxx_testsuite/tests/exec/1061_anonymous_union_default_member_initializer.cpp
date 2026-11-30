// A variant member of an anonymous union may have a default member
// initializer.  Every constructor that does not name a member of the union
// applies it, so that member is active ([class.base.init]/10).  The initializer
// must run in ordinary constructors, in a constant-initialized object, and in
// aggregate value-initialization.  The implicit copy constructor copies the
// union and does not run the initializer again.  protobuf's `SooRep` is
//   union { char soo_data_[N]; HeapRep* heap_rep_; std::true_type dummy_ = {}; };
struct Runtime {
  Runtime(int o) : r_(o) {}
  int r_;
  union {
    char d[8];
    int tag = 5;
  };
};

struct Constant {
  constexpr Constant(int o) : r_(o) {}
  int r_;
  union {
    char d[8];
    int tag = 7;
  };
};

// A mem-initializer that names a variant overrides the default.
struct Named {
  constexpr Named(int o) : r_(1), other(o) {}
  int r_;
  union {
    int tag = 100;
    int other;
  };
};

struct Aggregate {
  int x;
  union {
    char d[8];
    int tag = 3;
  };
};

// An anonymous struct's members keep their default member initializers too.
struct WithStruct {
  constexpr WithStruct() : r_(2) {}
  int r_;
  struct {
    int a = 11;
    int b = 12;
  };
};

constexpr Constant constant_object(2);
constexpr Aggregate aggregate_value{};
constexpr Aggregate aggregate_with_x{4};
constexpr Named named_object(9);
constexpr WithStruct with_struct;

static_assert(constant_object.r_ == 2 && constant_object.tag == 7);
static_assert(aggregate_value.x == 0 && aggregate_value.tag == 3);
static_assert(aggregate_with_x.x == 4 && aggregate_with_x.tag == 3);
static_assert(named_object.r_ == 1 && named_object.other == 9);
static_assert(with_struct.r_ == 2 && with_struct.a == 11 && with_struct.b == 12);

// Dynamic and constant initialization of namespace-scope objects.
Runtime global_runtime(1);
Constant global_constant(3);
Aggregate global_aggregate{};
Aggregate global_aggregate_x{9};

int main() {
  Runtime runtime(1);
  if (runtime.r_ != 1 || runtime.tag != 5) return 1;
  Constant local_constant(2);
  if (local_constant.r_ != 2 || local_constant.tag != 7) return 2;
  if (constant_object.tag != 7) return 3;
  if (global_runtime.r_ != 1 || global_runtime.tag != 5) return 4;
  if (global_constant.r_ != 3 || global_constant.tag != 7) return 5;
  if (global_aggregate.x != 0 || global_aggregate.tag != 3) return 6;
  if (global_aggregate_x.x != 9 || global_aggregate_x.tag != 3) return 7;
  if (named_object.other != 9) return 8;
  Named local_named(21);
  if (local_named.other != 21) return 9;
  WithStruct local_struct;
  if (local_struct.r_ != 2 || local_struct.a != 11 || local_struct.b != 12) {
    return 10;
  }

  // The implicit copy constructor copies the union as it stands.
  Runtime changed(1);
  changed.tag = 99;
  Runtime copy(changed);
  if (copy.r_ != 1 || copy.tag != 99) return 11;
  return 0;
}
