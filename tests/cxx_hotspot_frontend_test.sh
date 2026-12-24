#!/usr/bin/env bash
# C++ constructs HotSpot uses: temporary functor calls, inline friend,
# nested type/member name reuse, sizeof of a data member, GCC atomic
# pointer builtins, and partial specializations over incomplete classes.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
export DAVECC_INCLUDE_DIR="$ROOT/libc/include"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/cxx-hotspot-frontend.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "cxx_hotspot_frontend_test: $*" >&2
  exit 1
}

cat >"$WORK/hotspot.cpp" <<'SRC'
struct Op {
  void operator()(int volatile* dest, int v) const { *dest = v; }
};

template<typename PlatformOp>
void store(int* dest, int v) {
  PlatformOp()(reinterpret_cast<int volatile*>(dest), v);
}

class AccessFlags {
  int _flags;
 public:
  inline friend AccessFlags accessFlags_from(int flags);
};

inline AccessFlags accessFlags_from(int flags) {
  AccessFlags af;
  af._flags = flags;
  return af;
}

class oopDesc {
  union _metadata {
    int* _klass;
    int _compressed_klass;
  } _metadata;
};

class Klass {
  unsigned long _bitmap;
 public:
  static constexpr int SECONDARY_SUPERS_TABLE_SIZE = sizeof(_bitmap) * 8;
};

void atomics(const volatile long* src, volatile long* dst, long* expected,
             long* desired) {
  long tmp;
  __atomic_load(src, &tmp, 0);
  __atomic_store(dst, &tmp, 0);
  __atomic_compare_exchange(dst, expected, desired, false, 0, 0);
}

enum class Rank {
  event,
  service = event + 6
};

enum class CompileCommand { Help };
void takes_command(enum CompileCommand option);

class Atomic {
  class Prefetch;
  template<int size, bool = true> class PlatformBitops;
  template<int size> struct PlatformLoad;
};
class Atomic::Prefetch {};
template<int size, bool>
class Atomic::PlatformBitops : public Prefetch {};
template<int size>
struct Atomic::PlatformLoad {
  template<typename T>
  T operator()(T const volatile* dest) const { return *dest; }
};
template<>
template<typename T>
inline T Atomic::PlatformLoad<8>::operator()(T const volatile* src) const {
  return T(*src + 1);
}

class ConstMethod {
 public:
  typedef enum { NORMAL, OVERPASS } MethodType;
};
bool is_overpass(ConstMethod::MethodType t) {
  return t == ConstMethod::OVERPASS;
}

typedef unsigned char* address;
class Relocation {
 public:
  virtual address value() = 0;
};
class DataRelocation : public Relocation {
 public:
  address value() override = 0;
};

#include <new>
enum MEMFLAGS { mtNone = 0 };
struct Any {
  void* operator new(unsigned long, MEMFLAGS);
  void* operator new(unsigned long, const std::nothrow_t&, MEMFLAGS);
};
template<class E, MEMFLAGS F = mtNone>
class Node : public Any {
 public:
  Node(const E&) {}
  static Node* make(const E& e) {
    return new(std::nothrow, F) Node<E, F>(e);
  }
};

template<typename T, T* volatile* (*next_ptr)(T&)>
class LockFreeStack {};
struct BufferNode {
  BufferNode* _next;
  static BufferNode* volatile* next_ptr(BufferNode& bn) { return &bn._next; }
  typedef LockFreeStack<BufferNode, &next_ptr> Stack;
};

template <unsigned long decorators>
void verify_decorators() {
  const unsigned long barrier = decorators & 7;
  static_assert(barrier == 0 || ((barrier ^ 1) == 0 || (barrier ^ 2) == 0),
                "barrier");
}
template void verify_decorators<1>();

class HeapWordImpl;
template<typename D, typename T, typename P> struct StoreImpl;
template<typename D, typename T, typename P>
struct StoreImpl<D*, T*, P> {
  void operator()(D** dest, T* new_value) const {
    D* value = new_value;
    *dest = value;
  }
};
struct PlatformStore {};
void store_incomplete(HeapWordImpl** dest, HeapWordImpl* v) {
  StoreImpl<HeapWordImpl*, HeapWordImpl*, PlatformStore>()(dest, v);
}

struct NativeCallStack {};
struct os {
  static void* malloc(unsigned long size, MEMFLAGS flags,
                      const NativeCallStack& stack);
};
char* allocate_heap(unsigned long size, MEMFLAGS flags,
                    const NativeCallStack& stack) {
  char* p = (char*) os::malloc(size, flags, stack);
  return p;
}

template<typename T>
struct Dispatch {
  typedef T (*func_t)(void*);
  static func_t load_func;
  static T load(void* addr) { return load_func(addr); }
};
template<typename T>
typename Dispatch<T>::func_t Dispatch<T>::load_func = 0;

extern unsigned long HeapBaseMinAddress;
const unsigned long DefaultHeapBaseMinAddress = HeapBaseMinAddress;

struct oopDesc;
typedef oopDesc* oop;
struct IterateKlass {
  template <typename T, class OopClosureType>
  void oop_oop_iterate(oop obj, OopClosureType* closure) {
    (void)obj;
    (void)closure;
  }
};
template<typename KlassType, typename T>
void iterate_klass(void* cl, oop obj, IterateKlass* k) {
  ((KlassType*)k)->KlassType::template oop_oop_iterate<T>(obj, cl);
}

template<typename T>
class IterateDispatch {
  typedef void (*FunctionType)(T*);
  class Table {
    template<typename K>
    void set() {
      static_assert(sizeof(_function[0]) == sizeof(void*), "fp");
    }
   public:
    FunctionType _function[4];
    void go() { set<int>(); }
  };
 public:
  static int probe() {
    Table table;
    table.go();
    return 0;
  }
};

