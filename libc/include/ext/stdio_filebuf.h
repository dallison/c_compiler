//
//  ext/stdio_filebuf.h
//  c_compiler
//
//  GNU libstdc++ extension <ext/stdio_filebuf.h> for DaveCC: wraps a POSIX
//  file descriptor or C stdio FILE* in a std::basic_filebuf subclass.
//

#ifndef __davecc_ext_stdio_filebuf_h__
#define __davecc_ext_stdio_filebuf_h__

#include <fstream>
#include <cstdio>

namespace __gnu_cxx {

template <typename CharT, typename Traits = std::char_traits<CharT>>
class stdio_filebuf : public std::basic_filebuf<CharT, Traits> {
 public:
  typedef CharT char_type;
  typedef Traits traits_type;
  typedef typename traits_type::int_type int_type;
  typedef typename traits_type::pos_type pos_type;
  typedef typename traits_type::off_type off_type;
  typedef std::size_t size_type;

  stdio_filebuf() : std::basic_filebuf<CharT, Traits>() {}

  // Wrap an open POSIX file descriptor. Takes ownership (closes on dtor),
  // matching libstdc++ >= 3.4 semantics.
  stdio_filebuf(int __fd, std::ios_base::openmode __mode,
                size_type __size = static_cast<size_type>(BUFSIZ))
      : std::basic_filebuf<CharT, Traits>() {
    this->__attach_fd(__fd, __mode, __size, true);
  }

  // Compatibility overload for libstdc++ 3.1-3.3 (__del controls closing).
  stdio_filebuf(int __fd, std::ios_base::openmode __mode, bool __del,
                size_type __size)
      : std::basic_filebuf<CharT, Traits>() {
    this->__attach_fd(__fd, __mode, __size, __del);
  }

  // Wrap an existing FILE* without taking ownership (caller closes it).
  stdio_filebuf(std::FILE* __f, std::ios_base::openmode __mode,
                size_type __size = static_cast<size_type>(BUFSIZ))
      : std::basic_filebuf<CharT, Traits>() {
    this->__attach_file(__f, __mode, __size, false);
  }

  ~stdio_filebuf() override {}

  int fd() { return std::basic_filebuf<CharT, Traits>::fd(); }

  std::FILE* file() { return this->__file(); }
};

}  // namespace __gnu_cxx

#endif /* __davecc_ext_stdio_filebuf_h__ */
