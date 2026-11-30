// A namespace-scope class that has only been forward-declared is a tag.
// Qualified lookup in a type specifier must still find it.
namespace n {
class Forward;
enum class Color : int;
}

n::Forward* use_forward();
n::Color use_color();

namespace outer {
namespace inner {
class OnlyTag;
}
class User {
  inner::OnlyTag* field();
};
}