int probe() {
  int x = 0;
  store<Op>(&x, 3);
  long v = 41;
  Atomic::PlatformLoad<8> load;
  HeapWordImpl* slot = 0;
  HeapWordImpl* value = 0;
  store_incomplete(&slot, value);
  NativeCallStack stack;
  char* heap = allocate_heap(8, mtNone, stack);
  (void)heap;
  (void)DefaultHeapBaseMinAddress;
  return x == 3 && Klass{}.SECONDARY_SUPERS_TABLE_SIZE == 0 &&
                 is_overpass(ConstMethod::OVERPASS) && load(&v) == 42 &&
                 slot == value && Dispatch<int>::load(0) == 0 &&
                 IterateDispatch<Op>::probe() == 0
             ? 0
             : 1;
}

int iterate_probe() {
  IterateKlass klass;
  Op closure;
  iterate_klass<IterateKlass, int>(&closure, 0, &klass);
  return 0;
}

struct oopDesc;
typedef oopDesc* oop;
typedef unsigned int narrowOop;
struct OopClosure {
  virtual void do_oop(oop*) = 0;
  virtual void do_oop(narrowOop*) = 0;
};
struct MyClosure : OopClosure {
  void do_oop(oop*) override {}
  void do_oop(narrowOop*) override {}
};
template <typename T, typename Receiver, typename Base, typename OopClosureType>
void call_do_oop(void (Receiver::*)(T*), void (Base::*)(T*),
                 OopClosureType* closure, T* p) {
  closure->do_oop(p);
}
template <typename OopClosureType, typename T>
void do_oop(OopClosureType* closure, T* p) {
  call_do_oop<T>(&OopClosureType::do_oop, &OopClosure::do_oop, closure, p);
}
void do_oop_probe(MyClosure* c, oop* p, narrowOop* np) {
  do_oop(c, p);
  do_oop(c, np);
}

template <int N>
class FormatStringEventLog {
 public:
  FormatStringEventLog(const char* name, const char* short_name, int count = 8) {}
};
typedef FormatStringEventLog<512> ExtendedStringEventLog;
class ExceptionsEventLog : public ExtendedStringEventLog {
 public:
  ExceptionsEventLog(const char* name, const char* short_name, int count = 8)
   : ExtendedStringEventLog(name, short_name, count) {}
};

struct Arr {
  void sort(int f(int**, int**)) { (void)f; }
  template <int compare(const int&, const int&)> int insert_sorted(const int& key) {
    return compare(key, 0);
  }
};
int cmp_ints(const int& a, const int& b) { return a - b; }
int named_lambda_and_nttp() {
  Arr a;
  auto sort_nmethods = [](int** x, int** y) -> int { return 0; };
  a.sort(sort_nmethods);
  if ("" != nullptr) {
    return a.insert_sorted<cmp_ints>(1);
  }
  return 0;
}

template <typename T>
class CounterRepresentation {
 public:
  CounterRepresentation() {}
};
struct ElapsedCounterSource {};
template <template <typename> class Rep, typename TimeSource>
class TimeInstant : public Rep<TimeSource> {
 public:
  TimeInstant() : Rep<TimeSource>() {}
};
typedef TimeInstant<CounterRepresentation, ElapsedCounterSource> Ticks;

template <typename E>
struct GrowableArrayView {
  template <typename K, int compare(const K&, const E&)>
  int find_sorted(const K& key, bool& found) const {
    found = false;
    return compare(key, key);
  }
};
template <typename E>
struct GrowableArray : GrowableArrayView<E> {
  template <int compare(const E&, const E&)>
  E insert_sorted(const E& key) {
    bool found;
    int location =
        GrowableArrayView<E>::template find_sorted<E, compare>(key, found);
    (void)location;
    return key;
  }
};
int code_heap_compare(int* const& lhs, int* const& rhs) {
  return lhs > rhs ? 1 : (lhs < rhs ? -1 : 0);
}
int dependent_qualified_member_nttp() {
  GrowableArray<int*> heaps;
  int heap = 0;
  return heaps.insert_sorted<code_heap_compare>(&heap) == &heap ? 0 : 1;
}

template <typename T>
struct EnumRange {
  constexpr int size() const { return 4; }
};
template <typename Type, int Count>
struct ValueObjArray {
  Type data[Count > 0 ? Count : 1];
};
template <typename StorageId>
struct OopStorageSetParState {
  ValueObjArray<int, EnumRange<StorageId>().size()> par_states;
};

template <class T>
class WorkerDataArray {
  class WDAPrinter {
   public:
    static void details(const WorkerDataArray<double>* phase);
    static void details(const WorkerDataArray<unsigned long>* phase);
  };
};

template <typename CONFIG, int F>
class ConcurrentTable {
 public:
  class Node {
   public:
    Node* next() const;
  };
};
template <typename CONFIG, int F>
inline typename ConcurrentTable<CONFIG, F>::Node*
ConcurrentTable<CONFIG, F>::Node::next() const {
  return 0;
}

template <typename T>
inline unsigned hash_ptr(T* const& k) { return k != 0 ? 1u : 0u; }
template <typename K, typename V, unsigned (*HASH)(K const&)>
class ResourceTable {
 public:
  unsigned put(K const& key) {
    unsigned hv = HASH(key);
    return hv;
  }
};
int function_template_nttp_hash() {
  ResourceTable<int*, int, hash_ptr> t;
  int x = 0;
  return t.put(&x) == 1 ? 0 : 1;
}

template <typename CONFIG>
class NestedPartialTable {
 public:
  class Bucket {};
  template <bool b, typename EVALUATE_FUNC>
  struct HaveDeletables {
    static bool have_deletable(Bucket* bucket, EVALUATE_FUNC& eval_f);
  };
  template <typename EVALUATE_FUNC>
  struct HaveDeletables<true, EVALUATE_FUNC> {
    static bool have_deletable(Bucket* bucket, EVALUATE_FUNC& eval_f);
  };
};
template <typename CONFIG>
template <typename EVALUATE_FUNC>
inline bool NestedPartialTable<CONFIG>::HaveDeletables<true, EVALUATE_FUNC>::
    have_deletable(Bucket* bucket, EVALUATE_FUNC& eval_f) {
  (void)bucket;
  (void)eval_f;
  return false;
}

