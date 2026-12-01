// static_cast from a pointer to a base at a non-zero offset back to the derived
// class subtracts the base's offset, and converting a null pointer either way
// yields the null pointer.  Mirrors protobuf's Symbol, which tags an
// EnumValueDescriptor through a second private SymbolBaseN<1> base and casts
// back with nested conditionals.

#include <stdint.h>

struct SymbolBase {
  uint8_t symbol_type_;
};
template <int N>
struct SymbolBaseN : SymbolBase {};

class EnumValue : private SymbolBaseN<0>, private SymbolBaseN<1> {
 public:
  long number = 42;

 private:
  friend class Symbol;
};

class Symbol {
 public:
  static Symbol Make(EnumValue* value, int n) {
    Symbol s;
    SymbolBase* ptr;
    if (n == 0) {
      ptr = static_cast<SymbolBaseN<0>*>(value);
      ptr->symbol_type_ = 5;
    } else {
      ptr = static_cast<SymbolBaseN<1>*>(value);
      ptr->symbol_type_ = 6;
    }
    s.ptr_ = ptr;
    return s;
  }
  int type() const { return ptr_ == nullptr ? 0 : ptr_->symbol_type_; }
  const EnumValue* enum_value() const {
    return type() == 5
               ? static_cast<const EnumValue*>(
                     static_cast<const SymbolBaseN<0>*>(ptr_))
           : type() == 6
               ? static_cast<const EnumValue*>(
                     static_cast<const SymbolBaseN<1>*>(ptr_))
               : nullptr;
  }
  const SymbolBase* ptr_ = nullptr;
};

struct Left {
  int left = 1;
};
struct Right {
  int right = 2;
};
struct Both : Left, Right {
  int both = 3;
};

struct VBase {
  int v = 4;
};
struct VDerived : virtual VBase {
  int d = 5;
};

static int calls = 0;

__attribute__((noinline)) Right* NullRight() { return nullptr; }
__attribute__((noinline)) Both* NullBoth() { return nullptr; }
__attribute__((noinline)) VDerived* NullVDerived() { return nullptr; }
__attribute__((noinline)) Both* CountedBoth(Both* both) {
  calls++;
  return both;
}
__attribute__((noinline)) Right* CountedRight(Right* right) {
  calls++;
  return right;
}

template <typename Derived, typename Base>
Derived* Down(Base* base) {
  return static_cast<Derived*>(base);
}

constexpr bool ConstexprRoundTrip() {
  Both both;
  Right* right = &both;
  Right* null_right = nullptr;
  Both* null_both = static_cast<Both*>(null_right);
  return static_cast<Both*>(right) == &both && right->right == 2 &&
         null_both == nullptr && static_cast<Right*>(null_both) == nullptr;
}
static_assert(ConstexprRoundTrip());

int main() {
  EnumValue value;
  Symbol first = Symbol::Make(&value, 0);
  Symbol second = Symbol::Make(&value, 1);
  if (first.enum_value() != &value || first.enum_value()->number != 42) {
    return 1;
  }
  if ((const void*)second.ptr_ == (const void*)&value) {
    return 2;
  }
  if (second.enum_value() != &value || second.enum_value()->number != 42) {
    return 3;
  }
  if (Symbol().enum_value() != nullptr) {
    return 4;
  }

  Both both;
  Right* right = &both;
  if ((void*)right == (void*)&both || right->right != 2) {
    return 5;
  }
  const Right* const_right = right;
  if (static_cast<Both*>(right) != &both ||
      static_cast<const Both*>(const_right) != &both ||
      (Both*)right != &both || Down<Both>(right) != &both ||
      static_cast<Both*>(right)->both != 3) {
    return 6;
  }
  Right& right_ref = both;
  if (&static_cast<Both&>(right_ref) != &both) {
    return 7;
  }

  // The null pointer stays null whichever way it is converted.
  Right* null_right = NullRight();
  Both* null_both = NullBoth();
  Right* up_null = null_both;
  Right* up_null_call = NullBoth();
  if (up_null != nullptr || up_null_call != nullptr ||
      static_cast<Both*>(null_right) != nullptr ||
      static_cast<Both*>(NullRight()) != nullptr ||
      Down<Both>(null_right) != nullptr) {
    return 8;
  }
  VBase* virtual_null = NullVDerived();
  if (virtual_null != nullptr) {
    return 9;
  }
  VDerived vd;
  VBase* virtual_base = &vd;
  VDerived* vd_pointer = &vd;
  VBase* virtual_from_variable = vd_pointer;
  if (virtual_base->v != 4 || virtual_from_variable != virtual_base) {
    return 10;
  }

  // The operand is evaluated once even though it is tested for null.
  calls = 0;
  Right* counted_up = CountedBoth(&both);
  Both* counted_down = static_cast<Both*>(CountedRight(right));
  if (calls != 2 || counted_up != right || counted_down != &both) {
    return 11;
  }

  // reinterpret_cast keeps the address.
  if ((void*)reinterpret_cast<Right*>(&both) != (void*)&both ||
      (void*)reinterpret_cast<Both*>(right) != (void*)right) {
    return 12;
  }
  return 0;
}
