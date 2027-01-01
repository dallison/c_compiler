// RUN: -std=c++26

// Treating operator< as a template-id made member lookahead read past the
// end of the header, popping the source it needed to rewind to.
#include "../../../include/nested_operator_less.hpp"

bool less(const Index::Key& a, const Index::Key& b) {
  return a < b;
}