template <typename CONFIG, int F>
class NestedOutOfLineTable {
 public:
  class Base;
  class GrowTask;
  class Inner {
   public:
    int* p;
    Inner() : p(0) {}
  };
  Inner* _table;
  NestedOutOfLineTable() : _table(0) {}
};
template <typename CONFIG, int F>
class NestedOutOfLineTable<CONFIG, F>::Base {
 protected:
  NestedOutOfLineTable<CONFIG, F>* _cht;
  Base(NestedOutOfLineTable<CONFIG, F>* cht) : _cht(cht) {}
};
template <typename CONFIG, int F>
class NestedOutOfLineTable<CONFIG, F>::GrowTask : public Base {
 public:
  GrowTask(NestedOutOfLineTable<CONFIG, F>* cht) : Base(cht) {}
  int get() { return Base::_cht->_table->p != 0; }
};

template <typename T>
class NestedMemberTemplateOuter {
 public:
  template <typename U>
  class Inner;
};
template <typename T>
template <typename U>
class NestedMemberTemplateOuter<T>::Inner {
 public:
  T outer;
  U inner;
};

template <typename CONFIG, int F>
class NestedClaimTable {
 public:
  class InternalTable {
   public:
    InternalTable() {}
  };
  class BucketsOperation;
  InternalTable* _table;
  NestedClaimTable() : _table(0) {}
};
template <typename CONFIG, int F>
class NestedClaimTable<CONFIG, F>::BucketsOperation {
 public:
  class InternalTableClaimer {
   public:
    InternalTableClaimer() {}
    InternalTableClaimer(int claim_size, InternalTable* table) {
      (void)claim_size;
      (void)table;
    }
  };
  InternalTableClaimer _table_claimer;
  NestedClaimTable<CONFIG, F>* _cht;
  BucketsOperation(NestedClaimTable<CONFIG, F>* cht)
      : _table_claimer(1, cht->_table), _cht(cht) {}
  void done() { _cht->_table; }
};

class NestedStmtBase;
class NestedStmtDerived;
class NestedStmtTable {
 public:
  class Base;
  class Derived;
};
class NestedStmtTable::Base {
 public:
  int n;
  Base() : n(1) {}
};
class NestedStmtTable::Derived : public Base {
 public:
  void f() { Base::n != 0; }
};

class LocalClassCardSet {
 public:
  using ContainerPtr = void*;
  class ContainerPtrClosure {
   public:
    virtual void do_containerptr(unsigned region_idx, unsigned long num_occupied,
                                 ContainerPtr container) = 0;
  };
  unsigned long num_containers();
};

unsigned long LocalClassCardSet::num_containers() {
  class GetNumberOfContainers : public ContainerPtrClosure {
   public:
    unsigned long _count;
    GetNumberOfContainers() : ContainerPtrClosure(), _count(0) {}
    void do_containerptr(unsigned region_idx, unsigned long num_occupied,
                         ContainerPtr container) override {
      (void)region_idx;
      (void)num_occupied;
      (void)container;
      _count++;
    }
  } cl;
  (void)cl;
  return cl._count;
}

template <typename CONFIG, int F>
class NestedClaimerScanTable {
 public:
  class InternalTable {
   public:
    InternalTable() {}
  };
  class BucketsOperation;
  class ScanTask;
  InternalTable* get_table() { return 0; }
  InternalTable* get_new_table() { return 0; }
};
template <typename CONFIG, int F>
class NestedClaimerScanTable<CONFIG, F>::BucketsOperation {
 public:
  class InternalTableClaimer {
   public:
    InternalTableClaimer() {}
    void set(unsigned long claim_size, InternalTable* table) {
      (void)claim_size;
      (void)table;
    }
  };
  InternalTableClaimer _table_claimer;
  NestedClaimerScanTable<CONFIG, F>* _cht;
  BucketsOperation(NestedClaimerScanTable<CONFIG, F>* cht) : _cht(cht) {}
};
template <typename CONFIG, int F>
class NestedClaimerScanTable<CONFIG, F>::ScanTask : public BucketsOperation {
  typename BucketsOperation::InternalTableClaimer _new_table_claimer;
 public:
  ScanTask(NestedClaimerScanTable<CONFIG, F>* cht)
      : BucketsOperation(cht), _new_table_claimer() {
    set(cht);
  }
  void set(NestedClaimerScanTable<CONFIG, F>* cht) {
    this->_table_claimer.set(1, cht->get_table());
    InternalTable* new_table = cht->get_new_table();
    if (new_table == 0) {
      return;
    }
    _new_table_claimer.set(1, new_table);
  }
};

template <int N>
class NestedEnumQueueSuper {
 public:
  enum class PopResult : unsigned {
    Empty,
    Contended,
    Success
  };
};
template <int N>
class NestedEnumQueue : public NestedEnumQueueSuper<N> {
 public:
  using PopResult = typename NestedEnumQueueSuper<N>::PopResult;
  int probe() {
    PopResult suc = PopResult::Empty;
    return suc == PopResult::Empty ? 0 : 1;
  }
};

typedef unsigned long NestedDecoratorSet;
template <NestedDecoratorSet decorators = 0>
class NestedAccessBase {
 public:
  static inline int oop_load_at(int* p) { return p != 0 ? *p : 0; }
  static inline int oop_load(int* addr) { return addr != 0 ? 1 : 0; }
};
template <NestedDecoratorSet decorators = 0>
class NestedNativeAccess : public NestedAccessBase<1 | decorators> {};
template <typename ClosureType>
class NestedAccessProbe {
 public:
  int do_oop(int* p) {
    return NestedNativeAccess<2 | 4>::oop_load(p);
  }
};

#define CONST64(x) (x ## LL)
long signed_const64 = CONST64(-1);

typedef unsigned int u4;
typedef unsigned char* address;
template <typename V>
inline V decode_v(address base, u4 offset) {
  return (V)(base + offset);
}
inline bool record_equals(int value, int key, int) { return value == key; }
template <typename K, typename V, V (*DECODE)(address, u4),
          bool (*EQUALS)(V, K, int)>
