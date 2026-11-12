#include "vars.s"
.section ".text._start", "ax", @progbits

.global _start
.global exit

// Main entry point
_start:
  // Set up stack pointer and frame pointer.
  LDA #stack_bottom & 0xff
  STA __sp
  STA __fp
  LDA #stack_bottom >> 8
  STA __sp+1
  STA __fp+1


  // argc is already in i0.  argv is in the reserved pages below the
  // program image.
  LDA #0
  STA __i1
  LDA #0x5
  STA __i1+1

  // main returns a value.  Put it in i0.
  LDX #__i0
  LDY #0

  // Invoke main
  JSR main

  // Call exit(main_return_value).  exit() runs atexit handlers and flushes
  // buffered stdio before performing the exit syscall, so it does not return.
  // The status argument is already in i0.
  LDX #__i0
  LDY #0
  JSR exit

