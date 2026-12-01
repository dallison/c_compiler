// An abstract class is never a most derived class, so its virtual bases are not
// potentially constructed subobjects ([special]/7, CWG 257): its constructors
// need not initialize a virtual base that has no default constructor.  This is
// adastra's `class ProtobufModule : public virtual Module { ProtobufModule() {} }`
// where `Module(std::unique_ptr<SymbolTable>)` is the only constructor.

#include <memory>

static int constructions = 0;

struct Table {
  int id;
};

struct Module {
  explicit Module(std::unique_ptr<Table> table) : table_(std::move(table)) {
    constructions++;
  }
  virtual ~Module() = default;
  virtual int Init() = 0;
  int TableId() const { return table_->id; }

 private:
  std::unique_ptr<Table> table_;
};

// User-provided constructor with no mem-initializer for the virtual base.
struct ProtobufModule : public virtual Module {
  ProtobufModule() : registered(5) {}
  int registered;
};

// Defaulted and implicit default constructors are not deleted either.
struct DefaultedModule : public virtual Module {
  DefaultedModule() = default;
  int flags = 3;
};

struct ImplicitModule : public virtual Module {
  int extra = 4;
};

// Out-of-line constructor definition of an abstract class template.
template <typename T>
struct TemplateModule : public virtual Module {
  TemplateModule();
  T value;
};

template <typename T>
TemplateModule<T>::TemplateModule() : value(6) {}

struct Robot : public ProtobufModule,
               public DefaultedModule,
               public ImplicitModule,
               public TemplateModule<long> {
  Robot() : Module(std::make_unique<Table>(Table{42})) {}
  int Init() override {
    return registered + flags + extra + static_cast<int>(value);
  }
};

int main() {
  Robot robot;
  if (constructions != 1) return 1;
  if (robot.TableId() != 42) return 2;
  if (robot.Init() != 5 + 3 + 4 + 6) return 3;
  Module& module = robot;
  if (module.Init() != 18 || module.TableId() != 42) return 4;
  return 0;
}