class CompactHashtable {
 public:
  inline V lookup(K key, unsigned int hash, int len) const {
    return DECODE(0, 0);
  }
};
template <typename K, typename V, bool (*EQUALS)(V, K, int)>
class OffsetCompactHashtable
    : public CompactHashtable<K, V, decode_v<V>, EQUALS> {};
template <typename T>
struct SubGraphHolder {
  OffsetCompactHashtable<int, int, record_equals> table;
  int probe() { return table.lookup(1, 0, 0); }
};

struct BreakpointMethod {
  void set_breakpoint(int bci) { (void)bci; }
};
typedef void (BreakpointMethod::*method_action)(int);
void each_method_version_do(BreakpointMethod* method, method_action meth_act,
                            int bci) {
  ((BreakpointMethod*)method->*meth_act)(bci);
}

class HeapRegionTypeTag {
 private:
  typedef enum { EdenTag = 2 } Tag;
  HeapRegionTypeTag(Tag t) : _tag(t) {}
  Tag _tag;
 public:
  static const HeapRegionTypeTag Eden;
};
const HeapRegionTypeTag HeapRegionTypeTag::Eden = HeapRegionTypeTag(EdenTag);

int nested_out_of_line_probe() {
  NestedOutOfLineTable<int, 1> table;
  NestedOutOfLineTable<int, 1>::GrowTask gt(&table);
  NestedMemberTemplateOuter<int>::Inner<long> inner;
  inner.outer = 1;
  inner.inner = 2;
  NestedClaimTable<int, 1> claim;
  NestedClaimTable<int, 1>::BucketsOperation op(&claim);
  NestedStmtTable::Derived derived;
  derived.f();
  LocalClassCardSet cards;
  NestedClaimerScanTable<int, 1> scan_table;
  NestedClaimerScanTable<int, 1>::ScanTask scan(&scan_table);
  NestedEnumQueue<5> queue;
  NestedAccessProbe<int> access_probe;
  int access_value = 1;
  (void)op;
  (void)scan;
  (void)HeapRegionTypeTag::Eden;
  SubGraphHolder<int> subgraphs;
  BreakpointMethod breakpoint_method;
  each_method_version_do(&breakpoint_method, &BreakpointMethod::set_breakpoint,
                         1);
  (void)signed_const64;
  return gt.get() + (int)inner.outer + (int)inner.inner +
         (int)cards.num_containers() + queue.probe() +
         access_probe.do_oop(&access_value) + subgraphs.probe();
}
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c -o "$WORK/hotspot.o" \
  "$WORK/hotspot.cpp" || fail "compile hotspot.cpp failed"

cat >"$WORK/tagset_addr.cpp" <<'SRC'
struct LogTagSet { int x; };
template <int T>
struct Mapping {
  static LogTagSet _tagset;
  static LogTagSet& tagset() { return _tagset; }
};
template <int T>
LogTagSet Mapping<T>::_tagset;
struct Desc { LogTagSet* tagset; const char* descr; };
Desc table[] = {
  { &Mapping<1>::tagset(), "x" },
  { 0, 0 }
};
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c -o "$WORK/tagset_addr.o" \
  "$WORK/tagset_addr.cpp" || fail "compile tagset_addr.cpp failed"

cat >"$WORK/placement_const.cpp" <<'SRC'
#include <new>
struct Header {
  const unsigned long size;
  Header(unsigned long s) : size(s) {}
};
void* record(void* base, unsigned long size) {
  Header* const header = ::new (base) Header(size);
  return header;
}
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c -o "$WORK/placement_const.o" \
  "$WORK/placement_const.cpp" || fail "compile placement_const.cpp failed"

cat >"$WORK/malloc_h.c" <<'SRC'
#include <malloc.h>
void* alloc_one(void) { return malloc(1); }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c11 -c -o "$WORK/malloc_h.o" \
  "$WORK/malloc_h.c" || fail "compile malloc_h.c failed"

cat >"$WORK/private_sizeof_assert.cpp" <<'SRC'
class MemFlagBitmap {
  unsigned _v;
  static_assert(sizeof(_v) * 8 >= 32, "bits");
public:
  unsigned get() const { return _v; }
};
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/private_sizeof_assert.o" "$WORK/private_sizeof_assert.cpp" ||
  fail "compile private_sizeof_assert.cpp failed"

cat >"$WORK/sigjmp.cpp" <<'SRC'
#include <setjmp.h>
sigjmp_buf buf;
int probe() { return sigsetjmp(buf, 0); }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c -o "$WORK/sigjmp.o" \
  "$WORK/sigjmp.cpp" || fail "compile sigjmp.cpp failed"

cat >"$WORK/qualified_alloca.cpp" <<'SRC'
#include <alloca.h>
void* probe(unsigned long n) { return ::alloca(n); }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/qualified_alloca.o" "$WORK/qualified_alloca.cpp" ||
  fail "compile qualified_alloca.cpp failed"

cat >"$WORK/os_headers.c" <<'SRC'
#include <errno.h>
#include <pthread.h>
#include <utmpx.h>
#include <sys/sysinfo.h>
int probe(void) {
  struct sysinfo si;
  pthread_attr_t attr;
  (void)EBADMSG;
  (void)EIDRM;
  (void)ENOMSG;
  (void)ENOSR;
  (void)ENOSTR;
  (void)EPROTO;
  (void)ETIME;
  setutxent();
  (void)getutxent();
  endutxent();
  return sysinfo(&si) + pthread_getattr_np(pthread_self(), &attr);
}
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c11 -c -o "$WORK/os_headers.o" \
  "$WORK/os_headers.c" || fail "compile os_headers.c failed"

cat >"$WORK/incomplete_padded.cpp" <<'SRC'
template <class T, unsigned long pad>
class Impl : public T { char pad_buf[pad]; };
template <class T>
class End : public Impl<T, (64 - (sizeof(T) % 64)) % 64> {};
class Foo;
End<Foo>* p;
class Foo { char buf[592]; };
static_assert(sizeof(End<Foo>) == 640, "end");

