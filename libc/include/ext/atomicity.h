//
//  ext/atomicity.h
//  c_compiler
//
//  GNU libstdc++ extension <ext/atomicity.h> for DaveCC: provides
//  __gnu_cxx::_Atomic_word, __exchange_and_add, and __atomic_add.
//

#ifndef __davecc_ext_atomicity_h__
#define __davecc_ext_atomicity_h__

namespace __gnu_cxx {

typedef int _Atomic_word;

inline _Atomic_word __exchange_and_add(volatile _Atomic_word* __mem,
                                       int __val) {
#if defined(__6502__) || defined(__W65C02__)
  _Atomic_word __old = *__mem;
  *__mem = __old + __val;
  return __old;
#else
  return __atomic_fetch_add(__mem, __val, __ATOMIC_ACQ_REL);
#endif
}

inline void __atomic_add(volatile _Atomic_word* __mem, int __val) {
#if defined(__6502__) || defined(__W65C02__)
  *__mem += __val;
#else
  __atomic_fetch_add(__mem, __val, __ATOMIC_ACQ_REL);
#endif
}

inline _Atomic_word __exchange_and_add_dispatch(_Atomic_word* __mem,
                                                int __val) {
  return __exchange_and_add(__mem, __val);
}

inline void __atomic_add_dispatch(_Atomic_word* __mem, int __val) {
  __atomic_add(__mem, __val);
}

}  // namespace __gnu_cxx

#endif /* __davecc_ext_atomicity_h__ */
