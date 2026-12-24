//
// GNU as call frame information (.cfi_*) directives, shared by every target
// assembler.  Each .cfi_startproc / .cfi_endproc pair becomes a CIE and an FDE
// in .eh_frame, in the same form the compiler emits for its own functions.
//

#ifndef asm_cfi_h
#define asm_cfi_h

#include "assembler.h"

// Forgets the open procedure so the next assembly pass starts afresh.
void AssemblerCfiReset(Assembler* assembler);
// Diagnoses a procedure still open at the end of a pass.
void AssemblerCfiFinishPass(Assembler* assembler);

void HandleDirective_cfi_startproc(Assembler* assembler);
void HandleDirective_cfi_endproc(Assembler* assembler);
void HandleDirective_cfi_sections(Assembler* assembler);
void HandleDirective_cfi_def_cfa(Assembler* assembler);
void HandleDirective_cfi_def_cfa_register(Assembler* assembler);
void HandleDirective_cfi_def_cfa_offset(Assembler* assembler);
void HandleDirective_cfi_adjust_cfa_offset(Assembler* assembler);
void HandleDirective_cfi_offset(Assembler* assembler);
void HandleDirective_cfi_rel_offset(Assembler* assembler);
void HandleDirective_cfi_register(Assembler* assembler);
void HandleDirective_cfi_restore(Assembler* assembler);
void HandleDirective_cfi_undefined(Assembler* assembler);
void HandleDirective_cfi_same_value(Assembler* assembler);
void HandleDirective_cfi_remember_state(Assembler* assembler);
void HandleDirective_cfi_restore_state(Assembler* assembler);
void HandleDirective_cfi_return_column(Assembler* assembler);
void HandleDirective_cfi_signal_frame(Assembler* assembler);
void HandleDirective_cfi_window_save(Assembler* assembler);
void HandleDirective_cfi_negate_ra_state(Assembler* assembler);
void HandleDirective_cfi_escape(Assembler* assembler);
void HandleDirective_cfi_personality(Assembler* assembler);
void HandleDirective_cfi_lsda(Assembler* assembler);

#endif /* asm_cfi_h */