class Self {
  static End<Self>* slot;
  char buf[592];
};
static_assert(sizeof(End<Self>) == 640, "self");
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/incomplete_padded.o" "$WORK/incomplete_padded.cpp" ||
  fail "compile incomplete_padded.cpp failed"

cat >"$WORK/os_linux_headers.c" <<'SRC'
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <stdlib.h>
#include <unistd.h>
#include <linux/elf-em.h>
#include <linux/fs.h>
#include <linux/futex.h>
#include <linux/limits.h>
#include <sys/prctl.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <sys/mount.h>
#include <fcntl.h>
#include <locale.h>
#include <termios.h>
#include <malloc.h>
int probe(void) {
  char buf[32];
  double load[3];
  struct link_map* map = 0;
  struct stat64 st;
  struct statvfs vfs;
  (void)EM_ALPHA;
  (void)BLKGETSIZE64;
  (void)PATH_MAX;
  (void)FUTEX_WAIT_PRIVATE;
  (void)FUTEX_WAKE_PRIVATE;
  (void)SHMLBA;
  (void)PR_GET_TIMERSLACK;
  (void)PR_SET_TIMERSLACK;
  (void)WNOWAIT;
  (void)ST_RDONLY;
  (void)confstr(_CS_GNU_LIBC_VERSION, buf, sizeof buf);
  (void)getloadavg(load, 3);
  (void)dlvsym(RTLD_DEFAULT, "x", "v");
  (void)stat64("/", &st);
  (void)lseek64(0, 0, SEEK_CUR);
  (void)statvfs("/", &vfs);
  (void)RTLD_NOLOAD;
  (void)MS_BIND;
  (void)LC_ALL_MASK;
  (void)((struct termios*)0)->c_line;
  (void)memalign;
  return dlinfo(RTLD_DEFAULT, RTLD_DI_LINKMAP, &map);
}
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c11 -c \
  -o "$WORK/os_linux_headers.o" "$WORK/os_linux_headers.c" ||
  fail "compile os_linux_headers.c failed"

cat >"$WORK/fwd_typedef_table.cpp" <<'SRC'
class Cfg;
template <class CONFIG>
struct Table {
  using VALUE = typename CONFIG::Value;
  template <class LOOKUP>
  VALUE* internal_get(LOOKUP& lookup_f) { (void)lookup_f; return 0; }
  template <class LOOKUP>
  bool get(LOOKUP& lookup_f) {
    VALUE* val = internal_get(lookup_f);
    return val != 0;
  }
};
typedef Table<Cfg> TableHash;
class Cfg { public: using Value = int; };
TableHash* table;
int probe() {
  struct L { int x; };
  L l;
  return table->get(l);
}
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/fwd_typedef_table.o" "$WORK/fwd_typedef_table.cpp" ||
  fail "compile fwd_typedef_table.cpp failed"

cat >"$WORK/trivial_poly_dtor.cpp" <<'SRC'
#include <type_traits>
struct Reloc {
  virtual void pack() {}
  ~Reloc() = default;
};
static_assert(std::is_trivially_destructible<Reloc>::value, "reloc");
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/trivial_poly_dtor.o" "$WORK/trivial_poly_dtor.cpp" ||
  fail "compile trivial_poly_dtor.cpp failed"

cat >"$WORK/expl_member.cpp" <<'SRC'
enum class Barrier { Load, Store };
enum class Frames { Mixed, CompiledOnly };
template <Frames F> struct Stream {};
struct RegisterMap;
struct SmallRegisterMap;
struct Chunk {
  template <Barrier barrier, Frames frames = Frames::Mixed, typename MapT>
  void do_barriers0(const Stream<frames>& f, const MapT* map);
};
template <Barrier barrier, Frames frame_kind, typename MapT>
void Chunk::do_barriers0(const Stream<frame_kind>& f, const MapT* map) {
  (void)f; (void)map;
}
template void Chunk::do_barriers0<Barrier::Load>(
    const Stream<Frames::Mixed>& f, const RegisterMap* map);
template void Chunk::do_barriers0<Barrier::Store>(
    const Stream<Frames::CompiledOnly>& f, const SmallRegisterMap* map);
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/expl_member.o" "$WORK/expl_member.cpp" ||
  fail "compile expl_member.cpp failed"

cat >"$WORK/signal_codes.c" <<'SRC'
#include <signal.h>
int codes[] = {
  SIGSYS, ILL_ILLOPC, FPE_INTDIV, SEGV_MAPERR, SEGV_ACCERR, BUS_ADRALN,
  TRAP_BRKPT, POLL_IN, CLD_EXITED, SI_USER, SI_QUEUE, SI_TIMER,
  SI_ASYNCIO, SI_MESGQ, SI_TKILL, SI_KERNEL
};
long band(siginfo_t* si) { return si->si_band; }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c11 -c \
  -o "$WORK/signal_codes.o" "$WORK/signal_codes.c" ||
  fail "compile signal_codes.c failed"

cat >"$WORK/string_h_name.cpp" <<'SRC'
#include <string.h>
int string_h;
int probe() { return string_h + (int)strlen(""); }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/string_h_name.o" "$WORK/string_h_name.cpp" ||
  fail "compile string_h_name.cpp failed"

cat >"$WORK/nested_enum.cpp" <<'SRC'
struct Outer {
  struct Table {
    enum class DeadState;
    static volatile DeadState _dead_state;
    static int probe();
  };
};
enum class Outer::Table::DeadState { good, wait1, wait2, cleaning };
volatile Outer::Table::DeadState Outer::Table::_dead_state =
    Outer::Table::DeadState::good;
int Outer::Table::probe() {
  switch (_dead_state) {
  case DeadState::good: return 1;
  case DeadState::wait1: return 2;
  case DeadState::wait2: return 3;
  case DeadState::cleaning: return 4;
  }
  return 0;
}
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/nested_enum.o" "$WORK/nested_enum.cpp" ||
  fail "compile nested_enum.cpp failed"

cat >"$WORK/inline_special.cpp" <<'SRC'
struct Thread {};
struct Scope {
  inline Scope();
  inline Scope(Thread* t);
  inline ~Scope();
  Thread* t;
};
Scope::Scope() : t(0) {}
Scope::Scope(Thread* p) : t(p) {}
Scope::~Scope() {}
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/inline_special.o" "$WORK/inline_special.cpp" ||
  fail "compile inline_special.cpp failed"
# Out-of-line definitions of members declared inline in the class must be
# weak so two translation units can link.
cat >"$WORK/inline_special2.cpp" <<'SRC'
struct Thread {};
struct Scope {
  inline Scope();
  inline Scope(Thread* t);
  inline ~Scope();
  Thread* t;
};
Scope::Scope() : t(0) {}
Scope::Scope(Thread* p) : t(p) {}
Scope::~Scope() {}
Scope* make() { static Scope s; return &s; }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/inline_special2.o" "$WORK/inline_special2.cpp" ||
  fail "compile second inline_special.cpp failed"
"$DAVECC" -target aarch64-unknown-daveos-davecc -shared \
  "$WORK/inline_special.o" "$WORK/inline_special2.o" \
  -o "$WORK/inline_special.so" ||
  fail "link inline_special.so failed"

cat >"$WORK/version_macro.cpp" <<'SRC'
const char* compiler = "gcc " __VERSION__;
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/version_macro.o" "$WORK/version_macro.cpp" ||
  fail "compile version_macro.cpp failed"

cat >"$WORK/static_fn_targ.cpp" <<'SRC'
struct Site { int base; };
template <class E, int (*cmp)(const E&, const E&)>
struct List {};
struct Tracker {
  static int compare(const Site& a, const Site& b);
  static List<Site, compare>* list;
};
List<Site, Tracker::compare>* Tracker::list = nullptr;
int Tracker::compare(const Site& a, const Site& b) { return a.base - b.base; }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/static_fn_targ.o" "$WORK/static_fn_targ.cpp" ||
  fail "compile static_fn_targ.cpp failed"

cat >"$WORK/static_instance_overload.cpp" <<'SRC'
struct ImageFileReader {
  static void close(ImageFileReader *reader);
  void close();
  int fd;
};
void ImageFileReader::close(ImageFileReader *reader) { reader->close(); }
void ImageFileReader::close() { fd = -1; }
int probe() {
  ImageFileReader reader;
  reader.fd = 1;
  ImageFileReader::close(&reader);
  reader.close();
  return reader.fd;
}
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/static_instance_overload.o" "$WORK/static_instance_overload.cpp" ||
  fail "compile static_instance_overload.cpp failed"

cat >"$WORK/fpie.c" <<'SRC'
int probe(void) { return 1; }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -fPIE -std=c11 -c \
  -o "$WORK/fpie.o" "$WORK/fpie.c" ||
  fail "compile -fPIE failed"

cat >"$WORK/anyfunc.c" <<'SRC'
typedef void (AnyFunc)();
typedef void (FillFunc)(void* p, int x, int y);
void fill(void* p, int x, int y) { (void)p; (void)x; (void)y; }
AnyFunc* loop = fill;
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c11 -c \
  -o "$WORK/anyfunc.o" "$WORK/anyfunc.c" ||
  fail "compile anyfunc.c failed"

cat >"$WORK/memalign.c" <<'SRC'
#include <malloc.h>
void* probe(void) { return memalign(8, 16); }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c11 -c \
  -o "$WORK/memalign.o" "$WORK/memalign.c" ||
  fail "compile memalign.c failed"

cat >"$WORK/hb_auto_return.cpp" <<'SRC'
#define HB_AUTO_RETURN(E) -> decltype ((E)) { return (E); }
struct S {
  template <typename Appl, typename T>
  auto impl(Appl&& a, T &&v) const HB_AUTO_RETURN
  ((v.*a)())
};
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/hb_auto_return.o" "$WORK/hb_auto_return.cpp" ||
  fail "compile hb_auto_return.cpp failed"

cat >"$WORK/pack_fnptr.cpp" <<'SRC'
template <typename ...Ts>
int f(int (*compar)(Ts...), Ts... ds) { return compar(ds...); }
int compar(void* p) { return p != 0; }
int probe() { return f(compar, (void*)0); }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/pack_fnptr.o" "$WORK/pack_fnptr.cpp" ||
  fail "compile pack_fnptr.cpp failed"

cat >"$WORK/using_op_bool.cpp" <<'SRC'
struct B { operator bool() const { return true; } };
struct D : B { using B::operator bool; };
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/using_op_bool.o" "$WORK/using_op_bool.cpp" ||
  fail "compile using_op_bool.cpp failed"

cat >"$WORK/this_base_assign.cpp" <<'SRC'
struct B {
  int x;
  B() : x(0) {}
  B(const B& o) : x(o.x) {}
  B& operator=(const B& o) { x = o.x; return *this; }
};
struct D : B {
  int y;
  D& assign(const B& o) { B (*this) = o; return *this; }
};
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/this_base_assign.o" "$WORK/this_base_assign.cpp" ||
  fail "compile this_base_assign.cpp failed"

cat >"$WORK/pretty_function.cpp" <<'SRC'
const char* probe() { return __PRETTY_FUNCTION__; }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/pretty_function.o" "$WORK/pretty_function.cpp" ||
  fail "compile pretty_function.cpp failed"

cat >"$WORK/attr_after_type.cpp" <<'SRC'
struct S {
  void
  __attribute__((always_inline)) inline
  move_to(int x) { (void)x; }
};
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/attr_after_type.o" "$WORK/attr_after_type.cpp" ||
  fail "compile attr_after_type.cpp failed"

cat >"$WORK/addrof_binary_and.cpp" <<'SRC'
struct V {
  V operator&(const V& o) const { return o; }
  int x;
};
V* probe(V& v) { return &v; }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/addrof_binary_and.o" "$WORK/addrof_binary_and.cpp" ||
  fail "compile addrof_binary_and.cpp failed"

cat >"$WORK/class_template_pipe.cpp" <<'SRC'
struct Iter { int n; };
struct Factory { Iter operator()(Iter it) const { return it; } };
template <typename L, typename R>
Factory operator|(L, R) { return Factory(); }
template <typename K>
struct Map {
  Iter items;
  auto iter() const -> decltype(items | Factory()) {
    return items | Factory();
  }
};
Map<int> instantiated_map;
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/class_template_pipe.o" "$WORK/class_template_pipe.cpp" ||
  fail "compile class_template_pipe.cpp failed"

cat >"$WORK/unary_operator_address.cpp" <<'SRC'
struct Arr {
  int* p;
  int* operator&() const { return p; }
  Arr plus() const { return *this; }
};
int* user_address(Arr& a) { return &a; }
Arr implicit_this(Arr& a) { return a.plus(); }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/unary_operator_address.o" "$WORK/unary_operator_address.cpp" ||
  fail "compile unary_operator_address.cpp failed"

cat >"$WORK/array_operator_address_iter.cpp" <<'SRC'
struct Item { int key; };
struct Arr {
  Item* p;
  unsigned n;
  Item* operator&() const { return p; }
  Arr operator+() const { return *this; }
};
template <typename K>
struct Map {
  Item* items;
  unsigned size() const { return 0; }
  auto iter_items() const -> decltype(+Arr{items, size()}) {
    return +Arr{items, size()};
  }
};
Map<unsigned> m;
Arr probe() { return m.iter_items(); }
template <typename K>
struct Map2 {
  Item* items;
  unsigned size() const { return 0; }
  auto iter_items() const -> decltype(+Arr{items, size()}) {
    return +Arr{items, size()};
  }
  auto iter_ref() const -> decltype(+this->iter_items()) {
    return +this->iter_items();
  }
};
Map2<unsigned> m2;
Arr probe2() { return m2.iter_ref(); }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/array_operator_address_iter.o" "$WORK/array_operator_address_iter.cpp" ||
  fail "compile array_operator_address_iter.cpp failed"

cat >"$WORK/harfbuzz_regressions.cpp" <<'SRC'
#include <new>

// 1. static_assert(sizeof(*this) == N) inside inline method of class template.
template <typename T>
struct SizedTemplate {
  T x;
  void check() { static_assert(sizeof(*this) == sizeof(T), ""); }
};

// 2. Derived member function hiding using Base::member ([namespace.udecl]/15)
// + multi-specialization base template deduction (CWG 2303) + range-for pure ADL.
template <typename Iter, typename Item>
struct IterBase {};
template <typename Iter, typename Item>
bool is_iter(const Iter&, const IterBase<Iter, Item>&) { return true; }

template <typename T>
struct ArrayIter : IterBase<ArrayIter<T>, T&> {
  T* p;
  T* begin() const { return p; }
  T* end() const { return p; }
};
template <typename T>
struct SortedArrayIter : ArrayIter<T>, IterBase<SortedArrayIter<T>, T&> {
  using ArrayIter<T>::begin;
  using ArrayIter<T>::end;
  T* begin() const { return this->p; }
  T* end() const { return this->p; }
};
int test_sorted_iter(SortedArrayIter<int> s) {
  int end = 0;
  for (int x : s) end += x;
  return is_iter(s, s) ? end : -1;
}

// 3. Class data member hiding enclosing namespace typedef in expression stmt.
namespace hide_ns {
typedef int Field;
struct Holder {
  int Field;
  void assign(int v) { Field = v; }
};
}

// 4. Scalar conversion on const class lvalue bound to scalar rvalue ref + ?:
struct UInt16Wrap {
  unsigned short v;
  operator unsigned short() const { return v; }
};
void take_uref(unsigned&&) {}
int test_conv_and_cond(const UInt16Wrap& w, bool flag) {
  take_uref(w);
  return flag ? -1 : w;
}

// 5. Uninstantiated member template with placement new on move-only class arg.
struct MoveOnly {
  MoveOnly() = default;
  MoveOnly(const MoveOnly&) = delete;
  MoveOnly(MoveOnly&&) = default;
};
template <typename Type>
struct Vec {
  Type* p;
  template <typename U>
  void copy_from(const U& u) { new (p) Type(u); }
};
Vec<MoveOnly> move_only_vec;

// 6. Member of specialization instantiated with forward-declared class calling
// sibling static member function.
struct Blob {};
template <typename Returned, typename Stored = Blob>
struct LazyLoader {
  void fini() { do_destroy(nullptr); }
  static void do_destroy(Stored*) {}
};
struct ForwardTable;
void fini_loader(LazyLoader<ForwardTable>& loader) { loader.fini(); }

// 7. Range-for looks up begin/end by ADL only, so a using-directive that
// makes a second begin/end visible must not make the loop ambiguous
// ([stmt.ranged], [basic.lookup.argdep]).
struct RangeIter {
  int* p;
  int operator*() const { return *p; }
  RangeIter& operator++() { ++p; return *this; }
  bool operator!=(const RangeIter& o) const { return p != o.p; }
};
struct RangeBag { int a[2]; };
RangeIter begin(const RangeBag& s) {
  RangeIter i;
  i.p = const_cast<int*>(s.a);
  return i;
}
RangeIter end(const RangeBag& s) {
  RangeIter i;
  i.p = const_cast<int*>(s.a) + 2;
  return i;
}
namespace OtherRange {
int begin(const RangeBag&) { return 0; }
int end(const RangeBag&) { return 0; }
}
using namespace OtherRange;
int count_range(const RangeBag& s) {
  int n = 0;
  for (int g : s) n += g;
  return n;
}

// HarfBuzz: member-template default names the class parameter, and a
// conversion operator template is used while a class argument is incomplete.
template<int V> struct TraitResult { static constexpr int value = V; };
template<typename Iter>
struct SourceTrait {
  template<typename Iter2 = Iter>
  static constexpr TraitResult<sizeof(Iter2)> impl(int) { return {}; }
  static constexpr TraitResult<0> impl(...) { return {}; }
  static constexpr int value = decltype(impl(0))::value;
};
static_assert(SourceTrait<int>::value == sizeof(int), "source default");

struct Accel { int x; };
struct IncompleteFace;
template<typename Data>
struct FaceLoader {
  const Accel* get() const { return nullptr; }
  template<typename C> operator const C*() const { return get(); }
};
const Accel* use_lazy(const FaceLoader<IncompleteFace>& loader) {
  return loader;
}
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c \
  -o "$WORK/harfbuzz_regressions.o" "$WORK/harfbuzz_regressions.cpp" ||
  fail "compile harfbuzz_regressions.cpp failed"

# Exercise the ABI across TUs. A shared link permits unresolved references,
# and a single TU can hide a nested class bound to the wrong specialization.
cat >"$WORK/late.cpp" <<'SRC'
extern "C" {
  __attribute__((visibility("default"))) int create_vm(void**);
}
int create_vm(int);
struct Interpreter {
  template<bool A, bool B> static int run(int);
  template<bool flag> int step(int);
  int call();
};
template<class T> struct Data {
  struct Printer {
    static int summary(double);
    static int summary(unsigned long);
    static int details(Data<double>*);
    static int details(Data<unsigned long>*);
  };
  int run(T v) { return Printer::summary(v) + Printer::details(this); }
};
#ifdef PROVIDER
int create_vm(void** p) { return p != nullptr; }
int create_vm(int n) { return n; }
template int Interpreter::run<true, false>(int);
int Interpreter::call() { return step<true>(2) + step<false>(3); }
template<bool A, bool B> int Interpreter::run(int v) { return v + A + 2*B; }
template<bool flag> int Interpreter::step(int v) { return v + flag; }
template<> int Data<double>::Printer::summary(double) { return 1; }
template<> int Data<unsigned long>::Printer::summary(unsigned long) { return 2; }
template<> int Data<double>::Printer::details(Data<double>*) { return 3; }
template<> int Data<unsigned long>::Printer::details(Data<unsigned long>*) { return 4; }
#else
extern "C" int _start() {
  Interpreter i;
  Data<double> a;
  Data<unsigned long> b;
  return create_vm(nullptr) + create_vm(1) + i.call() +
         Interpreter::run<true, false>(5) + a.run(0.0) + b.run(0);
}
#endif
SRC
for side in PROVIDER CLIENT; do
  "$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -O3 \
    -fno-exceptions -D"$side" -c "$WORK/late.cpp" -o "$WORK/$side.o"
done
"$DAVECC" -target aarch64-unknown-daveos-davecc -nostdlib -static \
  -Wl,-e -Wl,_start "$WORK/PROVIDER.o" "$WORK/CLIENT.o" -o "$WORK/late" ||
  fail "missing explicit, late or nested specialization"

# HotSpot links each log tag set into a list in its constructor. A second
# initialization of the same object links the list back into itself.
cat >"$WORK/tag.cpp" <<'SRC'
#include <stdio.h>
extern int count;
struct Tag {
  static Tag* first;
  Tag* next;
  int id;
  Tag(int i) : next(first), id(i) { first = this; ++count; }
  ~Tag() { printf("destroy %d\n", id); }
};
template<int I> struct Mapping { static Tag instance; };
template<int I> Tag Mapping<I>::instance{I};
inline int counter = ++count;
#ifdef PROVIDER
Tag* other() { return &Mapping<3>::instance; }
#else
int count;
Tag* Tag::first;
Tag* other();
int main() {
  Tag* tag = &Mapping<3>::instance;
  if (tag != other() || tag != Tag::first || tag->next || count != 2 ||
      counter < 1 || counter > 2) return 1;
  puts("initialized");
}
#endif
SRC
export DAVECC_LIB_DIR="$(dirname "$ROOT/$3")"
for side in PROVIDER CLIENT; do
  "$DAVECC" -target aarch64 -std=c++17 -O2 -fno-exceptions -D"$side" \
    -c "$WORK/tag.cpp" -o "$WORK/tag-$side.o"
done
"$DAVECC" -target aarch64 -Wl,-e -Wl,main "$WORK/tag-PROVIDER.o" \
  "$WORK/tag-CLIENT.o" "$ROOT/$3" -o "$WORK/tag"
output=$("$ROOT/$2" -i "$WORK/tag") || fail "shared tag initialized incorrectly"
[[ "$output" == $'initialized\ndestroy 3' ]] || fail "tag lifetime: $output"

cat >"$WORK/frames.c" <<'SRC'
#include <stdarg.h>
static void *caller, *parent, *ancestor;
__attribute__((noinline)) static int leaf(void) {
  return __builtin_frame_address(1) != parent ||
         __builtin_return_address(1) != caller ||
         __builtin_frame_address(2) != ancestor;
}
__attribute__((noinline)) static int middle(void) {
  caller = __builtin_return_address(0);
  parent = __builtin_frame_address(0);
  // Keep both callers on the stack: a tail call removes its frame.
  return 1 + leaf();
}
__attribute__((noinline)) static int variadic(int tag, ...) {
  va_list ap;
  va_start(ap, tag);
  caller = __builtin_return_address(0);
  parent = __builtin_frame_address(0);
  int bad = leaf();
  // The call must leave the GP, FP and overflow arguments accessible.
  for (int i = 1; i <= 8; i++)
    if (va_arg(ap, int) != i) bad = 1;
  if (va_arg(ap, double) != 9.5) bad = 1;
  va_end(ap);
  return bad + tag;
}
int main(void) {
  ancestor = __builtin_frame_address(0);
  if (middle() != 1) return 1;
  return variadic(42, 1, 2, 3, 4, 5, 6, 7, 8, 9.5) != 42;
}
SRC
for opt in -O0 -O2; do
  "$DAVECC" -target aarch64 "$opt" -Wl,-e -Wl,main "$WORK/frames.c" \
    "$ROOT/$3" -o "$WORK/frames"
  "$ROOT/$2" -i "$WORK/frames" || fail "incorrect frame chain at $opt"
done

