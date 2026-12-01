	.file   "games/invaders.cc"
	.file 1 "/Users/FZDSZZ/c_compiler/libc/include/bbc.h"
	.file 2 "/Users/FZDSZZ/c_compiler/libc/include/coroutine"
	.file 3 "/Users/FZDSZZ/c_compiler/libc/include/bit"
	.file 4 "/Users/FZDSZZ/c_compiler/libc/include/stddef.h"
	.file 5 "/Users/FZDSZZ/c_compiler/libc/include/limits.h"
	.file 6 "/Users/FZDSZZ/c_compiler/libc/include/type_traits"
	.file 7 "/Users/FZDSZZ/c_compiler/libc/include/compare"
	.file 8 "/Users/FZDSZZ/c_compiler/libc/include/stdint.h"
	.file 9 "games/invaders.h"
	.file 10 "games/invaders.cc"
	.text
	.set __b0 0x0
	.set __b1 0x1
	.set __b2 0x2
	.set __b3 0x3
	.set __b4 0x4
	.set __b5 0x5
	.set __i0 0x6
	.set __i1 0x8
	.set __i2 0xa
	.set __i3 0xc
	.set __i4 0xe
	.set __i5 0x10
	.set __i6 0x12
	.set __i7 0x14
	.set __l0 0x16
	.set __l1 0x1a
	.set __l2 0x1e
	.set __l3 0x22
	.set __x0 0x26
	.set __x1 0x2e
	.set __x2 0x36
	.set __f0 0x3e
	.set __f1 0x42
	.set __f2 0x46
	.set __f3 0x4a
	.set __sp 0x4e
	.set __fp 0x50
	.set __result 0x52
	.set __t0 0x54
	.set __t1 0x55
	.set __t2 0x56
	.set __t3 0x57
	.set __mem_src 0x58
	.set __mem_dest 0x5a
	.set __mem_size 0x5c

.PCbegin:
	.section ".text.__davecc_cxa_atexit", "ax", @progbits
	.global __davecc_cxa_atexit
	.type __davecc_cxa_atexit, @function

__davecc_cxa_atexit:
	lda          #9
	jsr          __enter_leaf_res_nomask
	.loc 11 39 1
	lda          #0
	sta         __i0
	sta         __i0+1
	lda         #__i0
	jsr         __result2
	ldy          #26
	jmp          __leave_leaf_nomask
.func_end___davecc_cxa_atexit:
	.size __davecc_cxa_atexit, .func_end___davecc_cxa_atexit-__davecc_cxa_atexit

	.section ".text._Z11player_corov", "ax", @progbits
	.global _Z11player_corov
	.type _Z11player_corov, @function

_Z11player_corov:
	ldx          #20
	jsr          __enter
	.byte        0x03,0x00,0x00		// Save mask i:3 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr         __arg_value2_i4
	.loc 11 440 1
	ldx          #11
	jsr         __pushxy0
	ldx         #__i0
	ldy          #0
	jsr         _ZN4Play12promise_typenwEj
	lda         __i0
	sta         __i5
	lda         __i0+1
	sta         __i5+1
	.loc 11 440 1
	lda         __i0
	ora         __i0+1
	bne         ._Z11player_corov_label_63
	.loc 11 440 1
	jsr         __pushi4
	jsr         _ZN4Play12promise_type39get_return_object_on_allocation_failureEv
	ldx          #__i4
	jsr         __pullreg2
._Z11player_corov_label_60:
	ldy          #23
	jmp          __leave_void
._Z11player_corov_label_63:
	.loc 11 440 1
	lda         __i5
	sta         __i0
	lda         __i5+1
	sta         __i0+1
	ldy          #1
	lda          #0
._Z11player_corov_label_75:
	sta         (__i0), Y
	dey         
	bpl         ._Z11player_corov_label_75
	.loc 11 440 1
	lda          #0
	ldy          #2
	sta         (__i0), Y
	.loc 11 440 1
	lda         #%lo(__invented__1625_coroutine_resume)
	ldy          #3
	sta         (__i0), Y
	lda         #%hi(__invented__1625_coroutine_resume)
	iny         
	sta         (__i0), Y
	.loc 11 440 1
	lda         #%lo(__invented__1626_coroutine_destroy)
	ldy          #5
	sta         (__i0), Y
	lda         #%hi(__invented__1626_coroutine_destroy)
	iny         
	sta         (__i0), Y
	.loc 11 440 1
	clc         
	lda         __i0
	adc          #7
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	jsr         __pushi1
	ldx          #5
	lda          #__i6
	jsr          __var_addr_push_i6
	jsr         _ZN4Play12promise_type17get_return_objectEv
	ldx          #__i6
	jsr         __pullreg2
	jsr         __incsp2
	.loc 11 434 10
	.loc 11 435 1
	ldx          #6
	jsr          __var_addr_i0			// __invented__1616
	jsr         __zeromem1
	.byte        __i0, 1
	.loc 11 435 1
	lda          #1
	ldy          #0
	sta         (__i5), Y
	tya         
	iny         
	sta         (__i5), Y
	.loc 11 435 1
	jsr         __pushi6
	jsr         __pushi4
	jsr         _ZN4PlayC1EOS_
	jsr         __incsp4
	jmp         ._Z11player_corov_label_60
.func_end__Z11player_corov:
	.size _Z11player_corov, .func_end__Z11player_corov-_Z11player_corov

	.section ".text.__invented__1625_coroutine_resume", "ax", @progbits
	.global __invented__1625_coroutine_resume
	.type __invented__1625_coroutine_resume, @function

__invented__1625_coroutine_resume:
	ldx          #12
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// __frame
	.loc 11 435 1
	ldy          #0
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	lda         __i0
	cmp          #1
	bne         .__invented__1625_coroutine_resume_label_26
	lda         __i0+1
	beq         .__invented__1625_coroutine_resume_label_58
.__invented__1625_coroutine_resume_label_26:
	.loc 11 440 1
	lda          #0
	ldy          #2
	sta         (__i4), Y
	.loc 11 434 10
.__invented__1625_coroutine_resume_label_41:
	.loc 11 435 1
	ldx          #4
	jsr          __var_addr_i0			// __invented__1616
	jsr         __zeromem1
	.byte        __i0, 1
	.loc 11 435 1
	lda          #1
	ldy          #0
	sta         (__i4), Y
	tya         
	iny         
	sta         (__i4), Y
	.loc 11 435 1
	ldy          #15
	jmp          __leave_void
.__invented__1625_coroutine_resume_label_58:
	.loc 11 435 1
	ldy          #1
	lda          #0
.__invented__1625_coroutine_resume_label_62:
	sta         (__i4), Y
	dey         
	bpl         .__invented__1625_coroutine_resume_label_62
	.loc 11 435 1
	.loc 11 436 1
	jsr         _ZN4Game11beat_playerEv
	jmp         .__invented__1625_coroutine_resume_label_41
.func_end___invented__1625_coroutine_resume:
	.size __invented__1625_coroutine_resume, .func_end___invented__1625_coroutine_resume-__invented__1625_coroutine_resume

	.section ".text.__invented__1626_coroutine_destroy", "ax", @progbits
	.local  __invented__1626_coroutine_destroy
	.type __invented__1626_coroutine_destroy, @function

__invented__1626_coroutine_destroy:
	ldx          #11
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// __frame
	.loc 11 440 1
	jsr         __pushi4
	jsr         _ZN4Play12promise_typedlEPv
	jsr         __incsp2
	ldy          #14
	jmp          __leave_void
.func_end___invented__1626_coroutine_destroy:
	.size __invented__1626_coroutine_destroy, .func_end___invented__1626_coroutine_destroy-__invented__1626_coroutine_destroy

	.section ".text._Z10laser_corov", "ax", @progbits
	.global _Z10laser_corov
	.type _Z10laser_corov, @function

_Z10laser_corov:
	ldx          #20
	jsr          __enter
	.byte        0x03,0x00,0x00		// Save mask i:3 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr         __arg_value2_i4
	.loc 11 447 1
	ldx          #11
	jsr         __pushxy0
	ldx         #__i0
	ldy          #0
	jsr         _ZN4Play12promise_typenwEj
	lda         __i0
	sta         __i5
	lda         __i0+1
	sta         __i5+1
	.loc 11 447 1
	lda         __i0
	ora         __i0+1
	bne         ._Z10laser_corov_label_63
	.loc 11 447 1
	jsr         __pushi4
	jsr         _ZN4Play12promise_type39get_return_object_on_allocation_failureEv
	ldx          #__i4
	jsr         __pullreg2
._Z10laser_corov_label_60:
	ldy          #23
	jmp          __leave_void
._Z10laser_corov_label_63:
	.loc 11 447 1
	lda         __i5
	sta         __i0
	lda         __i5+1
	sta         __i0+1
	ldy          #1
	lda          #0
._Z10laser_corov_label_75:
	sta         (__i0), Y
	dey         
	bpl         ._Z10laser_corov_label_75
	.loc 11 447 1
	lda          #0
	ldy          #2
	sta         (__i0), Y
	.loc 11 447 1
	lda         #%lo(__invented__1639_coroutine_resume)
	ldy          #3
	sta         (__i0), Y
	lda         #%hi(__invented__1639_coroutine_resume)
	iny         
	sta         (__i0), Y
	.loc 11 447 1
	lda         #%lo(__invented__1640_coroutine_destroy)
	ldy          #5
	sta         (__i0), Y
	lda         #%hi(__invented__1640_coroutine_destroy)
	iny         
	sta         (__i0), Y
	.loc 11 447 1
	clc         
	lda         __i0
	adc          #7
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	jsr         __pushi1
	ldx          #5
	lda          #__i6
	jsr          __var_addr_push_i6
	jsr         _ZN4Play12promise_type17get_return_objectEv
	ldx          #__i6
	jsr         __pullreg2
	jsr         __incsp2
	.loc 11 441 10
	.loc 11 442 1
	ldx          #6
	jsr          __var_addr_i0			// __invented__1630
	jsr         __zeromem1
	.byte        __i0, 1
	.loc 11 442 1
	lda          #1
	ldy          #0
	sta         (__i5), Y
	tya         
	iny         
	sta         (__i5), Y
	.loc 11 442 1
	jsr         __pushi6
	jsr         __pushi4
	jsr         _ZN4PlayC1EOS_
	jsr         __incsp4
	jmp         ._Z10laser_corov_label_60
.func_end__Z10laser_corov:
	.size _Z10laser_corov, .func_end__Z10laser_corov-_Z10laser_corov

	.section ".text.__invented__1639_coroutine_resume", "ax", @progbits
	.global __invented__1639_coroutine_resume
	.type __invented__1639_coroutine_resume, @function

__invented__1639_coroutine_resume:
	ldx          #12
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// __frame
	.loc 11 442 1
	ldy          #0
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	lda         __i0
	cmp          #1
	bne         .__invented__1639_coroutine_resume_label_26
	lda         __i0+1
	beq         .__invented__1639_coroutine_resume_label_58
.__invented__1639_coroutine_resume_label_26:
	.loc 11 447 1
	lda          #0
	ldy          #2
	sta         (__i4), Y
	.loc 11 441 10
.__invented__1639_coroutine_resume_label_41:
	.loc 11 442 1
	ldx          #4
	jsr          __var_addr_i0			// __invented__1630
	jsr         __zeromem1
	.byte        __i0, 1
	.loc 11 442 1
	lda          #1
	ldy          #0
	sta         (__i4), Y
	tya         
	iny         
	sta         (__i4), Y
	.loc 11 442 1
	ldy          #15
	jmp          __leave_void
.__invented__1639_coroutine_resume_label_58:
	.loc 11 442 1
	ldy          #1
	lda          #0
.__invented__1639_coroutine_resume_label_62:
	sta         (__i4), Y
	dey         
	bpl         .__invented__1639_coroutine_resume_label_62
	.loc 11 442 1
	.loc 11 443 1
	jsr         _ZN4Game10beat_laserEv
	jmp         .__invented__1639_coroutine_resume_label_41
.func_end___invented__1639_coroutine_resume:
	.size __invented__1639_coroutine_resume, .func_end___invented__1639_coroutine_resume-__invented__1639_coroutine_resume

	.section ".text.__invented__1640_coroutine_destroy", "ax", @progbits
	.local  __invented__1640_coroutine_destroy
	.type __invented__1640_coroutine_destroy, @function

__invented__1640_coroutine_destroy:
	ldx          #11
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// __frame
	.loc 11 447 1
	jsr         __pushi4
	jsr         _ZN4Play12promise_typedlEPv
	jsr         __incsp2
	ldy          #14
	jmp          __leave_void
.func_end___invented__1640_coroutine_destroy:
	.size __invented__1640_coroutine_destroy, .func_end___invented__1640_coroutine_destroy-__invented__1640_coroutine_destroy

	.section ".text._Z11hazard_corov", "ax", @progbits
	.global _Z11hazard_corov
	.type _Z11hazard_corov, @function

_Z11hazard_corov:
	ldx          #20
	jsr          __enter
	.byte        0x03,0x00,0x00		// Save mask i:3 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr         __arg_value2_i4
	.loc 11 454 1
	ldx          #11
	jsr         __pushxy0
	ldx         #__i0
	ldy          #0
	jsr         _ZN4Play12promise_typenwEj
	lda         __i0
	sta         __i5
	lda         __i0+1
	sta         __i5+1
	.loc 11 454 1
	lda         __i0
	ora         __i0+1
	bne         ._Z11hazard_corov_label_63
	.loc 11 454 1
	jsr         __pushi4
	jsr         _ZN4Play12promise_type39get_return_object_on_allocation_failureEv
	ldx          #__i4
	jsr         __pullreg2
._Z11hazard_corov_label_60:
	ldy          #23
	jmp          __leave_void
._Z11hazard_corov_label_63:
	.loc 11 454 1
	lda         __i5
	sta         __i0
	lda         __i5+1
	sta         __i0+1
	ldy          #1
	lda          #0
._Z11hazard_corov_label_75:
	sta         (__i0), Y
	dey         
	bpl         ._Z11hazard_corov_label_75
	.loc 11 454 1
	lda          #0
	ldy          #2
	sta         (__i0), Y
	.loc 11 454 1
	lda         #%lo(__invented__1653_coroutine_resume)
	ldy          #3
	sta         (__i0), Y
	lda         #%hi(__invented__1653_coroutine_resume)
	iny         
	sta         (__i0), Y
	.loc 11 454 1
	lda         #%lo(__invented__1654_coroutine_destroy)
	ldy          #5
	sta         (__i0), Y
	lda         #%hi(__invented__1654_coroutine_destroy)
	iny         
	sta         (__i0), Y
	.loc 11 454 1
	clc         
	lda         __i0
	adc          #7
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	jsr         __pushi1
	ldx          #5
	lda          #__i6
	jsr          __var_addr_push_i6
	jsr         _ZN4Play12promise_type17get_return_objectEv
	ldx          #__i6
	jsr         __pullreg2
	jsr         __incsp2
	.loc 11 448 10
	.loc 11 449 1
	ldx          #6
	jsr          __var_addr_i0			// __invented__1644
	jsr         __zeromem1
	.byte        __i0, 1
	.loc 11 449 1
	lda          #1
	ldy          #0
	sta         (__i5), Y
	tya         
	iny         
	sta         (__i5), Y
	.loc 11 449 1
	jsr         __pushi6
	jsr         __pushi4
	jsr         _ZN4PlayC1EOS_
	jsr         __incsp4
	jmp         ._Z11hazard_corov_label_60
.func_end__Z11hazard_corov:
	.size _Z11hazard_corov, .func_end__Z11hazard_corov-_Z11hazard_corov

	.section ".text.__invented__1653_coroutine_resume", "ax", @progbits
	.global __invented__1653_coroutine_resume
	.type __invented__1653_coroutine_resume, @function

__invented__1653_coroutine_resume:
	ldx          #12
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// __frame
	.loc 11 449 1
	ldy          #0
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	lda         __i0
	cmp          #1
	bne         .__invented__1653_coroutine_resume_label_26
	lda         __i0+1
	beq         .__invented__1653_coroutine_resume_label_58
.__invented__1653_coroutine_resume_label_26:
	.loc 11 454 1
	lda          #0
	ldy          #2
	sta         (__i4), Y
	.loc 11 448 10
.__invented__1653_coroutine_resume_label_41:
	.loc 11 449 1
	ldx          #4
	jsr          __var_addr_i0			// __invented__1644
	jsr         __zeromem1
	.byte        __i0, 1
	.loc 11 449 1
	lda          #1
	ldy          #0
	sta         (__i4), Y
	tya         
	iny         
	sta         (__i4), Y
	.loc 11 449 1
	ldy          #15
	jmp          __leave_void
.__invented__1653_coroutine_resume_label_58:
	.loc 11 449 1
	ldy          #1
	lda          #0
.__invented__1653_coroutine_resume_label_62:
	sta         (__i4), Y
	dey         
	bpl         .__invented__1653_coroutine_resume_label_62
	.loc 11 449 1
	.loc 11 450 1
	jsr         _ZN4Game12beat_hazardsEv
	jmp         .__invented__1653_coroutine_resume_label_41
.func_end___invented__1653_coroutine_resume:
	.size __invented__1653_coroutine_resume, .func_end___invented__1653_coroutine_resume-__invented__1653_coroutine_resume

	.section ".text.__invented__1654_coroutine_destroy", "ax", @progbits
	.local  __invented__1654_coroutine_destroy
	.type __invented__1654_coroutine_destroy, @function

__invented__1654_coroutine_destroy:
	ldx          #11
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// __frame
	.loc 11 454 1
	jsr         __pushi4
	jsr         _ZN4Play12promise_typedlEPv
	jsr         __incsp2
	ldy          #14
	jmp          __leave_void
.func_end___invented__1654_coroutine_destroy:
	.size __invented__1654_coroutine_destroy, .func_end___invented__1654_coroutine_destroy-__invented__1654_coroutine_destroy

	.section ".text._Z10fleet_corov", "ax", @progbits
	.global _Z10fleet_corov
	.type _Z10fleet_corov, @function

_Z10fleet_corov:
	ldx          #20
	jsr          __enter
	.byte        0x03,0x00,0x00		// Save mask i:3 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr         __arg_value2_i4
	.loc 11 463 1
	ldx          #11
	jsr         __pushxy0
	ldx         #__i0
	ldy          #0
	jsr         _ZN4Play12promise_typenwEj
	lda         __i0
	sta         __i5
	lda         __i0+1
	sta         __i5+1
	.loc 11 463 1
	lda         __i0
	ora         __i0+1
	bne         ._Z10fleet_corov_label_63
	.loc 11 463 1
	jsr         __pushi4
	jsr         _ZN4Play12promise_type39get_return_object_on_allocation_failureEv
	ldx          #__i4
	jsr         __pullreg2
._Z10fleet_corov_label_60:
	ldy          #23
	jmp          __leave_void
._Z10fleet_corov_label_63:
	.loc 11 463 1
	lda         __i5
	sta         __i0
	lda         __i5+1
	sta         __i0+1
	ldy          #1
	lda          #0
._Z10fleet_corov_label_75:
	sta         (__i0), Y
	dey         
	bpl         ._Z10fleet_corov_label_75
	.loc 11 463 1
	lda          #0
	ldy          #2
	sta         (__i0), Y
	.loc 11 463 1
	lda         #%lo(__invented__1667_coroutine_resume)
	ldy          #3
	sta         (__i0), Y
	lda         #%hi(__invented__1667_coroutine_resume)
	iny         
	sta         (__i0), Y
	.loc 11 463 1
	lda         #%lo(__invented__1668_coroutine_destroy)
	ldy          #5
	sta         (__i0), Y
	lda         #%hi(__invented__1668_coroutine_destroy)
	iny         
	sta         (__i0), Y
	.loc 11 463 1
	clc         
	lda         __i0
	adc          #7
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	jsr         __pushi1
	ldx          #5
	lda          #__i6
	jsr          __var_addr_push_i6
	jsr         _ZN4Play12promise_type17get_return_objectEv
	ldx          #__i6
	jsr         __pullreg2
	jsr         __incsp2
	.loc 11 455 10
	.loc 11 456 1
	ldx          #6
	jsr          __var_addr_i0			// __invented__1658
	jsr         __zeromem1
	.byte        __i0, 1
	.loc 11 456 1
	lda          #1
	ldy          #0
	sta         (__i5), Y
	tya         
	iny         
	sta         (__i5), Y
	.loc 11 456 1
	jsr         __pushi6
	jsr         __pushi4
	jsr         _ZN4PlayC1EOS_
	jsr         __incsp4
	jmp         ._Z10fleet_corov_label_60
.func_end__Z10fleet_corov:
	.size _Z10fleet_corov, .func_end__Z10fleet_corov-_Z10fleet_corov

	.section ".text.__invented__1667_coroutine_resume", "ax", @progbits
	.global __invented__1667_coroutine_resume
	.type __invented__1667_coroutine_resume, @function

__invented__1667_coroutine_resume:
	ldx          #12
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// __frame
	.loc 11 456 1
	ldy          #0
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	lda         __i0
	cmp          #1
	bne         .__invented__1667_coroutine_resume_label_26
	lda         __i0+1
	beq         .__invented__1667_coroutine_resume_label_58
.__invented__1667_coroutine_resume_label_26:
	.loc 11 463 1
	lda          #0
	ldy          #2
	sta         (__i4), Y
	.loc 11 455 10
.__invented__1667_coroutine_resume_label_41:
	.loc 11 456 1
	ldx          #4
	jsr          __var_addr_i0			// __invented__1658
	jsr         __zeromem1
	.byte        __i0, 1
	.loc 11 456 1
	lda          #1
	ldy          #0
	sta         (__i4), Y
	tya         
	iny         
	sta         (__i4), Y
	.loc 11 456 1
	ldy          #15
	jmp          __leave_void
.__invented__1667_coroutine_resume_label_58:
	.loc 11 456 1
	ldy          #1
	lda          #0
.__invented__1667_coroutine_resume_label_62:
	sta         (__i4), Y
	dey         
	bpl         .__invented__1667_coroutine_resume_label_62
	.loc 11 456 1
	.loc 11 457 1
	jsr         _ZN4Game10beat_fleetEv
	jmp         .__invented__1667_coroutine_resume_label_41
.func_end___invented__1667_coroutine_resume:
	.size __invented__1667_coroutine_resume, .func_end___invented__1667_coroutine_resume-__invented__1667_coroutine_resume

	.section ".text.__invented__1668_coroutine_destroy", "ax", @progbits
	.local  __invented__1668_coroutine_destroy
	.type __invented__1668_coroutine_destroy, @function

__invented__1668_coroutine_destroy:
	ldx          #11
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// __frame
	.loc 11 463 1
	jsr         __pushi4
	jsr         _ZN4Play12promise_typedlEPv
	jsr         __incsp2
	ldy          #14
	jmp          __leave_void
.func_end___invented__1668_coroutine_destroy:
	.size __invented__1668_coroutine_destroy, .func_end___invented__1668_coroutine_destroy-__invented__1668_coroutine_destroy

	.section ".text._ZN4Text5writeEPKc", "ax", @progbits
	.global _ZN4Text5writeEPKc
	.type _ZN4Text5writeEPKc, @function

_ZN4Text5writeEPKc:
	ldx          #11
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// text
	.loc 11 466 20
._ZN4Text5writeEPKc_label_11:
	ldy          #0
	lda         (__i4), Y
	sta         __i0
	tya         
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	beq         ._ZN4Text5writeEPKc_label_50
	.loc 11 467 1
	ldy          #0
	lda         (__i4), Y
	jsr         __pusha
	jsr         oswrch
	jsr         __incsp2
	.loc 11 468 1
	lda          #__i4
	jsr         __rinc21
	jmp         ._ZN4Text5writeEPKc_label_11
._ZN4Text5writeEPKc_label_50:
	ldy          #14
	jmp          __leave_void
.func_end__ZN4Text5writeEPKc:
	.size _ZN4Text5writeEPKc, .func_end__ZN4Text5writeEPKc-_ZN4Text5writeEPKc

	.section ".text._ZN4Text6centreEDU8_DU8_PKc", "ax", @progbits
	.global _ZN4Text6centreEDU8_DU8_PKc
	.type _ZN4Text6centreEDU8_DU8_PKc, @function

_ZN4Text6centreEDU8_DU8_PKc:
	ldx          #12
	jsr          __enter
	.byte        0x41,0x00,0x00		// Save mask i:1 b:2 l:0 x:0 f:0 
	ldx          #4
	jsr          __arg_value2_i4			// line
	ldx          #2
	jsr          __arg_value1_b2			// colour
	ldx          #0
	jsr          __arg_value1_b3			// row
	.loc 11 473 11
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
	.loc 11 474 24
._ZN4Text6centreEDU8_DU8_PKc_label_37:
	ldx          #4
	jsr          __var_value1_b0			// len
	sta         __i1
	lda          #0
	sta         __i1+1
	clc         
	lda         __i4
	adc         __i1
	sta         __i0
	lda         __i4+1
	adc         __i1+1
	sta         __i0+1
	ldy          #0
	lda         (__i0), Y
	sta         __i0
	tya         
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	beq         ._ZN4Text6centreEDU8_DU8_PKc_label_83
	.loc 11 475 1
	ldx          #4
	jsr          __var_addr_i0			// len
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN4Text6centreEDU8_DU8_PKc_label_37
._ZN4Text6centreEDU8_DU8_PKc_label_83:
	.loc 11 477 1
	lda         __b2
	jsr         __pusha
	jsr         colour
	jsr         __incsp2
	.loc 11 478 1
	ldx          #4
	jsr          __var_value1_b0			// len
	sta         __i0
	lda          #0
	sta         __i0+1
	sec         
	lda          #40
	sbc         __i0
	sta         __i1
	lda          #0
	sbc         __i0+1
	sta         __i1+1
	lda         __i1
	lsr          A
	sta         __b1
	lda         __b3
	jsr         __pusha
	lda         __b1
	jsr         __pusha
	jsr         tab
	jsr         __incsp4
	.loc 11 479 1
	jsr         __pushi4
	jsr         _ZN4Text5writeEPKc
	jsr         __incsp2
	ldy          #15
	jmp          __leave_void
.func_end__ZN4Text6centreEDU8_DU8_PKc:
	.size _ZN4Text6centreEDU8_DU8_PKc, .func_end__ZN4Text6centreEDU8_DU8_PKc-_ZN4Text6centreEDU8_DU8_PKc

	.section ".text._Z8rng_nextv", "ax", @progbits
	.local  _Z8rng_nextv
	.type _Z8rng_nextv, @function

_Z8rng_nextv:
	lda          #9
	jsr          __enter_leaf_res_nomask
	.loc 11 483 1
	lda         rng_state+0
	sta         __i0
	lda         rng_state+1
	sta         __i0+1
	lda         __i0
	asl          A
	sta         __i1
	lda         __i0+1
	rol          A
	sta         __i1+1
	ldx          #4
._Z8rng_nextv_label_25:
	asl         __i1
	rol         __i1+1
	dex         
	bne         ._Z8rng_nextv_label_25
	clc         
	lda         __i0
	adc         __i1
	sta         __i2
	lda         __i0+1
	adc         __i1+1
	sta         __i2+1
	clc         
	lda         __i2
	adc          #25
	sta         __i0
	lda         __i2+1
	adc          #54
	sta         __i0+1
	lda         __i0
	sta         rng_state+0
	lda         __i0+1
	sta         rng_state+1
	.loc 11 484 1
	lda         #__i0
	jsr         __result2
	ldy          #12
	jmp          __leave_leaf_nomask
.func_end__Z8rng_nextv:
	.size _Z8rng_nextv, .func_end__Z8rng_nextv-_Z8rng_nextv

	.section ".text._ZN3Hud6labelsEv", "ax", @progbits
	.global _ZN3Hud6labelsEv
	.type _ZN3Hud6labelsEv, @function

_ZN3Hud6labelsEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 488 1
	lda          #128
	jsr         __pusha
	jsr         colour
	jsr         __incsp2
	.loc 11 489 1
	lda          #1
	jsr         __pusha
	jsr         colour
	jsr         __incsp2
	.loc 11 490 1
	lda          #0
	jsr         __pusha
	lda          #2
	jsr         __pusha
	jsr         tab
	jsr         __incsp4
	.loc 11 491 1
	ldx         #%lo(.str.136)
	ldy         #%hi(.str.136)
	jsr         __pushxy
	jsr         _ZN4Text5writeEPKc
	jsr         __incsp2
	.loc 11 492 1
	lda          #0
	jsr         __pusha
	lda          #18
	jsr         __pusha
	jsr         tab
	jsr         __incsp4
	.loc 11 493 1
	ldx         #%lo(.str.137)
	ldy         #%hi(.str.137)
	jsr         __pushxy
	jsr         _ZN4Text5writeEPKc
	jsr         __incsp2
	.loc 11 494 1
	lda          #0
	jsr         __pusha
	lda          #33
	jsr         __pusha
	jsr         tab
	jsr         __incsp4
	.loc 11 495 1
	ldx         #%lo(.str.138)
	ldy         #%hi(.str.138)
	jsr         __pushxy
	jsr         _ZN4Text5writeEPKc
	jsr         __incsp2
	ldy          #14
	jmp          __leave_void_nomask
.func_end__ZN3Hud6labelsEv:
	.size _ZN3Hud6labelsEv, .func_end__ZN3Hud6labelsEv-_ZN3Hud6labelsEv

	.section ".text._ZN3Hud6bannerEPKcDU8_DU8_", "ax", @progbits
	.global _ZN3Hud6bannerEPKcDU8_DU8_
	.type _ZN3Hud6bannerEPKcDU8_DU8_, @function

_ZN3Hud6bannerEPKcDU8_DU8_:
	ldx          #11
	jsr          __enter
	.byte        0x41,0x00,0x00		// Save mask i:1 b:2 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// line
	ldx          #2
	jsr          __arg_value1_b2			// colour
	ldx          #4
	jsr          __arg_value1_b3			// row
	.loc 11 499 1
	lda          #128
	jsr         __pusha
	jsr         colour
	jsr         __incsp2
	.loc 11 500 1
	jsr         __pushi4
	lda         __b2
	jsr         __pusha
	lda         __b3
	jsr         __pusha
	jsr         _ZN4Text6centreEDU8_DU8_PKc
	jsr         __incsp6
	ldy          #14
	jmp          __leave_void
.func_end__ZN3Hud6bannerEPKcDU8_DU8_:
	.size _ZN3Hud6bannerEPKcDU8_DU8_, .func_end__ZN3Hud6bannerEPKcDU8_DU8_-_ZN3Hud6bannerEPKcDU8_DU8_

	.section ".text._ZN5Fleet5resetEv", "ax", @progbits
	.global _ZN5Fleet5resetEv
	.type _ZN5Fleet5resetEv, @function

_ZN5Fleet5resetEv:
	ldx          #10
	jsr          __enter_leaf_nomask
	.loc 11 506 26
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
._ZN5Fleet5resetEv_label_40:
	ldx          #4
	jsr          __var_value1_b0			// i
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #55
	lda         __i0+1
	sbc          #0
	bvc         ._ZN5Fleet5resetEv_label_51
	eor          #128
._ZN5Fleet5resetEv_label_51:
	bpl         ._ZN5Fleet5resetEv_label_99
	.loc 11 507 1
	ldx          #4
	jsr          __var_value1_b0			// i
	lda         #%lo(fl_on)
	sta         __i0
	lda         #%hi(fl_on)
	sta         __i0+1
	lda         __b0
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	lda          #1
	ldy          #0
	sta         (__i1), Y
	ldx          #4
	jsr          __var_addr_i0			// i
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN5Fleet5resetEv_label_40
._ZN5Fleet5resetEv_label_99:
	.loc 11 509 1
	lda          #55
	sta         alive+0
	.loc 11 510 1
	lda          #13
	sta         fl_col+0
	.loc 11 511 1
	lda          #13
	sta         fl_old_col+0
	.loc 11 512 1
	lda         fl_row+0
	sta         fl_old_row+0
	.loc 11 513 1
	lda          #1
	sta         fl_dir+0
	.loc 11 514 1
	lda          #0
	sta         fl_frame+0
	.loc 11 515 1
	lda          #0
	sta         fl_dy+0
	.loc 11 516 1
	lda          #0
	sta         fl_landed+0
	.loc 11 517 1
	lda          #0
	sta         fl_lo+0
	.loc 11 518 1
	lda          #10
	sta         fl_hi+0
	.loc 11 519 1
	lda          #4
	sta         fl_bot+0
	.loc 11 520 1
	lda          #255
	sta         fl_mover+0
	.loc 11 521 1
	lda          #0
	sta         march_gap+0
	.loc 11 522 1
	lda          #0
	sta         march_step+0
	ldy          #13
	jmp          __leave_leaf_void_nomask
.func_end__ZN5Fleet5resetEv:
	.size _ZN5Fleet5resetEv, .func_end__ZN5Fleet5resetEv-_ZN5Fleet5resetEv

	.section ".text._ZN5Fleet4drawEv", "ax", @progbits
	.global _ZN5Fleet4drawEv
	.type _ZN5Fleet4drawEv, @function

_ZN5Fleet4drawEv:
	ldx          #12
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	.loc 11 528 1
	lda          #0
	sta         fl_dy+0
	.loc 11 529 1
	lda          #0
	sta         fl_mover+0
	.loc 11 530 37
._ZN5Fleet4drawEv_label_19:
	lda         alive+0
	sta         __i0
	lda          #0
	sta         __i0+1
	ldx          #1
	lda         __i0
	ora         __i0+1
	bne         ._ZN5Fleet4drawEv_label_30
	dex         
._ZN5Fleet4drawEv_label_30:
	stx         __b0
	ldx          #4
	jsr          __var_addr_i4			// __invented__1676
	lda         __b0
	ldy          #0
	sta         (__i4), Y
	cmp          #0
	beq         ._ZN5Fleet4drawEv_label_81
	lda         fl_mover+0
	sta         __i0
	lda          #0
	sta         __i0+1
	tax         
	lda         __i0
	cmp          #55
	lda         __i0+1
	sbc          #0
	bvc         ._ZN5Fleet4drawEv_label_61
	eor          #128
._ZN5Fleet4drawEv_label_61:
	bpl         ._ZN5Fleet4drawEv_label_59
	inx         
._ZN5Fleet4drawEv_label_59:
	txa         
	ldy          #0
	sta         (__i4), Y
._ZN5Fleet4drawEv_label_81:
	ldx          #4
	jsr          __var_value1_b0			// __invented__1676
	cmp          #0
	beq         ._ZN5Fleet4drawEv_label_93
	.loc 11 531 1
	jsr         fleet_march
	jmp         ._ZN5Fleet4drawEv_label_19
._ZN5Fleet4drawEv_label_93:
	ldy          #15
	jmp          __leave_void
.func_end__ZN5Fleet4drawEv:
	.size _ZN5Fleet4drawEv, .func_end__ZN5Fleet4drawEv-_ZN5Fleet4drawEv

	.section ".text._ZN6Volley5resetEv", "ax", @progbits
	.global _ZN6Volley5resetEv
	.type _ZN6Volley5resetEv, @function

_ZN6Volley5resetEv:
	ldx          #10
	jsr          __enter_leaf_nomask
	.loc 11 538 1
	lda          #0
	sta         fire_want+0
	.loc 11 539 1
	lda          #0
	sta         shot_on+0
	.loc 11 540 25
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
._ZN6Volley5resetEv_label_29:
	ldx          #4
	jsr          __var_value1_b0			// b
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #3
	lda         __i0+1
	sbc          #0
	bvc         ._ZN6Volley5resetEv_label_40
	eor          #128
._ZN6Volley5resetEv_label_40:
	bpl         ._ZN6Volley5resetEv_label_88
	.loc 11 541 1
	ldx          #4
	jsr          __var_value1_b0			// b
	lda         #%lo(bomb_on)
	sta         __i0
	lda         #%hi(bomb_on)
	sta         __i0+1
	lda         __b0
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	lda          #0
	tay         
	sta         (__i1), Y
	ldx          #4
	jsr          __var_addr_i0			// b
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN6Volley5resetEv_label_29
._ZN6Volley5resetEv_label_88:
	ldy          #13
	jmp          __leave_leaf_void_nomask
.func_end__ZN6Volley5resetEv:
	.size _ZN6Volley5resetEv, .func_end__ZN6Volley5resetEv-_ZN6Volley5resetEv

	.section ".text._ZN6Volley5clearEv", "ax", @progbits
	.global _ZN6Volley5clearEv
	.type _ZN6Volley5clearEv, @function

_ZN6Volley5clearEv:
	ldx          #12
	jsr          __enter_nomask
	.loc 11 547 19
	lda         shot_on+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	beq         ._ZN6Volley5clearEv_label_47
	.loc 11 548 1
	lda          #0
	sta         shot_on+0
	.loc 11 549 1
	lda         shot_col+0
	sta         fx_col+0
	.loc 11 550 1
	lda         shot_y+0
	sta         fx_y+0
	.loc 11 551 1
	lda          #6
	sta         fx_len+0
	.loc 11 552 1
	jsr         fx_blank
._ZN6Volley5clearEv_label_47:
	.loc 11 554 25
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
._ZN6Volley5clearEv_label_59:
	ldx          #4
	jsr          __var_value1_b0			// b
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #3
	lda         __i0+1
	sbc          #0
	bvc         ._ZN6Volley5clearEv_label_70
	eor          #128
._ZN6Volley5clearEv_label_70:
	bmi         ._ZN6Volley5clearEv_label_242
	jmp         ._ZN6Volley5clearEv_label_239
._ZN6Volley5clearEv_label_242:
	.loc 11 555 22
	ldx          #4
	jsr          __var_value1_b0			// b
	lda         #%lo(bomb_on)
	sta         __i0
	lda         #%hi(bomb_on)
	sta         __i0+1
	lda         __b0
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	ldy          #0
	lda         (__i1), Y
	sta         __i0
	tya         
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	bne         ._ZN6Volley5clearEv_label_244
	jmp         ._ZN6Volley5clearEv_label_230
._ZN6Volley5clearEv_label_244:
	.loc 11 556 1
	ldx          #4
	jsr          __var_value1_b0			// b
	lda         #%lo(bomb_on)
	sta         __i0
	lda         #%hi(bomb_on)
	sta         __i0+1
	lda         __b0
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	lda          #0
	tay         
	sta         (__i1), Y
	.loc 11 557 1
	ldx          #4
	jsr          __var_value1_b0			// b
	lda         #%lo(bomb_col)
	sta         __i0
	lda         #%hi(bomb_col)
	sta         __i0+1
	lda         __b0
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	ldy          #0
	lda         (__i1), Y
	sta         fx_col+0
	.loc 11 558 1
	lda         #%lo(bomb_y)
	sta         __i0
	lda         #%hi(bomb_y)
	sta         __i0+1
	lda         __b0
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	ldy          #0
	lda         (__i1), Y
	sta         fx_y+0
	.loc 11 559 1
	lda          #8
	sta         fx_len+0
	.loc 11 560 1
	jsr         fx_blank
._ZN6Volley5clearEv_label_230:
	ldx          #4
	jsr          __var_addr_i0			// b
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN6Volley5clearEv_label_59
._ZN6Volley5clearEv_label_239:
	ldy          #15
	jmp          __leave_void_nomask
.func_end__ZN6Volley5clearEv:
	.size _ZN6Volley5clearEv, .func_end__ZN6Volley5clearEv-_ZN6Volley5clearEv

	.section ".text._ZN5Title7invaderEPKhS1_", "ax", @progbits
	.global _ZN5Title7invaderEPKhS1_
	.type _ZN5Title7invaderEPKhS1_, @function

_ZN5Title7invaderEPKhS1_:
	ldx          #22
	jsr          __enter
	.byte        0x43,0x00,0x00		// Save mask i:3 b:2 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i5			// image
	.loc 11 584 26
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #14
	jsr         __set_var_value1
._ZN5Title7invaderEPKhS1__label_57:
	ldx          #14
	jsr          __var_value1_b0			// i
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #32
	lda         __i0+1
	sbc          #0
	bvc         ._ZN5Title7invaderEPKhS1__label_68
	eor          #128
._ZN5Title7invaderEPKhS1__label_68:
	bmi         ._ZN5Title7invaderEPKhS1__label_628
	jmp         ._ZN5Title7invaderEPKhS1__label_625
._ZN5Title7invaderEPKhS1__label_628:
	.loc 11 585 22
	ldx          #14
	jsr          __var_value1_b0			// i
	sta         __i0
	lda          #0
	sta         __i0+1
	clc         
	lda         __i0
	adc          #8
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	clc         
	lda         __i5
	adc         __i1
	sta         __i0
	lda         __i5+1
	adc         __i1+1
	sta         __i0+1
	ldy          #0
	lda         (__i0), Y
	sta         __b2
	.loc 11 586 37
	ldx          #2
	jsr          __arg_value2_i0			// last
	lda         __i0
	ora         __i0+1
	beq         ._ZN5Title7invaderEPKhS1__label_172
	ldx          #2
	jsr          __arg_value2_i0			// last
	ldx          #14
	jsr          __var_value1_b0			// i
	sta         __i1
	lda          #0
	sta         __i1+1
	clc         
	lda         __i1
	adc          #8
	sta         __i2
	lda         __i1+1
	adc          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	ldy          #0
	lda         (__i1), Y
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
	jmp         ._ZN5Title7invaderEPKhS1__label_181
._ZN5Title7invaderEPKhS1__label_172:
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
._ZN5Title7invaderEPKhS1__label_181:
	ldx          #4
	jsr          __var_value1_b0			// __invented__1681
	sta         __b3
	.loc 11 587 17
	lda         __b2
	cmp         __b0
	bne         ._ZN5Title7invaderEPKhS1__label_630
	jmp         ._ZN5Title7invaderEPKhS1__label_618
._ZN5Title7invaderEPKhS1__label_630:
	.loc 11 590 25
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #5
	jsr         __set_var_value1
._ZN5Title7invaderEPKhS1__label_206:
	ldx          #5
	jsr          __var_value1_b0			// p
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #4
	lda         __i0+1
	sbc          #0
	bvc         ._ZN5Title7invaderEPKhS1__label_217
	eor          #128
._ZN5Title7invaderEPKhS1__label_217:
	bmi         ._ZN5Title7invaderEPKhS1__label_632
	jmp         ._ZN5Title7invaderEPKhS1__label_617
._ZN5Title7invaderEPKhS1__label_632:
	.loc 11 591 73
	lda         __b2
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	and          #128
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	beq         ._ZN5Title7invaderEPKhS1__label_257
	lda          #2
	sta         __i0
	lda          #0
	sta         __i0+1
	lda          #__i0
	ldx          #8
	jsr         __set_var_value2
	jmp         ._ZN5Title7invaderEPKhS1__label_268
._ZN5Title7invaderEPKhS1__label_257:
	lda          #0
	sta         __i0
	sta         __i0+1
	lda          #__i0
	ldx          #8
	jsr         __set_var_value2
._ZN5Title7invaderEPKhS1__label_268:
	ldx          #8
	jsr          __var_value2_i0			// __invented__1682
	lda         __b2
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	and          #8
	sta         __i2
	lda          #0
	sta         __i2+1
	lda         __i2
	ora         __i2+1
	beq         ._ZN5Title7invaderEPKhS1__label_301
	lda          #1
	sta         __i1
	lda          #0
	sta         __i1+1
	lda          #__i1
	ldx          #10
	jsr         __set_var_value2
	jmp         ._ZN5Title7invaderEPKhS1__label_312
._ZN5Title7invaderEPKhS1__label_301:
	lda          #0
	sta         __i1
	sta         __i1+1
	lda          #__i1
	ldx          #10
	jsr         __set_var_value2
._ZN5Title7invaderEPKhS1__label_312:
	ldx          #10
	jsr          __var_value2_i1			// __invented__1683
	lda         __i0
	ora         __i1
	sta         __i2
	lda         __i0+1
	ora         __i1+1
	sta         __i2+1
	and          #128
	ora         __i2
	sta         __b0
	lda          #__b0
	ldx          #6
	jsr         __set_var_value1
	.loc 11 592 73
	lda         __b3
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	and          #128
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	beq         ._ZN5Title7invaderEPKhS1__label_369
	lda          #2
	sta         __i0
	lda          #0
	sta         __i0+1
	lda          #__i0
	ldx          #13
	jsr         __set_var_value2
	jmp         ._ZN5Title7invaderEPKhS1__label_380
._ZN5Title7invaderEPKhS1__label_369:
	lda          #0
	sta         __i0
	sta         __i0+1
	lda          #__i0
	ldx          #13
	jsr         __set_var_value2
._ZN5Title7invaderEPKhS1__label_380:
	ldx          #13
	jsr          __var_value2_i0			// __invented__1684
	lda         __b3
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	and          #8
	sta         __i2
	lda          #0
	sta         __i2+1
	lda         __i2
	ora         __i2+1
	beq         ._ZN5Title7invaderEPKhS1__label_406
	lda          #1
	sta         __i4
	lda          #0
	sta         __i4+1
	jmp         ._ZN5Title7invaderEPKhS1__label_411
._ZN5Title7invaderEPKhS1__label_406:
	lda          #0
	sta         __i4
	sta         __i4+1
._ZN5Title7invaderEPKhS1__label_411:
	lda         __i0
	ora         __i4
	sta         __i1
	lda         __i0+1
	ora         __i4+1
	sta         __i1+1
	and          #128
	ora         __i1
	sta         __b0
	lda          #__b0
	ldx          #11
	jsr         __set_var_value1
	.loc 11 593 17
	ldx          #6
	jsr          __var_value1_b1			// ink
	cmp         __b0
	bne         ._ZN5Title7invaderEPKhS1__label_634
	jmp         ._ZN5Title7invaderEPKhS1__label_588
._ZN5Title7invaderEPKhS1__label_634:
	.loc 11 594 1
	ldx          #6
	jsr          __var_value1_b0			// ink
	sta         __i0
	lda          #0
	sta         __i0+1
	ldx          #14
	jsr          __var_value1_b0			// i
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	and          #7
	sta         __i2
	lda          #0
	sta         __i2+1
	lda         __i2
	asl          A
	sta         __i1
	lda         __i2+1
	rol          A
	sta         __i1+1
	ldx          #2
._ZN5Title7invaderEPKhS1__label_482:
	asl         __i1
	rol         __i1+1
	dex         
	bne         ._ZN5Title7invaderEPKhS1__label_482
	clc         
	lda         __i1
	adc          #40
	sta         __i2
	lda         __i1+1
	adc          #0
	sta         __i2+1
	lda         __b0
	lsr          A
	sta         __b1
	ldx          #2
._ZN5Title7invaderEPKhS1__label_504:
	lsr         __b1
	dex         
	bne         ._ZN5Title7invaderEPKhS1__label_504
	lda         __b1
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	asl          A
	sta         __i3
	lda         __i1+1
	rol          A
	sta         __i3+1
	asl         __i3
	rol         __i3+1
	ldx          #5
	jsr          __var_value1_b0			// p
	sta         __i1
	lda          #0
	sta         __i1+1
	clc         
	lda         __i3
	adc         __i1
	sta         __i6
	lda         __i3+1
	adc         __i1+1
	sta         __i6+1
	lda         __i6
	asl          A
	sta         __i1
	lda         __i6+1
	rol          A
	sta         __i1+1
	ldx          #2
._ZN5Title7invaderEPKhS1__label_556:
	asl         __i1
	rol         __i1+1
	dex         
	bne         ._ZN5Title7invaderEPKhS1__label_556
	clc         
	lda         __i1
	adc          #96
	sta         __i3
	lda         __i1+1
	adc          #0
	sta         __i3+1
	jsr         __pushi0
	ldx          #8
	jsr         __pushxy0
	ldx          #8
	jsr         __pushxy0
	jsr         __pushi2
	jsr         __pushi3
	jsr         _ZN6Screen4fillEiiiii
	jsr         __incsp10
._ZN5Title7invaderEPKhS1__label_588:
	.loc 11 597 1
	lda         __b2
	asl          A
	sta         __b2
	.loc 11 598 1
	lda         __b3
	asl          A
	sta         __b3
	ldx          #5
	jsr          __var_addr_i0			// p
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN5Title7invaderEPKhS1__label_206
._ZN5Title7invaderEPKhS1__label_617:
._ZN5Title7invaderEPKhS1__label_618:
	ldx          #14
	jsr          __var_addr_i0			// i
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN5Title7invaderEPKhS1__label_57
._ZN5Title7invaderEPKhS1__label_625:
	ldy          #25
	jmp          __leave_void
.func_end__ZN5Title7invaderEPKhS1_:
	.size _ZN5Title7invaderEPKhS1_, .func_end__ZN5Title7invaderEPKhS1_-_ZN5Title7invaderEPKhS1_

	.section ".text._ZN5Title5tableEDU8_", "ax", @progbits
	.global _ZN5Title5tableEDU8_
	.type _ZN5Title5tableEDU8_, @function

_ZN5Title5tableEDU8_:
	ldx          #12
	jsr          __enter
	.byte        0x20,0x00,0x00		// Save mask i:0 b:1 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value1_b2			// look
	.loc 11 605 25
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
._ZN5Title5tableEDU8__label_39:
	ldx          #4
	jsr          __var_value1_b0			// i
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #4
	lda         __i0+1
	sbc          #0
	bvc         ._ZN5Title5tableEDU8__label_50
	eor          #128
._ZN5Title5tableEDU8__label_50:
	bmi         ._ZN5Title5tableEDU8__label_203
	jmp         ._ZN5Title5tableEDU8__label_200
._ZN5Title5tableEDU8__label_203:
	.loc 11 606 1
	lda          #24
	sta         fx_col+0
	.loc 11 607 1
	ldx          #4
	jsr          __var_value1_b0			// i
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	asl          A
	sta         __i1
	lda         __i0+1
	rol          A
	sta         __i1+1
	clc         
	lda         __i1
	adc          #15
	sta         __i0
	lda         __i1+1
	adc          #0
	sta         __i0+1
	lda         __i0
	sta         fx_row+0
	.loc 11 608 1
	lda          #6
	sta         __i0
	lda          #0
	sta         __i0+1
	lda          #__b1
	ldx          #__b0
	ldy          #__i0
	jsr         __umul1
	lda         #%lo(score_table)
	sta         __i0
	lda         #%hi(score_table)
	sta         __i0+1
	lda         __b1
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	clc         
	lda         __i1
	adc          #0
	sta         __i0
	lda         __i1+1
	adc          #0
	sta         __i0+1
	lda         __b2
	asl          A
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	ldy          #0
	lda         (__i1), Y
	sta         __i0
	iny         
	lda         (__i1), Y
	sta         __i0+1
	lda         __i0
	sta         fx_src+0
	lda         __i0+1
	sta         fx_src+1
	.loc 11 609 1
	lda          #48
	sta         fx_len+0
	.loc 11 610 1
	jsr         fx_cell
	ldx          #4
	jsr          __var_addr_i0			// i
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN5Title5tableEDU8__label_39
._ZN5Title5tableEDU8__label_200:
	ldy          #15
	jmp          __leave_void
.func_end__ZN5Title5tableEDU8_:
	.size _ZN5Title5tableEDU8_, .func_end__ZN5Title5tableEDU8_-_ZN5Title5tableEDU8_

	.section ".text._ZN5Title4showEv", "ax", @progbits
	.global _ZN5Title4showEv
	.type _ZN5Title4showEv, @function

_ZN5Title4showEv:
	lda          #18
	jsr          __enter_res
	.byte        0x42,0x00,0x00		// Save mask i:2 b:2 l:0 x:0 f:0 
	.loc 11 617 12
	lda          #0
	sta         __b3
	.loc 11 618 28
	lda          #25
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
	.loc 11 619 13
	lda          #0
	sta         __b2
	.loc 11 620 1
	lda          #1
	sta         phase+0
	.loc 11 621 1
	lda          #0
	jsr         __pusha
	jsr         cursor
	jsr         __incsp2
	.loc 11 622 1
	jsr         cls
	.loc 11 623 1
	ldx         #%lo(.str.205)
	ldy         #%hi(.str.205)
	jsr         __pushxy
	lda          #3
	jsr         __pusha
	lda          #2
	jsr         __pusha
	jsr         _ZN4Text6centreEDU8_DU8_PKc
	jsr         __incsp6
	.loc 11 624 1
	ldx          #0
	jsr         __pushxy0
	ldx         #%lo(k_crab0)
	ldy         #%hi(k_crab0)
	jsr         __pushxy
	jsr         _ZN5Title7invaderEPKhS1_
	jsr         __incsp4
	.loc 11 625 1
	lda          #0
	jsr         __pusha
	jsr         _ZN5Title5tableEDU8_
	jsr         __incsp2
	.loc 11 626 1
	lda          #3
	jsr         __pusha
	jsr         colour
	jsr         __incsp2
	.loc 11 627 25
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #5
	jsr         __set_var_value1
._ZN5Title4showEv_label_132:
	ldx          #5
	jsr          __var_value1_b0			// i
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #4
	lda         __i0+1
	sbc          #0
	bvc         ._ZN5Title4showEv_label_143
	eor          #128
._ZN5Title4showEv_label_143:
	bmi         ._ZN5Title4showEv_label_492
	jmp         ._ZN5Title4showEv_label_260
._ZN5Title4showEv_label_492:
	.loc 11 628 1
	ldx          #5
	jsr          __var_value1_b0			// i
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	asl          A
	sta         __i1
	lda         __i0+1
	rol          A
	sta         __i1+1
	clc         
	lda         __i1
	adc          #15
	sta         __i0
	lda         __i1+1
	adc          #0
	sta         __i0+1
	lda         __i0
	jsr         __pusha
	lda          #16
	jsr         __pusha
	jsr         tab
	jsr         __incsp4
	.loc 11 629 1
	ldx          #5
	jsr          __var_value1_b0			// i
	lda          #6
	sta         __i0
	lda          #0
	sta         __i0+1
	lda          #__b1
	ldx          #__b0
	ldy          #__i0
	jsr         __umul1
	lda         #%lo(score_table)
	sta         __i0
	lda         #%hi(score_table)
	sta         __i0+1
	lda         __b1
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	ldy          #4
	lda         (__i1), Y
	sta         __i0
	iny         
	lda         (__i1), Y
	sta         __i0+1
	jsr         __pushi0
	jsr         _ZN4Text5writeEPKc
	jsr         __incsp2
	ldx          #5
	jsr          __var_addr_i0			// i
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN5Title4showEv_label_132
._ZN5Title4showEv_label_260:
	.loc 11 631 1
	ldx         #%lo(.str.206)
	ldy         #%hi(.str.206)
	jsr         __pushxy
	lda          #1
	jsr         __pusha
	lda          #24
	jsr         __pusha
	jsr         _ZN4Text6centreEDU8_DU8_PKc
	jsr         __incsp6
	.loc 11 632 1
	ldx         #%lo(.str.207)
	ldy         #%hi(.str.207)
	jsr         __pushxy
	lda          #1
	jsr         __pusha
	lda          #25
	jsr         __pusha
	jsr         _ZN4Text6centreEDU8_DU8_PKc
	jsr         __incsp6
	.loc 11 633 1
	ldx         #%lo(.str.208)
	ldy         #%hi(.str.208)
	jsr         __pushxy
	lda          #2
	jsr         __pusha
	lda          #28
	jsr         __pusha
	jsr         _ZN4Text6centreEDU8_DU8_PKc
	jsr         __incsp6
	.loc 11 634 1
	ldx         #%lo(.str.209)
	ldy         #%hi(.str.209)
	jsr         __pushxy
	lda          #2
	jsr         __pusha
	lda          #29
	jsr         __pusha
	jsr         _ZN4Text6centreEDU8_DU8_PKc
	jsr         __incsp6
	.loc 11 635 1
	lda          #0
	jsr         __pusha
	lda          #0
	jsr         __pusha
	lda          #126
	jsr         __pusha
	ldx          #9
	lda          #__i0
	jsr          __var_addr_push_i0
	jsr         _ZN3bbc6osbyteENS_14osbyte_commandEhh
	ldx          #__i0
	jsr         __pullreg2
	jsr         __incsp6
	.loc 11 636 50
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #10
	jsr         __set_var_value1
._ZN5Title4showEv_label_329:
	ldx          #10
	jsr          __var_value1_b0			// frames
	sta         __i0
	lda          #0
	sta         __i0+1
	cmp          #0
	bcc         ._ZN5Title4showEv_label_340
	beq         ._ZN5Title4showEv_label_494
	jmp         ._ZN5Title4showEv_label_482
._ZN5Title4showEv_label_494:
	lda         __i0
	cmp          #200
	bcc         ._ZN5Title4showEv_label_496
	jmp         ._ZN5Title4showEv_label_482
._ZN5Title4showEv_label_496:
._ZN5Title4showEv_label_340:
	.loc 11 637 1
	jsr         frame_wait
	.loc 11 638 1
	jsr         keys_read
	.loc 11 641 32
	lda         key_bits+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	and          #4
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	bne         ._ZN5Title4showEv_label_375
	.loc 11 642 1
	lda          #1
	sta         __b2
	jmp         ._ZN5Title4showEv_label_380
._ZN5Title4showEv_label_375:
	.loc 11 643 19
	lda         __b2
	beq         ._ZN5Title4showEv_label_498
	jmp         ._ZN5Title4showEv_label_482
._ZN5Title4showEv_label_498:
._ZN5Title4showEv_label_380:
	.loc 11 646 1
	ldx          #4
	jsr          __var_addr_i0			// step_t
	lda          #__i0
	jsr         __dec1
	.loc 11 647 18
	ldx          #4
	jsr          __var_value1_b0			// step_t
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	bne         ._ZN5Title4showEv_label_474
	.loc 11 648 1
	lda          #25
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
	.loc 11 649 1
	lda         __b3
	eor          #1
	sta         __b0
	sta         __b3
	.loc 11 650 1
	lda         __b0
	beq         ._ZN5Title4showEv_label_438
	lda         #%lo(k_crab0)
	sta         __i0
	lda         #%hi(k_crab0)
	sta         __i0+1
	lda         __i0
	sta         __i5
	lda         __i0+1
	sta         __i5+1
	jmp         ._ZN5Title4showEv_label_443
._ZN5Title4showEv_label_438:
	lda         #%lo(k_crab1)
	sta         __i5
	lda         #%hi(k_crab1)
	sta         __i5+1
._ZN5Title4showEv_label_443:
	lda         __b3
	beq         ._ZN5Title4showEv_label_452
	lda         #%lo(k_crab1)
	sta         __i4
	lda         #%hi(k_crab1)
	sta         __i4+1
	jmp         ._ZN5Title4showEv_label_464
._ZN5Title4showEv_label_452:
	lda         #%lo(k_crab0)
	sta         __i0
	lda         #%hi(k_crab0)
	sta         __i0+1
	lda         __i0
	sta         __i4
	lda         __i0+1
	sta         __i4+1
._ZN5Title4showEv_label_464:
	jsr         __pushi5
	jsr         __pushi4
	jsr         _ZN5Title7invaderEPKhS1_
	jsr         __incsp4
	.loc 11 651 1
	lda         __b3
	jsr         __pusha
	jsr         _ZN5Title5tableEDU8_
	jsr         __incsp2
._ZN5Title4showEv_label_474:
	ldx          #10
	jsr          __var_addr_i0			// frames
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN5Title4showEv_label_329
._ZN5Title4showEv_label_482:
	.loc 11 654 1
	lda          #1
	sta         __b0
	ldx          #19
	lda          #__b0
	jsr         __load_result_value1
	ldy          #21
	jmp          __leave
.func_end__ZN5Title4showEv:
	.size _ZN5Title4showEv, .func_end__ZN5Title4showEv-_ZN5Title4showEv

	.section ".text._ZN4Game9add_scoreEDU16_", "ax", @progbits
	.local  _ZN4Game9add_scoreEDU16_
	.type _ZN4Game9add_scoreEDU16_, @function

_ZN4Game9add_scoreEDU16_:
	ldx          #9
	jsr          __enter_leaf
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// points
	.loc 11 660 1
	lda         #%lo(score)
	sta         __i0
	lda         #%hi(score)
	sta         __i0+1
	clc         
	ldy          #0
	lda         (__i0), Y
	adc         __i4
	sta         __i1
	iny         
	lda         (__i0), Y
	adc         __i4+1
	sta         __i1+1
	lda         __i1
	sta         score+0
	lda         __i1+1
	sta         score+1
	.loc 11 661 1
	lda          #1
	sta         hud_dirty+0
	ldy          #12
	jmp          __leave_leaf_void
.func_end__ZN4Game9add_scoreEDU16_:
	.size _ZN4Game9add_scoreEDU16_, .func_end__ZN4Game9add_scoreEDU16_-_ZN4Game9add_scoreEDU16_

	.section ".text._ZN4Game7presentEv", "ax", @progbits
	.local  _ZN4Game7presentEv
	.type _ZN4Game7presentEv, @function

_ZN4Game7presentEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 665 1
	jsr         hud_digits
	.loc 11 666 1
	lda          #0
	sta         hud_dirty+0
	ldy          #14
	jmp          __leave_void_nomask
.func_end__ZN4Game7presentEv:
	.size _ZN4Game7presentEv, .func_end__ZN4Game7presentEv-_ZN4Game7presentEv

	.section ".text._ZN4Game11show_cannonEPKh", "ax", @progbits
	.local  _ZN4Game11show_cannonEPKh
	.type _ZN4Game11show_cannonEPKh, @function

_ZN4Game11show_cannonEPKh:
	ldx          #11
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// image
	.loc 11 670 1
	lda         __i4
	sta         fx_src+0
	lda         __i4+1
	sta         fx_src+1
	.loc 11 671 1
	jsr         cannon_image
	ldy          #14
	jmp          __leave_void
.func_end__ZN4Game11show_cannonEPKh:
	.size _ZN4Game11show_cannonEPKh, .func_end__ZN4Game11show_cannonEPKh-_ZN4Game11show_cannonEPKh

	.section ".text._ZN4Game12draw_bunkersEv", "ax", @progbits
	.local  _ZN4Game12draw_bunkersEv
	.type _ZN4Game12draw_bunkersEv, @function

_ZN4Game12draw_bunkersEv:
	ldx          #12
	jsr          __enter
	.byte        0x20,0x00,0x00		// Save mask i:0 b:1 l:0 x:0 f:0 
	.loc 11 676 28
	lda          #8
	sta         __b2
	.loc 11 677 25
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #4
	jsr         __set_var_value1
._ZN4Game12draw_bunkersEv_label_37:
	ldx          #4
	jsr          __var_value1_b0			// i
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #4
	lda         __i0+1
	sbc          #0
	bvc         ._ZN4Game12draw_bunkersEv_label_48
	eor          #128
._ZN4Game12draw_bunkersEv_label_48:
	bpl         ._ZN4Game12draw_bunkersEv_label_108
	.loc 11 678 1
	lda         __b2
	sta         fx_col+0
	.loc 11 679 1
	lda          #22
	sta         fx_row+0
	.loc 11 680 1
	lda         #%lo(k_bunker_top)
	sta         fx_src+0
	lda         #%hi(k_bunker_top)
	sta         fx_src+1
	.loc 11 681 1
	lda          #48
	sta         fx_len+0
	.loc 11 682 1
	jsr         fx_cell
	.loc 11 683 1
	lda         __b2
	sta         fx_col+0
	.loc 11 684 1
	lda          #23
	sta         fx_row+0
	.loc 11 685 1
	lda         #%lo(k_bunker_base)
	sta         fx_src+0
	lda         #%hi(k_bunker_base)
	sta         fx_src+1
	.loc 11 686 1
	lda          #48
	sta         fx_len+0
	.loc 11 687 1
	jsr         fx_cell
	.loc 11 688 1
	clc         
	lda         __b2
	adc          #18
	sta         __b2
	ldx          #4
	jsr          __var_addr_i0			// i
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN4Game12draw_bunkersEv_label_37
._ZN4Game12draw_bunkersEv_label_108:
	ldy          #15
	jmp          __leave_void
.func_end__ZN4Game12draw_bunkersEv:
	.size _ZN4Game12draw_bunkersEv, .func_end__ZN4Game12draw_bunkersEv-_ZN4Game12draw_bunkersEv

	.section ".text._ZN4Game6deployEv", "ax", @progbits
	.local  _ZN4Game6deployEv
	.type _ZN4Game6deployEv, @function

_ZN4Game6deployEv:
	ldx          #15
	jsr          __enter
	.byte        0x20,0x00,0x00		// Save mask i:0 b:1 l:0 x:0 f:0 
	.loc 11 693 25
	lda         wave+0
	sta         __i0
	lda          #0
	sta         __i0+1
	sec         
	lda         __i0
	sbc          #1
	sta         __i1
	lda         __i0+1
	sbc          #0
	sta         __i1+1
	and          #128
	ora         __i1
	sta         __b0
	sta         __b2
	.loc 11 694 15
	lda         __b0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda          #5
	cmp         __i0
	lda          #0
	sbc         __i0+1
	bvc         ._ZN4Game6deployEv_label_81
	eor          #128
._ZN4Game6deployEv_label_81:
	bpl         ._ZN4Game6deployEv_label_92
	.loc 11 695 1
	lda          #5
	sta         __b2
._ZN4Game6deployEv_label_92:
	.loc 11 697 1
	lda          #2
	sta         phase+0
	.loc 11 698 1
	lda          #0
	sta         ufo_on+0
	.loc 11 699 1
	jsr         _ZN6Volley5resetEv
	.loc 11 700 1
	lda          #0
	sta         boom_t+0
	.loc 11 701 1
	lda         __b2
	sta         __i0
	lda          #0
	sta         __i0+1
	clc         
	lda         __i0
	adc          #6
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	lda         __i1
	sta         fl_row+0
	.loc 11 702 1
	jsr         _ZN5Fleet5resetEv
	.loc 11 703 1
	lda          #60
	sta         bomb_t+0
	.loc 11 704 1
	lda          #232
	sta         ufo_wait+0
	lda          #3
	sta         ufo_wait+1
	.loc 11 705 1
	jsr         cls
	.loc 11 706 1
	lda          #0
	jsr         __pusha
	jsr         cursor
	jsr         __incsp2
	.loc 11 707 1
	lda          #0
	jsr         __pusha
	lda          #0
	jsr         __pusha
	lda          #126
	jsr         __pusha
	ldx          #7
	lda          #__i0
	jsr          __var_addr_push_i0
	jsr         _ZN3bbc6osbyteENS_14osbyte_commandEhh
	ldx          #__i0
	jsr         __pullreg2
	jsr         __incsp6
	.loc 11 708 1
	ldx          #1
	jsr         __pushxy0
	ldx          #2
	jsr         __pushxy0
	ldx          #64
	ldy          #1
	jsr         __pushxy
	ldx          #24
	jsr         __pushxy0
	ldx          #0
	jsr         __pushxy0
	jsr         _ZN6Screen4fillEiiiii
	jsr         __incsp10
	.loc 11 709 1
	ldx          #1
	jsr         __pushxy0
	ldx          #2
	jsr         __pushxy0
	ldx          #64
	ldy          #1
	jsr         __pushxy
	ldx          #232
	jsr         __pushxy0
	ldx          #0
	jsr         __pushxy0
	jsr         _ZN6Screen4fillEiiiii
	jsr         __incsp10
	.loc 11 710 1
	jsr         _ZN4Game12draw_bunkersEv
	.loc 11 711 1
	jsr         _ZN5Fleet4drawEv
	.loc 11 712 1
	jsr         cannon_draw
	.loc 11 713 1
	jsr         _ZN3Hud6labelsEv
	.loc 11 714 1
	ldy          #18
	jsr          __leave_void
	jmp         _ZN4Game7presentEv
.func_end__ZN4Game6deployEv:
	.size _ZN4Game6deployEv, .func_end__ZN4Game6deployEv-_ZN4Game6deployEv

	.section ".text._ZN4Game10clear_boomEv", "ax", @progbits
	.local  _ZN4Game10clear_boomEv
	.type _ZN4Game10clear_boomEv, @function

_ZN4Game10clear_boomEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 718 18
	lda         boom_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	bne         ._ZN4Game10clear_boomEv_label_28
	.loc 11 719 1
	ldy          #14
	jmp          __leave_void_nomask
._ZN4Game10clear_boomEv_label_28:
	.loc 11 721 1
	lda          #0
	sta         boom_t+0
	.loc 11 722 1
	lda         boom_col+0
	sta         fx_col+0
	.loc 11 723 1
	lda         boom_row+0
	sta         fx_row+0
	.loc 11 724 1
	lda          #32
	sta         fx_len+0
	.loc 11 725 1
	ldy          #14
	jsr          __leave_void_nomask
	jmp         fx_wipe
.func_end__ZN4Game10clear_boomEv:
	.size _ZN4Game10clear_boomEv, .func_end__ZN4Game10clear_boomEv-_ZN4Game10clear_boomEv

	.section ".text._ZN4Game11kill_playerEv", "ax", @progbits
	.local  _ZN4Game11kill_playerEv
	.type _ZN4Game11kill_playerEv, @function

_ZN4Game11kill_playerEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 729 25
	lda         phase+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #2
	bne         ._ZN4Game11kill_playerEv_label_26
	lda         __i0+1
	beq         ._ZN4Game11kill_playerEv_label_38
._ZN4Game11kill_playerEv_label_26:
	.loc 11 730 1
	ldy          #14
	jmp          __leave_void_nomask
._ZN4Game11kill_playerEv_label_38:
	.loc 11 732 1
	jsr         _ZN6Volley5clearEv
	.loc 11 733 1
	jsr         _ZN4Game10clear_boomEv
	.loc 11 734 1
	lda          #3
	sta         phase+0
	.loc 11 735 1
	lda          #100
	sta         death_t+0
	.loc 11 736 16
	lda         lives+0
	sta         __i0
	lda          #0
	sta         __i0+1
	cmp         __i0
	sbc         __i0+1
	bvc         ._ZN4Game11kill_playerEv_label_56
	eor          #128
._ZN4Game11kill_playerEv_label_56:
	bpl         ._ZN4Game11kill_playerEv_label_76
	.loc 11 737 1
	lda         #%lo(lives)
	sta         __i0
	lda         #%hi(lives)
	sta         __i0+1
	lda          #__i0
	jsr         __dec1
._ZN4Game11kill_playerEv_label_76:
	.loc 11 739 1
	lda          #1
	sta         hud_dirty+0
	.loc 11 740 1
	ldx         #%lo(k_blast)
	ldy         #%hi(k_blast)
	jsr         __pushxy
	jsr         _ZN4Game11show_cannonEPKh
	jsr         __incsp2
	.loc 11 741 1
	jsr         sound_ufo_off
	.loc 11 742 1
	ldy          #14
	jsr          __leave_void_nomask
	jmp         sound_death
.func_end__ZN4Game11kill_playerEv:
	.size _ZN4Game11kill_playerEv, .func_end__ZN4Game11kill_playerEv-_ZN4Game11kill_playerEv

	.section ".text._ZN4Game5dyingEv", "ax", @progbits
	.local  _ZN4Game5dyingEv
	.type _ZN4Game5dyingEv, @function

_ZN4Game5dyingEv:
	ldx          #11
	jsr          __enter
	.byte        0x02,0x00,0x00		// Save mask i:2 b:0 l:0 x:0 f:0 
	.loc 11 746 25
	lda         death_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	and          #7
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	bne         ._ZN4Game5dyingEv_label_92
	.loc 11 747 1
	lda         death_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	and          #8
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	beq         ._ZN4Game5dyingEv_label_82
	lda         #%lo(k_cannon_red)
	sta         __i4
	lda         #%hi(k_cannon_red)
	sta         __i4+1
	jmp         ._ZN4Game5dyingEv_label_87
._ZN4Game5dyingEv_label_82:
	lda         #%lo(k_blast)
	sta         __i4
	lda         #%hi(k_blast)
	sta         __i4+1
._ZN4Game5dyingEv_label_87:
	jsr         __pushi4
	jsr         _ZN4Game11show_cannonEPKh
	jsr         __incsp2
._ZN4Game5dyingEv_label_92:
	.loc 11 749 18
	lda         death_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	cmp         __i0
	sbc         __i0+1
	bvc         ._ZN4Game5dyingEv_label_100
	eor          #128
._ZN4Game5dyingEv_label_100:
	bpl         ._ZN4Game5dyingEv_label_120
	.loc 11 750 1
	lda         #%lo(death_t)
	sta         __i0
	lda         #%hi(death_t)
	sta         __i0+1
	lda          #__i0
	jsr         __dec1
._ZN4Game5dyingEv_label_120:
	.loc 11 752 19
	lda         death_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	beq         ._ZN4Game5dyingEv_label_136
	.loc 11 753 1
._ZN4Game5dyingEv_label_133:
	ldy          #14
	jmp          __leave_void
._ZN4Game5dyingEv_label_136:
	.loc 11 755 1
	jsr         cannon_erase
	.loc 11 756 17
	lda         lives+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	bne         ._ZN4Game5dyingEv_label_216
	.loc 11 757 1
	lda          #5
	sta         phase+0
	.loc 11 758 1
	lda          #100
	sta         over_t+0
	.loc 11 759 1
	lda         #%lo(landed)
	sta         __i0
	lda         #%hi(landed)
	sta         __i0+1
	ldy          #0
	lda         (__i0), Y
	beq         ._ZN4Game5dyingEv_label_180
	lda         #%lo(.str.280)
	sta         __i0
	lda         #%hi(.str.280)
	sta         __i0+1
	lda         __i0
	sta         __i5
	lda         __i0+1
	sta         __i5+1
	jmp         ._ZN4Game5dyingEv_label_193
._ZN4Game5dyingEv_label_180:
	lda         #%lo(.str.281)
	sta         __i0
	lda         #%hi(.str.281)
	sta         __i0+1
	lda         __i0
	sta         __i5
	lda         __i0+1
	sta         __i5+1
._ZN4Game5dyingEv_label_193:
	lda          #12
	jsr         __pusha
	lda          #2
	jsr         __pusha
	jsr         __pushi5
	jsr         _ZN3Hud6bannerEPKcDU8_DU8_
	jsr         __incsp6
	.loc 11 760 1
	ldx         #%lo(.str.282)
	ldy         #%hi(.str.282)
	jsr         __pushxy
	lda          #3
	jsr         __pusha
	lda          #15
	jsr         __pusha
	jsr         _ZN4Text6centreEDU8_DU8_PKc
	jsr         __incsp6
	.loc 11 761 1
	jmp         ._ZN4Game5dyingEv_label_133
._ZN4Game5dyingEv_label_216:
	.loc 11 763 1
	lda          #152
	sta         cannon_x+0
	lda          #0
	sta         cannon_x+1
	.loc 11 764 1
	jsr         _ZN6Volley5resetEv
	.loc 11 765 1
	lda          #2
	sta         phase+0
	.loc 11 766 1
	jsr         cannon_draw
	.loc 11 767 13
	lda         #%lo(ufo_on)
	sta         __i0
	lda         #%hi(ufo_on)
	sta         __i0+1
	ldy          #0
	lda         (__i0), Y
	beq         ._ZN4Game5dyingEv_label_243
	.loc 11 768 1
	jsr         sound_ufo
._ZN4Game5dyingEv_label_243:
	jmp         ._ZN4Game5dyingEv_label_133
.func_end__ZN4Game5dyingEv:
	.size _ZN4Game5dyingEv, .func_end__ZN4Game5dyingEv-_ZN4Game5dyingEv

	.section ".text._ZN4Game9alien_hitEv", "ax", @progbits
	.local  _ZN4Game9alien_hitEv
	.type _ZN4Game9alien_hitEv, @function

_ZN4Game9alien_hitEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 773 49
	.loc 11 774 1
	lda         #%lo(.local.points.13005)
	sta         __i0
	lda         #%hi(.local.points.13005)
	sta         __i0+1
	lda         #%lo(shot_hit_rank)
	sta         __i1
	lda         #%hi(shot_hit_rank)
	sta         __i1+1
	ldy          #0
	lda         (__i1), Y
	sta         __i3
	tya         
	sta         __i3+1
	clc         
	lda         __i0
	adc         __i3
	sta         __i2
	lda         __i0+1
	adc         __i3+1
	sta         __i2+1
	lda         (__i2), Y
	sta         __i0
	tya         
	sta         __i0+1
	jsr         __pushi0
	jsr         _ZN4Game9add_scoreEDU16_
	jsr         __incsp2
	.loc 11 775 1
	jsr         _ZN4Game10clear_boomEv
	.loc 11 776 1
	lda         shot_hit_col+0
	sta         __b0
	sta         boom_col+0
	.loc 11 777 1
	lda         shot_hit_row+0
	sta         __b1
	sta         boom_row+0
	.loc 11 778 1
	lda          #12
	sta         boom_t+0
	.loc 11 779 1
	lda         __b0
	sta         fx_col+0
	.loc 11 780 1
	lda         __b1
	sta         fx_row+0
	.loc 11 781 1
	lda         #%lo(k_boom)
	sta         fx_src+0
	lda         #%hi(k_boom)
	sta         fx_src+1
	.loc 11 782 1
	lda          #32
	sta         fx_len+0
	.loc 11 783 1
	jsr         fx_cell
	.loc 11 784 1
	jsr         sound_boom
	.loc 11 785 1
	jsr         fleet_bounds
	.loc 11 786 17
	lda         alive+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	bne         ._ZN4Game9alien_hitEv_label_146
	.loc 11 787 1
	lda          #4
	sta         phase+0
	.loc 11 788 1
	lda          #100
	sta         wave_t+0
	.loc 11 789 1
	ldy          #14
	jsr          __leave_void_nomask
	jmp         sound_ufo_off
._ZN4Game9alien_hitEv_label_146:
	ldy          #14
	jmp          __leave_void_nomask
.func_end__ZN4Game9alien_hitEv:
	.size _ZN4Game9alien_hitEv, .func_end__ZN4Game9alien_hitEv-_ZN4Game9alien_hitEv

	.section ".text._ZN4Game11launch_bombEv", "ax", @progbits
	.local  _ZN4Game11launch_bombEv
	.type _ZN4Game11launch_bombEv, @function

_ZN4Game11launch_bombEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 794 1
	lda          #50
	sta         bomb_t+0
	.loc 11 795 17
	lda         alive+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #16
	lda         __i0+1
	sbc          #0
	bvc         ._ZN4Game11launch_bombEv_label_28
	eor          #128
._ZN4Game11launch_bombEv_label_28:
	bpl         ._ZN4Game11launch_bombEv_label_40
	.loc 11 796 1
	lda          #30
	sta         bomb_t+0
._ZN4Game11launch_bombEv_label_40:
	.loc 11 798 15
	lda         wave+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda          #2
	cmp         __i0
	lda          #0
	sbc         __i0+1
	bvc         ._ZN4Game11launch_bombEv_label_48
	eor          #128
._ZN4Game11launch_bombEv_label_48:
	bpl         ._ZN4Game11launch_bombEv_label_74
	.loc 11 799 1
	lda         #%lo(bomb_t)
	sta         __i0
	lda         #%hi(bomb_t)
	sta         __i0+1
	sec         
	ldy          #0
	lda         (__i0), Y
	sbc          #10
	sta         bomb_t+0
._ZN4Game11launch_bombEv_label_74:
	.loc 11 802 1
	ldx         #__i0
	ldy          #0
	jsr         _Z8rng_nextv
	lda         __i0+1
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	and          #15
	sta         __i0
	lda          #0
	sta         __i0+1
	and          #128
	ora         __i0
	sta         drop_col+0
	.loc 11 803 1
	ldy          #14
	jsr          __leave_void_nomask
	jmp         bomb_drop
.func_end__ZN4Game11launch_bombEv:
	.size _ZN4Game11launch_bombEv, .func_end__ZN4Game11launch_bombEv-_ZN4Game11launch_bombEv

	.section ".text._ZN4Game10launch_ufoEv", "ax", @progbits
	.local  _ZN4Game10launch_ufoEv
	.type _ZN4Game10launch_ufoEv, @function

_ZN4Game10launch_ufoEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 808 1
	lda          #232
	sta         ufo_wait+0
	lda          #3
	sta         ufo_wait+1
	.loc 11 809 33
	ldx         #__i0
	ldy          #0
	jsr         _Z8rng_nextv
	lda          #0
	sta         __i1
	lda         __i0+1
	and          #128
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	beq         ._ZN4Game10launch_ufoEv_label_49
	.loc 11 810 1
	lda          #255
	sta         ufo_dir+0
	.loc 11 811 1
	lda          #44
	sta         ufo_x+0
	lda          #1
	sta         ufo_x+1
	jmp         ._ZN4Game10launch_ufoEv_label_58
._ZN4Game10launch_ufoEv_label_49:
	.loc 11 813 1
	lda          #1
	sta         ufo_dir+0
	.loc 11 814 1
	lda          #4
	sta         ufo_x+0
	lda          #0
	sta         ufo_x+1
._ZN4Game10launch_ufoEv_label_58:
	.loc 11 816 1
	lda          #1
	sta         ufo_on+0
	.loc 11 817 1
	jsr         ufo_draw
	.loc 11 818 1
	ldy          #14
	jsr          __leave_void_nomask
	jmp         sound_ufo
.func_end__ZN4Game10launch_ufoEv:
	.size _ZN4Game10launch_ufoEv, .func_end__ZN4Game10launch_ufoEv-_ZN4Game10launch_ufoEv

	.section ".text._ZN4Game11beat_playerEv", "ax", @progbits
	.global _ZN4Game11beat_playerEv
	.type _ZN4Game11beat_playerEv, @function

_ZN4Game11beat_playerEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 822 25
	lda         phase+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #2
	bne         ._ZN4Game11beat_playerEv_label_26
	lda         __i0+1
	bne         ._ZN4Game11beat_playerEv_label_26
	.loc 11 823 1
	ldy          #14
	jsr          __leave_void_nomask
	jmp         player_step
._ZN4Game11beat_playerEv_label_26:
	ldy          #14
	jmp          __leave_void_nomask
.func_end__ZN4Game11beat_playerEv:
	.size _ZN4Game11beat_playerEv, .func_end__ZN4Game11beat_playerEv-_ZN4Game11beat_playerEv

	.section ".text._ZN4Game10beat_laserEv", "ax", @progbits
	.global _ZN4Game10beat_laserEv
	.type _ZN4Game10beat_laserEv, @function

_ZN4Game10beat_laserEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 828 25
	lda         phase+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #2
	bne         ._ZN4Game10beat_laserEv_label_22
	lda         __i0+1
	beq         ._ZN4Game10beat_laserEv_label_34
._ZN4Game10beat_laserEv_label_22:
	.loc 11 829 1
._ZN4Game10beat_laserEv_label_31:
	ldy          #14
	jmp          __leave_void_nomask
._ZN4Game10beat_laserEv_label_34:
	.loc 11 831 1
	jsr         shot_step
	.loc 11 832 30
	lda         shot_event+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #1
	bne         ._ZN4Game10beat_laserEv_label_55
	lda         __i0+1
	bne         ._ZN4Game10beat_laserEv_label_55
	.loc 11 833 1
	jsr         _ZN4Game9alien_hitEv
	jmp         ._ZN4Game10beat_laserEv_label_82
._ZN4Game10beat_laserEv_label_55:
	.loc 11 834 35
	lda         shot_event+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #2
	bne         ._ZN4Game10beat_laserEv_label_81
	lda         __i0+1
	bne         ._ZN4Game10beat_laserEv_label_81
	.loc 11 835 1
	ldx          #100
	jsr         __pushxy0
	jsr         _ZN4Game9add_scoreEDU16_
	jsr         __incsp2
	.loc 11 836 1
	jsr         sound_ufo_boom
._ZN4Game10beat_laserEv_label_81:
._ZN4Game10beat_laserEv_label_82:
	jmp         ._ZN4Game10beat_laserEv_label_31
.func_end__ZN4Game10beat_laserEv:
	.size _ZN4Game10beat_laserEv, .func_end__ZN4Game10beat_laserEv-_ZN4Game10beat_laserEv

	.section ".text._ZN4Game12beat_hazardsEv", "ax", @progbits
	.global _ZN4Game12beat_hazardsEv
	.type _ZN4Game12beat_hazardsEv, @function

_ZN4Game12beat_hazardsEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 841 25
	lda         phase+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #2
	bne         ._ZN4Game12beat_hazardsEv_label_21
	lda         __i0+1
	beq         ._ZN4Game12beat_hazardsEv_label_33
._ZN4Game12beat_hazardsEv_label_21:
	.loc 11 842 1
._ZN4Game12beat_hazardsEv_label_30:
	ldy          #14
	jmp          __leave_void_nomask
._ZN4Game12beat_hazardsEv_label_33:
	.loc 11 844 1
	jsr         bombs_step
	.loc 11 845 15
	lda         #%lo(bomb_hit)
	sta         __i0
	lda         #%hi(bomb_hit)
	sta         __i0+1
	ldy          #0
	lda         (__i0), Y
	beq         ._ZN4Game12beat_hazardsEv_label_52
	.loc 11 846 1
	jsr         _ZN4Game11kill_playerEv
	.loc 11 847 1
	jmp         ._ZN4Game12beat_hazardsEv_label_30
._ZN4Game12beat_hazardsEv_label_52:
	.loc 11 849 1
	jsr         ufo_step
	.loc 11 850 18
	lda         boom_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #1
	bne         ._ZN4Game12beat_hazardsEv_label_73
	lda         __i0+1
	bne         ._ZN4Game12beat_hazardsEv_label_73
	.loc 11 851 1
	jsr         _ZN4Game10clear_boomEv
	jmp         ._ZN4Game12beat_hazardsEv_label_102
._ZN4Game12beat_hazardsEv_label_73:
	.loc 11 852 24
	lda         boom_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda          #1
	cmp         __i0
	lda          #0
	sbc         __i0+1
	bvc         ._ZN4Game12beat_hazardsEv_label_81
	eor          #128
._ZN4Game12beat_hazardsEv_label_81:
	bpl         ._ZN4Game12beat_hazardsEv_label_101
	.loc 11 853 1
	lda         #%lo(boom_t)
	sta         __i0
	lda         #%hi(boom_t)
	sta         __i0+1
	lda          #__i0
	jsr         __dec1
._ZN4Game12beat_hazardsEv_label_101:
._ZN4Game12beat_hazardsEv_label_102:
	jmp         ._ZN4Game12beat_hazardsEv_label_30
.func_end__ZN4Game12beat_hazardsEv:
	.size _ZN4Game12beat_hazardsEv, .func_end__ZN4Game12beat_hazardsEv-_ZN4Game12beat_hazardsEv

	.section ".text._ZN4Game10beat_fleetEv", "ax", @progbits
	.global _ZN4Game10beat_fleetEv
	.type _ZN4Game10beat_fleetEv, @function

_ZN4Game10beat_fleetEv:
	ldx          #11
	jsr          __enter_nomask
	.loc 11 858 25
	lda         phase+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #2
	bne         ._ZN4Game10beat_fleetEv_label_26
	lda         __i0+1
	beq         ._ZN4Game10beat_fleetEv_label_38
._ZN4Game10beat_fleetEv_label_26:
	.loc 11 859 1
._ZN4Game10beat_fleetEv_label_35:
	ldy          #14
	jmp          __leave_void_nomask
._ZN4Game10beat_fleetEv_label_38:
	.loc 11 861 1
	jsr         fleet_march
	.loc 11 862 16
	lda         #%lo(fl_landed)
	sta         __i0
	lda         #%hi(fl_landed)
	sta         __i0+1
	ldy          #0
	lda         (__i0), Y
	beq         ._ZN4Game10beat_fleetEv_label_63
	.loc 11 863 1
	lda          #1
	sta         landed+0
	.loc 11 864 1
	lda          #0
	sta         lives+0
	.loc 11 865 1
	jsr         _ZN4Game11kill_playerEv
	.loc 11 866 1
	jmp         ._ZN4Game10beat_fleetEv_label_35
._ZN4Game10beat_fleetEv_label_63:
	.loc 11 868 17
	lda         bomb_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	cmp         __i0
	sbc         __i0+1
	bvc         ._ZN4Game10beat_fleetEv_label_71
	eor          #128
._ZN4Game10beat_fleetEv_label_71:
	bpl         ._ZN4Game10beat_fleetEv_label_92
	.loc 11 869 1
	lda         #%lo(bomb_t)
	sta         __i0
	lda         #%hi(bomb_t)
	sta         __i0+1
	lda          #__i0
	jsr         __dec1
	jmp         ._ZN4Game10beat_fleetEv_label_95
._ZN4Game10beat_fleetEv_label_92:
	.loc 11 871 1
	jsr         _ZN4Game11launch_bombEv
._ZN4Game10beat_fleetEv_label_95:
	.loc 11 873 14
	lda         #%lo(ufo_on)
	sta         __i0
	lda         #%hi(ufo_on)
	sta         __i0+1
	ldx          #1
	ldy          #0
	lda         (__i0), Y
	bne         ._ZN4Game10beat_fleetEv_label_107
	dex         
._ZN4Game10beat_fleetEv_label_107:
	txa         
	cmp          #0
	beq         ._ZN4Game10beat_fleetEv_label_118
	lda          #255
._ZN4Game10beat_fleetEv_label_118:
	clc         
	adc          #1
	cmp          #0
	beq         ._ZN4Game10beat_fleetEv_label_165
	.loc 11 874 19
	lda         #%lo(ufo_wait)
	sta         __i0
	lda         #%hi(ufo_wait)
	sta         __i0+1
	ldy          #0
	tya         
	cmp         (__i0), Y
	iny         
	sbc         (__i0), Y
	bvc         ._ZN4Game10beat_fleetEv_label_139
	eor          #128
._ZN4Game10beat_fleetEv_label_139:
	bpl         ._ZN4Game10beat_fleetEv_label_161
	.loc 11 875 1
	lda         #%lo(ufo_wait)
	sta         __i0
	lda         #%hi(ufo_wait)
	sta         __i0+1
	lda          #__i0
	jsr         __dec21
	jmp         ._ZN4Game10beat_fleetEv_label_164
._ZN4Game10beat_fleetEv_label_161:
	.loc 11 877 1
	jsr         _ZN4Game10launch_ufoEv
._ZN4Game10beat_fleetEv_label_164:
._ZN4Game10beat_fleetEv_label_165:
	jmp         ._ZN4Game10beat_fleetEv_label_35
.func_end__ZN4Game10beat_fleetEv:
	.size _ZN4Game10beat_fleetEv, .func_end__ZN4Game10beat_fleetEv-_ZN4Game10beat_fleetEv

	.section ".text._ZN4Game10play_frameEv", "ax", @progbits
	.local  _ZN4Game10play_frameEv
	.type _ZN4Game10play_frameEv, @function

_ZN4Game10play_frameEv:
	ldx          #27
	jsr          __enter
	.byte        0x03,0x00,0x00		// Save mask i:3 b:0 l:0 x:0 f:0 
	.loc 11 883 14
	lda         #%lo(jobs_ok)
	sta         __i0
	lda         #%hi(jobs_ok)
	sta         __i0+1
	ldy          #0
	lda         (__i0), Y
	bne         ._ZN4Game10play_frameEv_label_758
	jmp         ._ZN4Game10play_frameEv_label_747
._ZN4Game10play_frameEv_label_758:
	.loc 11 884 1
	.loc 11 884 22
	lda         #%lo(player_job)
	sta         __i0
	lda         #%hi(player_job)
	sta         __i0+1
	clc         
	lda         __i0
	adc          #0
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	lda          #__i1
	ldx          #19
	jsr         __set_var_value2
	.loc 3 160 26
	ldx          #19
	jsr          __var_value2_i0			// this
	ldy          #0
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	bne         ._ZN4Game10play_frameEv_label_97
	.loc 3 161 1
	jmp         ._ZN4Game10play_frameEv_label_225
._ZN4Game10play_frameEv_label_97:
	.loc 3 163 69
	ldx          #19
	jsr          __var_value2_i0			// this
	ldy          #0
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	lda         __i1
	sta         __i4
	lda         __i1+1
	sta         __i4+1
	.loc 3 164 51
	ldy          #2
	lda         (__i1), Y
	beq         ._ZN4Game10play_frameEv_label_129
	lda          #255
._ZN4Game10play_frameEv_label_129:
	clc         
	adc          #1
	sta         __b1
	ldx          #5
	jsr          __var_addr_i6			// __invented__1703
	lda         __b1
	ldy          #0
	sta         (__i6), Y
	cmp          #0
	beq         ._ZN4Game10play_frameEv_label_182
	ldy          #3
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	ldx          #1
	lda         __i0
	ora         __i0+1
	bne         ._ZN4Game10play_frameEv_label_165
	dex         
._ZN4Game10play_frameEv_label_165:
	txa         
	ldy          #0
	sta         (__i6), Y
._ZN4Game10play_frameEv_label_182:
	ldx          #5
	jsr          __var_value1_b0			// __invented__1703
	cmp          #0
	beq         ._ZN4Game10play_frameEv_label_224
	.loc 3 165 1
	ldy          #3
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	ldx          #19
	jsr          __var_value2_i1			// this
	ldy          #0
	lda         (__i1), Y
	sta         __i2
	iny         
	lda         (__i1), Y
	sta         __i2+1
	jsr         __pushi2
	jsr          __jmp_i0
	jsr         __incsp2
._ZN4Game10play_frameEv_label_224:
._ZN4Game10play_frameEv_label_225:
	.loc 11 884 1
	.loc 11 885 1
	.loc 11 885 21
	lda         #%lo(laser_job)
	sta         __i0
	lda         #%hi(laser_job)
	sta         __i0+1
	clc         
	lda         __i0
	adc          #0
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	lda         __i1
	sta         __i5
	lda         __i1+1
	sta         __i5+1
	.loc 3 160 26
	ldy          #0
	lda         (__i5), Y
	sta         __i0
	iny         
	lda         (__i5), Y
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	bne         ._ZN4Game10play_frameEv_label_266
	.loc 3 161 1
	jmp         ._ZN4Game10play_frameEv_label_389
._ZN4Game10play_frameEv_label_266:
	.loc 3 163 69
	ldy          #0
	lda         (__i5), Y
	sta         __i0
	iny         
	lda         (__i5), Y
	sta         __i0+1
	lda          #__i0
	ldx          #7
	jsr         __set_var_value2
	.loc 3 164 51
	ldy          #2
	lda         (__i0), Y
	beq         ._ZN4Game10play_frameEv_label_293
	lda          #255
._ZN4Game10play_frameEv_label_293:
	clc         
	adc          #1
	sta         __b1
	ldx          #8
	jsr          __var_addr_i6			// __invented__1704
	lda         __b1
	ldy          #0
	sta         (__i6), Y
	cmp          #0
	beq         ._ZN4Game10play_frameEv_label_347
	ldx          #7
	jsr          __var_value2_i0			// frame
	ldy          #3
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	ldx          #1
	lda         __i1
	ora         __i1+1
	bne         ._ZN4Game10play_frameEv_label_330
	dex         
._ZN4Game10play_frameEv_label_330:
	txa         
	ldy          #0
	sta         (__i6), Y
._ZN4Game10play_frameEv_label_347:
	ldx          #8
	jsr          __var_value1_b0			// __invented__1704
	cmp          #0
	beq         ._ZN4Game10play_frameEv_label_388
	.loc 3 165 1
	ldx          #7
	jsr          __var_value2_i0			// frame
	ldy          #3
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	ldy          #0
	lda         (__i5), Y
	sta         __i0
	iny         
	lda         (__i5), Y
	sta         __i0+1
	jsr         __pushi0
	jsr          __jmp_i1
	jsr         __incsp2
._ZN4Game10play_frameEv_label_388:
._ZN4Game10play_frameEv_label_389:
	.loc 11 885 1
	.loc 11 886 1
	.loc 11 886 22
	lda         #%lo(hazard_job)
	sta         __i0
	lda         #%hi(hazard_job)
	sta         __i0+1
	clc         
	lda         __i0
	adc          #0
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	lda          #__i1
	ldx          #10
	jsr         __set_var_value2
	.loc 3 160 26
	ldx          #10
	jsr          __var_value2_i0			// this
	ldy          #0
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	bne         ._ZN4Game10play_frameEv_label_434
	.loc 3 161 1
	jmp         ._ZN4Game10play_frameEv_label_565
._ZN4Game10play_frameEv_label_434:
	.loc 3 163 69
	ldx          #10
	jsr          __var_value2_i0			// this
	ldy          #0
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	lda          #__i1
	ldx          #12
	jsr         __set_var_value2
	.loc 3 164 51
	ldy          #2
	lda         (__i1), Y
	beq         ._ZN4Game10play_frameEv_label_465
	lda          #255
._ZN4Game10play_frameEv_label_465:
	clc         
	adc          #1
	sta         __b1
	ldx          #13
	jsr          __var_addr_i6			// __invented__1705
	lda         __b1
	ldy          #0
	sta         (__i6), Y
	cmp          #0
	beq         ._ZN4Game10play_frameEv_label_519
	ldx          #12
	jsr          __var_value2_i0			// frame
	ldy          #3
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	ldx          #1
	lda         __i1
	ora         __i1+1
	bne         ._ZN4Game10play_frameEv_label_502
	dex         
._ZN4Game10play_frameEv_label_502:
	txa         
	ldy          #0
	sta         (__i6), Y
._ZN4Game10play_frameEv_label_519:
	ldx          #13
	jsr          __var_value1_b0			// __invented__1705
	cmp          #0
	beq         ._ZN4Game10play_frameEv_label_564
	.loc 3 165 1
	ldx          #12
	jsr          __var_value2_i0			// frame
	ldy          #3
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	ldx          #10
	jsr          __var_value2_i0			// this
	ldy          #0
	lda         (__i0), Y
	sta         __i2
	iny         
	lda         (__i0), Y
	sta         __i2+1
	jsr         __pushi2
	jsr          __jmp_i1
	jsr         __incsp2
._ZN4Game10play_frameEv_label_564:
._ZN4Game10play_frameEv_label_565:
	.loc 11 886 1
	.loc 11 887 1
	.loc 11 887 21
	lda         #%lo(fleet_job)
	sta         __i0
	lda         #%hi(fleet_job)
	sta         __i0+1
	clc         
	lda         __i0
	adc          #0
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	lda          #__i1
	ldx          #15
	jsr         __set_var_value2
	.loc 3 160 26
	ldx          #15
	jsr          __var_value2_i0			// this
	ldy          #0
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	bne         ._ZN4Game10play_frameEv_label_610
	.loc 3 161 1
	jmp         ._ZN4Game10play_frameEv_label_741
._ZN4Game10play_frameEv_label_610:
	.loc 3 163 69
	ldx          #15
	jsr          __var_value2_i0			// this
	ldy          #0
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	lda          #__i1
	ldx          #17
	jsr         __set_var_value2
	.loc 3 164 51
	ldy          #2
	lda         (__i1), Y
	beq         ._ZN4Game10play_frameEv_label_641
	lda          #255
._ZN4Game10play_frameEv_label_641:
	clc         
	adc          #1
	sta         __b1
	ldx          #4
	jsr          __var_addr_i6			// __invented__1706
	lda         __b1
	ldy          #0
	sta         (__i6), Y
	cmp          #0
	beq         ._ZN4Game10play_frameEv_label_695
	ldx          #17
	jsr          __var_value2_i0			// frame
	ldy          #3
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	ldx          #1
	lda         __i1
	ora         __i1+1
	bne         ._ZN4Game10play_frameEv_label_678
	dex         
._ZN4Game10play_frameEv_label_678:
	txa         
	ldy          #0
	sta         (__i6), Y
._ZN4Game10play_frameEv_label_695:
	ldx          #4
	jsr          __var_value1_b0			// __invented__1706
	cmp          #0
	beq         ._ZN4Game10play_frameEv_label_740
	.loc 3 165 1
	ldx          #17
	jsr          __var_value2_i0			// frame
	ldy          #3
	lda         (__i0), Y
	sta         __i1
	iny         
	lda         (__i0), Y
	sta         __i1+1
	ldx          #15
	jsr          __var_value2_i0			// this
	ldy          #0
	lda         (__i0), Y
	sta         __i2
	iny         
	lda         (__i0), Y
	sta         __i2+1
	jsr         __pushi2
	jsr          __jmp_i1
	jsr         __incsp2
._ZN4Game10play_frameEv_label_740:
._ZN4Game10play_frameEv_label_741:
	.loc 11 887 1
	.loc 11 888 1
	ldy          #30
	jmp          __leave_void
._ZN4Game10play_frameEv_label_747:
	.loc 11 890 1
	jsr         _ZN4Game11beat_playerEv
	.loc 11 891 1
	jsr         _ZN4Game10beat_laserEv
	.loc 11 892 1
	jsr         _ZN4Game12beat_hazardsEv
	.loc 11 893 1
	ldy          #30
	jsr          __leave_void
	jmp         _ZN4Game10beat_fleetEv
.func_end__ZN4Game10play_frameEv:
	.size _ZN4Game10play_frameEv, .func_end__ZN4Game10play_frameEv-_ZN4Game10play_frameEv

	.section ".text._ZN4Game4quitEv", "ax", @progbits
	.local  _ZN4Game4quitEv
	.type _ZN4Game4quitEv, @function

_ZN4Game4quitEv:
	ldx          #15
	jsr          __enter_nomask
	.loc 11 897 1
	jsr         sound_ufo_off
	.loc 11 898 1
	lda          #0
	jsr         __pusha
	lda          #0
	jsr         __pusha
	lda          #126
	jsr         __pusha
	ldx          #7
	lda          #__i0
	jsr          __var_addr_push_i0
	jsr         _ZN3bbc6osbyteENS_14osbyte_commandEhh
	ldx          #__i0
	jsr         __pullreg2
	jsr         __incsp6
	.loc 11 899 1
	jsr         cls
	.loc 11 900 1
	lda          #1
	jsr         __pusha
	jsr         cursor
	jsr         __incsp2
	.loc 11 901 1
	ldy          #18
	jsr          __leave_void_nomask
	jmp         bbc_return
.func_end__ZN4Game4quitEv:
	.size _ZN4Game4quitEv, .func_end__ZN4Game4quitEv-_ZN4Game4quitEv

	.section ".text._ZN4Game4tickEv", "ax", @progbits
	.global _ZN4Game4tickEv
	.type _ZN4Game4tickEv, @function

_ZN4Game4tickEv:
	lda          #12
	jsr          __enter_res
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	.loc 11 905 26
	lda         frames_played+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #255
	lda         __i0+1
	sbc          #0
	bvc         ._ZN4Game4tickEv_label_41
	eor          #128
._ZN4Game4tickEv_label_41:
	bpl         ._ZN4Game4tickEv_label_61
	.loc 11 906 1
	lda         #%lo(frames_played)
	sta         __i0
	lda         #%hi(frames_played)
	sta         __i0+1
	lda          #__i0
	jsr         __inc1
._ZN4Game4tickEv_label_61:
	.loc 11 908 1
	jsr         frame_wait
	.loc 11 909 1
	jsr         keys_read
	.loc 11 910 71
	lda         frames_played+0
	sta         __i0
	lda          #0
	sta         __i0+1
	ldx          #1
	cmp         __i0+1
	bcc         ._ZN4Game4tickEv_label_76
	bne         ._ZN4Game4tickEv_label_75
	lda          #30
	cmp         __i0
	bcc         ._ZN4Game4tickEv_label_76
._ZN4Game4tickEv_label_75:
	dex         
._ZN4Game4tickEv_label_76:
	stx         __b0
	ldx          #4
	jsr          __var_addr_i4			// __invented__1708
	lda         __b0
	ldy          #0
	sta         (__i4), Y
	cmp          #0
	beq         ._ZN4Game4tickEv_label_134
	lda         key_bits+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	and          #8
	sta         __i1
	lda          #0
	sta         __i1+1
	ldx          #1
	lda         __i1
	ora         __i1+1
	bne         ._ZN4Game4tickEv_label_117
	dex         
._ZN4Game4tickEv_label_117:
	txa         
	ldy          #0
	sta         (__i4), Y
._ZN4Game4tickEv_label_134:
	ldx          #4
	jsr          __var_value1_b0			// __invented__1708
	cmp          #0
	beq         ._ZN4Game4tickEv_label_145
	.loc 11 911 1
	jsr         _ZN4Game4quitEv
._ZN4Game4tickEv_label_145:
	.loc 11 913 25
	lda         phase+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #2
	bne         ._ZN4Game4tickEv_label_164
	lda         __i0+1
	bne         ._ZN4Game4tickEv_label_164
	.loc 11 914 1
	jsr         _ZN4Game10play_frameEv
	jmp         ._ZN4Game4tickEv_label_355
._ZN4Game4tickEv_label_164:
	.loc 11 915 33
	lda         phase+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #3
	bne         ._ZN4Game4tickEv_label_183
	lda         __i0+1
	bne         ._ZN4Game4tickEv_label_183
	.loc 11 916 1
	jsr         _ZN4Game5dyingEv
	jmp         ._ZN4Game4tickEv_label_354
._ZN4Game4tickEv_label_183:
	.loc 11 917 32
	lda         phase+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #4
	bne         ._ZN4Game4tickEv_label_279
	lda         __i0+1
	bne         ._ZN4Game4tickEv_label_279
	.loc 11 918 27
	lda         wave_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #100
	bne         ._ZN4Game4tickEv_label_227
	lda         __i0+1
	bne         ._ZN4Game4tickEv_label_227
	.loc 11 919 1
	lda          #14
	jsr         __pusha
	lda          #3
	jsr         __pusha
	ldx         #%lo(.str.363)
	ldy         #%hi(.str.363)
	jsr         __pushxy
	jsr         _ZN3Hud6bannerEPKcDU8_DU8_
	jsr         __incsp6
._ZN4Game4tickEv_label_227:
	.loc 11 921 17
	lda         wave_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	cmp         __i0
	sbc         __i0+1
	bvc         ._ZN4Game4tickEv_label_235
	eor          #128
._ZN4Game4tickEv_label_235:
	bpl         ._ZN4Game4tickEv_label_254
	.loc 11 922 1
	lda         #%lo(wave_t)
	sta         __i0
	lda         #%hi(wave_t)
	sta         __i0+1
	lda          #__i0
	jsr         __dec1
._ZN4Game4tickEv_label_254:
	.loc 11 924 18
	lda         wave_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	bne         ._ZN4Game4tickEv_label_277
	.loc 11 925 1
	lda         #%lo(wave)
	sta         __i0
	lda         #%hi(wave)
	sta         __i0+1
	lda          #__i0
	jsr         __inc1
	.loc 11 926 1
	jsr         _ZN4Game6deployEv
._ZN4Game4tickEv_label_277:
	jmp         ._ZN4Game4tickEv_label_353
._ZN4Game4tickEv_label_279:
	.loc 11 928 32
	lda         phase+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #5
	bne         ._ZN4Game4tickEv_label_352
	lda         __i0+1
	bne         ._ZN4Game4tickEv_label_352
	.loc 11 929 17
	lda         over_t+0
	sta         __i0
	lda          #0
	sta         __i0+1
	cmp         __i0
	sbc         __i0+1
	bvc         ._ZN4Game4tickEv_label_302
	eor          #128
._ZN4Game4tickEv_label_302:
	bpl         ._ZN4Game4tickEv_label_321
	.loc 11 930 1
	lda         #%lo(over_t)
	sta         __i0
	lda         #%hi(over_t)
	sta         __i0+1
	lda          #__i0
	jsr         __dec1
	jmp         ._ZN4Game4tickEv_label_351
._ZN4Game4tickEv_label_321:
	.loc 11 931 39
	lda         key_bits+0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	and          #4
	sta         __i1
	lda          #0
	sta         __i1+1
	lda         __i1
	ora         __i1+1
	beq         ._ZN4Game4tickEv_label_350
	.loc 11 932 1
	lda          #1
	sta         __b0
	ldx          #13
	lda          #__b0
	jsr         __load_result_value1
._ZN4Game4tickEv_label_347:
	ldy          #15
	jmp          __leave
._ZN4Game4tickEv_label_350:
._ZN4Game4tickEv_label_351:
._ZN4Game4tickEv_label_352:
._ZN4Game4tickEv_label_353:
._ZN4Game4tickEv_label_354:
._ZN4Game4tickEv_label_355:
	.loc 11 935 16
	lda         #%lo(hud_dirty)
	sta         __i0
	lda         #%hi(hud_dirty)
	sta         __i0+1
	ldy          #0
	lda         (__i0), Y
	beq         ._ZN4Game4tickEv_label_370
	.loc 11 936 1
	jsr         _ZN4Game7presentEv
._ZN4Game4tickEv_label_370:
	.loc 11 938 1
	lda          #0
	sta         __b0
	ldx          #13
	lda          #__b0
	jsr         __load_result_value1
	jmp         ._ZN4Game4tickEv_label_347
.func_end__ZN4Game4tickEv:
	.size _ZN4Game4tickEv, .func_end__ZN4Game4tickEv-_ZN4Game4tickEv

	.section ".text._ZN4Game7sessionEv", "ax", @progbits
	.local  _ZN4Game7sessionEv
	.type _ZN4Game7sessionEv, @function

_ZN4Game7sessionEv:
	ldx          #40
	jsr          __enter
	.byte        0x04,0x00,0x00		// Save mask i:4 b:0 l:0 x:0 f:0 
	.loc 11 942 1
	lda          #0
	sta         score+0
	sta         score+1
	.loc 11 943 1
	lda          #3
	sta         lives+0
	.loc 11 944 1
	lda          #1
	sta         wave+0
	.loc 11 945 1
	lda          #0
	sta         landed+0
	.loc 11 946 1
	lda          #0
	sta         frames_played+0
	.loc 11 947 1
	lda          #152
	sta         cannon_x+0
	lda          #0
	sta         cannon_x+1
	.loc 11 948 1
	lda          #0
	jsr         __pusha
	lda          #0
	jsr         __pusha
	lda          #126
	jsr         __pusha
	ldx          #26
	lda          #__i0
	jsr          __var_addr_push_i0
	jsr         _ZN3bbc6osbyteENS_14osbyte_commandEhh
	ldx          #__i0
	jsr         __pullreg2
	jsr         __incsp6
	.loc 11 949 1
	jsr         _ZN4Game6deployEv
	.loc 11 950 1
	lda          #0
	sta         play_used+0
	sta         play_used+1
	.loc 11 951 1
	ldx          #7
	lda          #__i4
	jsr          __var_addr_push_i4
	jsr         _Z11player_corov
	ldx          #__i4
	jsr         __pullreg2
	jsr         __pushi4
	ldx         #%lo(player_job)
	ldy         #%hi(player_job)
	jsr         __pushxy
	ldx         #__i0
	ldy          #0
	jsr         _ZN4PlayaSEOS_
	.loc 11 952 1
	ldx          #9
	lda          #__i5
	jsr          __var_addr_push_i5
	jsr         _Z10laser_corov
	ldx          #__i5
	jsr         __pullreg2
	jsr         __pushi5
	ldx         #%lo(laser_job)
	ldy         #%hi(laser_job)
	jsr         __pushxy
	ldx         #__i0
	ldy          #0
	jsr         _ZN4PlayaSEOS_
	.loc 11 953 1
	ldx          #11
	lda          #__i6
	jsr          __var_addr_push_i6
	jsr         _Z11hazard_corov
	ldx          #__i6
	jsr         __pullreg2
	jsr         __pushi6
	ldx         #%lo(hazard_job)
	ldy         #%hi(hazard_job)
	jsr         __pushxy
	ldx         #__i0
	ldy          #0
	jsr         _ZN4PlayaSEOS_
	.loc 11 954 1
	ldx          #13
	lda          #__i7
	jsr          __var_addr_push_i7
	jsr         _Z10fleet_corov
	ldx          #__i7
	jsr         __pullreg2
	jsr         __pushi7
	ldx         #%lo(fleet_job)
	ldy         #%hi(fleet_job)
	jsr         __pushxy
	ldx         #__i0
	ldy          #0
	jsr         _ZN4PlayaSEOS_
	.loc 11 955 1
	lda         #%lo(player_job)
	sta         __i0
	lda         #%hi(player_job)
	sta         __i0+1
	clc         
	lda         __i0
	adc          #0
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	jsr         __pushi1
	ldx         #__b0
	ldy          #0
	jsr         _ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv
	ldx          #14
	jsr          __var_addr_i4			// __invented__1718
	jsr          __spill2
	.byte __i4
	.byte 0x1c,0x00
	lda         __b0
	ldy          #0
	sta         (__i4), Y
	cmp          #0
	beq         ._ZN4Game7sessionEv_label_265
	lda         #%lo(laser_job)
	sta         __i0
	lda         #%hi(laser_job)
	sta         __i0+1
	clc         
	lda         __i0
	adc          #0
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	jsr         __pushi1
	ldx         #__b0
	ldy          #0
	jsr         _ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv
	lda         __b0
	ldy          #0
	sta         (__i4), Y
._ZN4Game7sessionEv_label_265:
	ldx          #14
	jsr          __var_value1_b0			// __invented__1718
	ldx          #15
	jsr          __var_addr_i5			// __invented__1719
	jsr          __spill2
	.byte __i5
	.byte 0x1e,0x00
	lda         __b0
	ldy          #0
	sta         (__i5), Y
	cmp          #0
	beq         ._ZN4Game7sessionEv_label_315
	lda         #%lo(hazard_job)
	sta         __i0
	lda         #%hi(hazard_job)
	sta         __i0+1
	clc         
	lda         __i0
	adc          #0
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	jsr         __pushi1
	ldx         #__b0
	ldy          #0
	jsr         _ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv
	lda         __b0
	ldy          #0
	sta         (__i5), Y
._ZN4Game7sessionEv_label_315:
	ldx          #15
	jsr          __var_value1_b0			// __invented__1719
	ldx          #16
	jsr          __var_addr_i6			// __invented__1720
	jsr          __spill2
	.byte __i6
	.byte 0x20,0x00
	lda         __b0
	ldy          #0
	sta         (__i6), Y
	cmp          #0
	beq         ._ZN4Game7sessionEv_label_365
	lda         #%lo(fleet_job)
	sta         __i0
	lda         #%hi(fleet_job)
	sta         __i0+1
	clc         
	lda         __i0
	adc          #0
	sta         __i1
	lda         __i0+1
	adc          #0
	sta         __i1+1
	jsr         __pushi1
	ldx         #__b0
	ldy          #0
	jsr         _ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv
	lda         __b0
	ldy          #0
	sta         (__i6), Y
._ZN4Game7sessionEv_label_365:
	ldx          #16
	jsr          __var_value1_b0			// __invented__1720
	sta         jobs_ok+0
	.loc 11 956 21
._ZN4Game7sessionEv_label_374:
	ldx         #__b0
	ldy          #0
	jsr         _ZN4Game4tickEv
	lda         __b0
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	ora         __i0+1
	bne         ._ZN4Game7sessionEv_label_391
	jmp         ._ZN4Game7sessionEv_label_374
._ZN4Game7sessionEv_label_391:
	.loc 11 958 1
	lda          #0
	sta         jobs_ok+0
	.loc 11 959 1
	ldx          #18
	lda          #__i7
	jsr          __var_addr_push_i7
	jsr         _ZN4PlayC1Ev
	jsr         __incsp2
	jsr         __pushi7
	ldx         #%lo(player_job)
	ldy         #%hi(player_job)
	jsr         __pushxy
	ldx         #__i0
	ldy          #0
	jsr         _ZN4PlayaSEOS_
	.loc 11 960 1
	ldx          #20
	lda          #__i4
	jsr          __var_addr_push_i4
	jsr         _ZN4PlayC1Ev
	jsr         __incsp2
	jsr         __pushi4
	ldx         #%lo(laser_job)
	ldy         #%hi(laser_job)
	jsr         __pushxy
	ldx         #__i0
	ldy          #0
	jsr         _ZN4PlayaSEOS_
	.loc 11 961 1
	ldx          #22
	lda          #__i5
	jsr          __var_addr_push_i5
	jsr         _ZN4PlayC1Ev
	jsr         __incsp2
	jsr         __pushi5
	ldx         #%lo(hazard_job)
	ldy         #%hi(hazard_job)
	jsr         __pushxy
	ldx         #__i0
	ldy          #0
	jsr         _ZN4PlayaSEOS_
	.loc 11 962 1
	ldx          #5
	lda          #__i6
	jsr          __var_addr_push_i6
	jsr         _ZN4PlayC1Ev
	jsr         __incsp2
	jsr         __pushi6
	ldx         #%lo(fleet_job)
	ldy         #%hi(fleet_job)
	jsr         __pushxy
	ldx         #__i0
	ldy          #0
	jsr         _ZN4PlayaSEOS_
	ldy          #43
	jmp          __leave_void
.func_end__ZN4Game7sessionEv:
	.size _ZN4Game7sessionEv, .func_end__ZN4Game7sessionEv-_ZN4Game7sessionEv

	.section ".text._ZN4Game3runEv", "ax", @progbits
	.global _ZN4Game3runEv
	.type _ZN4Game3runEv, @function

_ZN4Game3runEv:
	ldx          #16
	jsr          __enter
	.byte        0x21,0x00,0x00		// Save mask i:1 b:1 l:0 x:0 f:0 
	.loc 11 967 1
	lda          #0
	jsr         __pusha
	lda          #0
	jsr         __pusha
	jsr         palette
	jsr         __incsp4
	.loc 11 968 1
	lda          #2
	jsr         __pusha
	lda          #1
	jsr         __pusha
	jsr         palette
	jsr         __incsp4
	.loc 11 969 1
	lda          #1
	jsr         __pusha
	lda          #2
	jsr         __pusha
	jsr         palette
	jsr         __incsp4
	.loc 11 970 1
	lda          #7
	jsr         __pusha
	lda          #3
	jsr         __pusha
	jsr         palette
	jsr         __incsp4
	.loc 11 971 1
	lda          #128
	jsr         __pusha
	jsr         colour
	jsr         __incsp2
	.loc 11 972 1
	lda          #0
	jsr         __pusha
	jsr         cursor
	jsr         __incsp2
	.loc 11 973 1
	lda          #1
	sta         rng_state+0
	lda          #0
	sta         rng_state+1
	.loc 11 974 1
	lda          #0
	jsr         __pusha
	lda          #0
	jsr         __pusha
	lda          #126
	jsr         __pusha
	ldx          #7
	lda          #__i0
	jsr          __var_addr_push_i0
	jsr         _ZN3bbc6osbyteENS_14osbyte_commandEhh
	ldx          #__i0
	jsr         __pullreg2
	jsr         __incsp6
	.loc 11 975 25
	lda          #0
	sta         __b0
	lda          #__b0
	ldx          #8
	jsr         __set_var_value1
._ZN4Game3runEv_label_108:
	ldx          #8
	jsr          __var_value1_b0			// i
	sta         __i0
	lda          #0
	sta         __i0+1
	lda         __i0
	cmp          #4
	lda         __i0+1
	sbc          #0
	bvc         ._ZN4Game3runEv_label_119
	eor          #128
._ZN4Game3runEv_label_119:
	bpl         ._ZN4Game3runEv_label_201
	.loc 11 976 1
	.loc 11 976 81
	lda          #8
	.loc 11 976 81
	ldx          #8
	jsr          __var_value1_b0			// i
	lda          #14
	sta         __i0
	lda          #0
	sta         __i0+1
	lda          #__b1
	ldx          #__b0
	ldy          #__i0
	jsr         __umul1
	lda         #%lo(envelopes)
	sta         __i0
	lda         #%hi(envelopes)
	sta         __i0+1
	lda         __b1
	sta         __i2
	lda          #0
	sta         __i2+1
	clc         
	lda         __i0
	adc         __i2
	sta         __i1
	lda         __i0+1
	adc         __i2+1
	sta         __i1+1
	lda         __i1
	sta         __i4
	lda         __i1+1
	sta         __i4+1
	.loc 2 458 1
	jsr         __pushi4
	lda          #8
	jsr         __pusha
	jsr         osword
	jsr         __incsp4
	.loc 11 976 1
	ldx          #8
	jsr          __var_addr_i0			// i
	lda          #__i0
	jsr         __inc1
	jmp         ._ZN4Game3runEv_label_108
._ZN4Game3runEv_label_201:
	.loc 11 978 10
._ZN4Game3runEv_label_203:
	.loc 11 979 1
	jsr         _ZN4Game7sessionEv
	jmp         ._ZN4Game3runEv_label_203
.func_end__ZN4Game3runEv:
	.size _ZN4Game3runEv, .func_end__ZN4Game3runEv-_ZN4Game3runEv

	.section ".text._ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv", "ax", @progbits
	.weak _ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv
	.type _ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv, @function

_ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv:
	lda          #9
	jsr          __enter_leaf_res
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// this
	.loc 3 152 53
	ldy          #0
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	ldx          #1
	lda         __i0
	ora         __i0+1
	bne         ._ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv_label_23
	dex         
._ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv_label_23:
	stx         __b0
	lda         #__b0
	jsr         __result1
	ldy          #14
	jmp          __leave_leaf
.func_end__ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv:
	.size _ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv, .func_end__ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv-_ZNKSt16coroutine_handleIN4Play12promise_typeEE13operator_boolEv

	.section ".text.main", "ax", @progbits
	.global main
	.type main, @function

main:
	lda          #23
	jsr          __enter_res_nomask
	.loc 11 987 1
	lda          #129
	jsr         __pusha
	jsr         mode
	jsr         __incsp2
	.loc 11 988 1
	lda          #0
	jsr         __pusha
	lda          #1
	jsr         __pusha
	lda          #229
	jsr         __pusha
	ldx          #7
	lda          #__i0
	jsr          __var_addr_push_i0
	jsr         _ZN3bbc6osbyteENS_14osbyte_commandEhh
	ldx          #__i0
	jsr         __pullreg2
	jsr         __incsp6
	.loc 11 989 1
	lda          #0
	jsr         __pusha
	lda          #0
	jsr         __pusha
	lda          #126
	jsr         __pusha
	ldx          #11
	lda          #__i0
	jsr          __var_addr_push_i0
	jsr         _ZN3bbc6osbyteENS_14osbyte_commandEhh
	ldx          #__i0
	jsr         __pullreg2
	jsr         __incsp6
	.loc 11 990 1
	jsr         note_acccon
	.loc 11 992 1
	lda          #0
	jsr         __pusha
	lda          #0
	jsr         __pusha
	jsr         palette
	jsr         __incsp4
	.loc 11 993 1
	lda          #2
	jsr         __pusha
	lda          #1
	jsr         __pusha
	jsr         palette
	jsr         __incsp4
	.loc 11 994 1
	lda          #1
	jsr         __pusha
	lda          #2
	jsr         __pusha
	jsr         palette
	jsr         __incsp4
	.loc 11 995 1
	lda          #7
	jsr         __pusha
	lda          #3
	jsr         __pusha
	jsr         palette
	jsr         __incsp4
	.loc 11 996 1
	lda          #128
	jsr         __pusha
	jsr         colour
	jsr         __incsp2
	.loc 11 997 1
	ldx         #__b0
	ldy          #0
	jsr         _ZN5Title4showEv
	.loc 11 998 1
	lda          #0
	jsr         __pusha
	lda          #0
	jsr         __pusha
	lda          #126
	jsr         __pusha
	ldx          #15
	lda          #__i0
	jsr          __var_addr_push_i0
	jsr         _ZN3bbc6osbyteENS_14osbyte_commandEhh
	ldx          #__i0
	jsr         __pullreg2
	jsr         __incsp6
	.loc 11 999 1
	jsr         _ZN4Game3runEv
	.loc 11 1000 1
	jsr         bbc_return
	.loc 11 1001 1
	lda          #0
	sta         __i0
	sta         __i0+1
	ldx          #24
	lda          #__i0
	jsr         __load_result_value2
	ldy          #26
	jmp          __leave_nomask
.func_end_main:
	.size main, .func_end_main-main

	.section ".text._ZN3bbc6osbyteENS_14osbyte_commandEhh", "ax", @progbits
	.weak _ZN3bbc6osbyteENS_14osbyte_commandEhh
	.type _ZN3bbc6osbyteENS_14osbyte_commandEhh, @function

_ZN3bbc6osbyteENS_14osbyte_commandEhh:
	ldx          #11
	jsr          __enter
	.byte        0x40,0x00,0x00		// Save mask i:0 b:2 l:0 x:0 f:0 
	ldx          #0
	jsr         __arg_value2_i0
	ldx          #6
	jsr          __arg_value1_b2			// y
	ldx          #4
	jsr          __arg_value1_b3			// x
	.loc 2 447 1
	ldx          #2
	jsr          __arg_value1_b0			// cmd
	lda         __b2
	jsr         __pusha
	lda         __b3
	jsr         __pusha
	lda         __b0
	jsr         __pusha
	jsr         __pushi0
	jsr         osbyte
	ldx          #__i0
	jsr         __pullreg2
	jsr         __incsp6
	ldy          #14
	jmp          __leave_void
.func_end__ZN3bbc6osbyteENS_14osbyte_commandEhh:
	.size _ZN3bbc6osbyteENS_14osbyte_commandEhh, .func_end__ZN3bbc6osbyteENS_14osbyte_commandEhh-_ZN3bbc6osbyteENS_14osbyte_commandEhh

	.section ".text._ZN4Play12promise_type17get_return_objectEv", "ax", @progbits
	.weak _ZN4Play12promise_type17get_return_objectEv
	.type _ZN4Play12promise_type17get_return_objectEv, @function

_ZN4Play12promise_type17get_return_objectEv:
	ldx          #15
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr         __arg_value2_i0
	ldx          #2
	jsr          __arg_value2_i4			// this
	.loc 11 319 1
	sec         
	lda         __i4
	sbc          #7
	sta         __i1
	lda         __i4+1
	sbc          #0
	sta         __i1+1
	lda          #__i1
	ldx          #5
	jsr         __set_var_value2
	ldx          #5
	jsr          __var_addr_i1			// __invented__1607
	jsr         __pushmem1
	.byte        __i1, 2
	jsr         __pushi0
	jsr         _ZN4PlayC1ESt16coroutine_handleINS_12promise_typeEE
	jsr         __incsp4
	ldy          #18
	jmp          __leave_void
.func_end__ZN4Play12promise_type17get_return_objectEv:
	.size _ZN4Play12promise_type17get_return_objectEv, .func_end__ZN4Play12promise_type17get_return_objectEv-_ZN4Play12promise_type17get_return_objectEv

	.section ".text._ZN4Play12promise_type39get_return_object_on_allocation_failureEv", "ax", @progbits
	.weak _ZN4Play12promise_type39get_return_object_on_allocation_failureEv
	.type _ZN4Play12promise_type39get_return_object_on_allocation_failureEv, @function

_ZN4Play12promise_type39get_return_object_on_allocation_failureEv:
	ldx          #13
	jsr          __enter_nomask
	ldx          #0
	jsr         __arg_value2_i0
	.loc 11 324 1
	jsr         __pushi0
	jsr         _ZN4PlayC1Ev
	jsr         __incsp2
	ldy          #16
	jmp          __leave_void_nomask
.func_end__ZN4Play12promise_type39get_return_object_on_allocation_failureEv:
	.size _ZN4Play12promise_type39get_return_object_on_allocation_failureEv, .func_end__ZN4Play12promise_type39get_return_object_on_allocation_failureEv-_ZN4Play12promise_type39get_return_object_on_allocation_failureEv

	.section ".text._ZN4Play12promise_typenwEj", "ax", @progbits
	.weak _ZN4Play12promise_typenwEj
	.type _ZN4Play12promise_typenwEj, @function

_ZN4Play12promise_typenwEj:
	lda          #9
	jsr          __enter_leaf_res
	.byte        0x02,0x00,0x00		// Save mask i:2 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// n
	.loc 11 331 50
	lda         #%lo(play_used)
	sta         __i0
	lda         #%hi(play_used)
	sta         __i0+1
	clc         
	ldy          #0
	lda         (__i0), Y
	adc         __i4
	sta         __i1
	iny         
	lda         (__i0), Y
	adc         __i4+1
	sta         __i1+1
	lda          #0
	cmp         __i1+1
	bcc         ._ZN4Play12promise_typenwEj_label_35
	bne         ._ZN4Play12promise_typenwEj_label_57
	lda          #96
	cmp         __i1
	bcs         ._ZN4Play12promise_typenwEj_label_57
._ZN4Play12promise_typenwEj_label_35:
	.loc 11 332 1
	lda          #0
	sta         __i0
	sta         __i0+1
	lda         #__i0
	jsr         __result2
._ZN4Play12promise_typenwEj_label_54:
	ldy          #14
	jmp          __leave_leaf
._ZN4Play12promise_typenwEj_label_57:
	.loc 11 334 32
	lda         play_used+0
	sta         __i0
	lda         play_used+1
	sta         __i0+1
	lda         #%lo(play_pool)
	sta         __i1
	lda         #%hi(play_pool)
	sta         __i1+1
	clc         
	lda         __i1
	adc         __i0
	sta         __i2
	lda         __i1+1
	adc         __i0+1
	sta         __i2+1
	lda         __i2
	sta         __i5
	lda         __i2+1
	sta         __i5+1
	.loc 11 335 1
	clc         
	lda         __i0
	adc         __i4
	sta         __i1
	lda         __i0+1
	adc         __i4+1
	sta         __i1+1
	lda         __i1
	sta         play_used+0
	lda         __i1+1
	sta         play_used+1
	.loc 11 336 1
	lda         #__i5
	jsr         __result2
	jmp         ._ZN4Play12promise_typenwEj_label_54
.func_end__ZN4Play12promise_typenwEj:
	.size _ZN4Play12promise_typenwEj, .func_end__ZN4Play12promise_typenwEj-_ZN4Play12promise_typenwEj

	.section ".text._ZN4Play12promise_typedlEPv", "ax", @progbits
	.weak _ZN4Play12promise_typedlEPv
	.type _ZN4Play12promise_typedlEPv, @function

_ZN4Play12promise_typedlEPv:
	rts         
.func_end__ZN4Play12promise_typedlEPv:
	.size _ZN4Play12promise_typedlEPv, .func_end__ZN4Play12promise_typedlEPv-_ZN4Play12promise_typedlEPv

	.section ".text._ZN4PlayC1ESt16coroutine_handleINS_12promise_typeEE", "ax", @progbits
	.weak _ZN4PlayC1ESt16coroutine_handleINS_12promise_typeEE
	.type _ZN4PlayC1ESt16coroutine_handleINS_12promise_typeEE, @function

_ZN4PlayC1ESt16coroutine_handleINS_12promise_typeEE:
	ldx          #11
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// this
	.loc 11 344 61
	clc         
	lda         __i4
	adc          #0
	sta         __i0
	lda         __i4+1
	adc          #0
	sta         __i0+1
	ldx          #2
	lda          #__i1
	jsr          __arg_addr_push
	jsr         __pushi0
	jsr         _ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_
	jsr         __incsp4
	ldy          #14
	jmp          __leave_void
.func_end__ZN4PlayC1ESt16coroutine_handleINS_12promise_typeEE:
	.size _ZN4PlayC1ESt16coroutine_handleINS_12promise_typeEE, .func_end__ZN4PlayC1ESt16coroutine_handleINS_12promise_typeEE-_ZN4PlayC1ESt16coroutine_handleINS_12promise_typeEE

	.section ".text._ZN4PlayC1EOS_", "ax", @progbits
	.weak _ZN4PlayC1EOS_
	.type _ZN4PlayC1EOS_, @function

_ZN4PlayC1EOS_:
	ldx          #13
	jsr          __enter
	.byte        0x02,0x00,0x00		// Save mask i:2 b:0 l:0 x:0 f:0 
	ldx          #2
	jsr          __arg_value2_i4			// other
	ldx          #0
	jsr          __arg_value2_i5			// this
	.loc 11 345 31
	clc         
	lda         __i4
	adc          #0
	sta         __i0
	lda         __i4+1
	adc          #0
	sta         __i0+1
	clc         
	lda         __i5
	adc          #0
	sta         __i1
	lda         __i5+1
	adc          #0
	sta         __i1+1
	jsr         __pushi0
	jsr         __pushi1
	jsr         _ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_
	jsr         __incsp4
	.loc 11 345 44
	ldx          #5
	lda          #__i5
	jsr          __var_addr_push_i5
	jsr         _ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev
	jsr         __incsp2
	clc         
	lda         __i4
	adc          #0
	sta         __i0
	lda         __i4+1
	adc          #0
	sta         __i0+1
	jsr         __pushi5
	jsr         __pushi0
	ldx         #__i0
	ldy          #0
	jsr         _ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_
	ldy          #16
	jmp          __leave_void
.func_end__ZN4PlayC1EOS_:
	.size _ZN4PlayC1EOS_, .func_end__ZN4PlayC1EOS_-_ZN4PlayC1EOS_

	.section ".text._ZN4PlayaSEOS_", "ax", @progbits
	.weak _ZN4PlayaSEOS_
	.type _ZN4PlayaSEOS_, @function

_ZN4PlayaSEOS_:
	lda          #13
	jsr          __enter_res
	.byte        0x03,0x00,0x00		// Save mask i:3 b:0 l:0 x:0 f:0 
	ldx          #2
	jsr          __arg_value2_i4			// other
	ldx          #0
	jsr          __arg_value2_i5			// this
	.loc 11 347 1
	clc         
	lda         __i4
	adc          #0
	sta         __i0
	lda         __i4+1
	adc          #0
	sta         __i0+1
	clc         
	lda         __i5
	adc          #0
	sta         __i1
	lda         __i5+1
	adc          #0
	sta         __i1+1
	jsr         __pushi0
	jsr         __pushi1
	ldx         #__i0
	ldy          #0
	jsr         _ZNSt16coroutine_handleIN4Play12promise_typeEEaSERKS2_
	.loc 11 348 1
	ldx          #5
	lda          #__i6
	jsr          __var_addr_push_i6
	jsr         _ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev
	jsr         __incsp2
	clc         
	lda         __i4
	adc          #0
	sta         __i0
	lda         __i4+1
	adc          #0
	sta         __i0+1
	jsr         __pushi6
	jsr         __pushi0
	ldx         #__i0
	ldy          #0
	jsr         _ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_
	.loc 11 349 1
	ldx          #14
	lda          #__i5
	jsr         __load_result_value2
	ldy          #20
	jmp          __leave
.func_end__ZN4PlayaSEOS_:
	.size _ZN4PlayaSEOS_, .func_end__ZN4PlayaSEOS_-_ZN4PlayaSEOS_

	.section ".text._ZN4PlayC1Ev", "ax", @progbits
	.weak _ZN4PlayC1Ev
	.type _ZN4PlayC1Ev, @function

_ZN4PlayC1Ev:
	ldx          #11
	jsr          __enter
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// this
	.loc 11 342 39
	clc         
	lda         __i4
	adc          #0
	sta         __i0
	lda         __i4+1
	adc          #0
	sta         __i0+1
	jsr         __pushi0
	jsr         _ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev
	jsr         __incsp2
	ldy          #14
	jmp          __leave_void
.func_end__ZN4PlayC1Ev:
	.size _ZN4PlayC1Ev, .func_end__ZN4PlayC1Ev-_ZN4PlayC1Ev

	.section ".text._ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_", "ax", @progbits
	.weak _ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_
	.type _ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_, @function

_ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_:
	ldx          #9
	jsr          __enter_leaf
	.byte        0x02,0x00,0x00		// Save mask i:2 b:0 l:0 x:0 f:0 
	ldx          #2
	jsr          __arg_value2_i4			// __other
	ldx          #0
	jsr          __arg_value2_i5			// this
	.loc 11 342 37
	ldy          #0
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	lda         __i0
	dey         
	sta         (__i5), Y
	lda         __i0+1
	iny         
	sta         (__i5), Y
	ldy          #12
	jmp          __leave_leaf_void
.func_end__ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_:
	.size _ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_, .func_end__ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_-_ZNSt16coroutine_handleIN4Play12promise_typeEEC1ERKS2_

	.section ".text._ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev", "ax", @progbits
	.weak _ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev
	.type _ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev, @function

_ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev:
	ldx          #9
	jsr          __enter_leaf
	.byte        0x01,0x00,0x00		// Save mask i:1 b:0 l:0 x:0 f:0 
	ldx          #0
	jsr          __arg_value2_i4			// this
	.loc 3 121 41
	ldy          #1
	lda          #0
._ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev_label_13:
	sta         (__i4), Y
	dey         
	bpl         ._ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev_label_13
	ldy          #12
	jmp          __leave_leaf_void
.func_end__ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev:
	.size _ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev, .func_end__ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev-_ZNSt16coroutine_handleIN4Play12promise_typeEEC1Ev

	.section ".text._ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_", "ax", @progbits
	.weak _ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_
	.type _ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_, @function

_ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_:
	lda          #9
	jsr          __enter_leaf_res
	.byte        0x02,0x00,0x00		// Save mask i:2 b:0 l:0 x:0 f:0 
	ldx          #2
	jsr          __arg_value2_i4			// __other
	ldx          #0
	jsr          __arg_value2_i5			// this
	.loc 11 342 37
	ldy          #0
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	lda         __i5
	sta         __i1
	lda         __i5+1
	sta         __i1+1
	lda         __i0
	dey         
	sta         (__i1), Y
	lda         __i0+1
	iny         
	sta         (__i1), Y
	.loc 11 342 37
	lda         #__i1
	jsr         __result2
	ldy          #16
	jmp          __leave_leaf
.func_end__ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_:
	.size _ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_, .func_end__ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_-_ZNSt16coroutine_handleIN4Play12promise_typeEEaSEOS2_

	.section ".text._ZNSt16coroutine_handleIN4Play12promise_typeEEaSERKS2_", "ax", @progbits
	.weak _ZNSt16coroutine_handleIN4Play12promise_typeEEaSERKS2_
	.type _ZNSt16coroutine_handleIN4Play12promise_typeEEaSERKS2_, @function

_ZNSt16coroutine_handleIN4Play12promise_typeEEaSERKS2_:
	lda          #9
	jsr          __enter_leaf_res
	.byte        0x02,0x00,0x00		// Save mask i:2 b:0 l:0 x:0 f:0 
	ldx          #2
	jsr          __arg_value2_i4			// __other
	ldx          #0
	jsr          __arg_value2_i5			// this
	.loc 11 342 37
	ldy          #0
	lda         (__i4), Y
	sta         __i0
	iny         
	lda         (__i4), Y
	sta         __i0+1
	lda         __i5
	sta         __i1
	lda         __i5+1
	sta         __i1+1
	lda         __i0
	dey         
	sta         (__i1), Y
	lda         __i0+1
	iny         
	sta         (__i1), Y
	.loc 11 342 37
	lda         #__i1
	jsr         __result2
	ldy          #16
	jmp          __leave_leaf
.func_end__ZNSt16coroutine_handleIN4Play12promise_typeEEaSERKS2_:
	.size _ZNSt16coroutine_handleIN4Play12promise_typeEEaSERKS2_, .func_end__ZNSt16coroutine_handleIN4Play12promise_typeEEaSERKS2_-_ZNSt16coroutine_handleIN4Play12promise_typeEEaSERKS2_

	.data
	.p2align  0
_ZSt31__noop_coroutine_state_instance:
	.type   _ZSt31__noop_coroutine_state_instance,@object
	.weak   _ZSt31__noop_coroutine_state_instance
	.size   _ZSt31__noop_coroutine_state_instance,8
	.short   0		// offset 0
	.byte   0		// offset 2
	.short   0		// offset 3
	.short   0		// offset 5
	.space  1

	.p2align  0
envelopes:
	.type   envelopes,@object
	.local  envelopes
	.size   envelopes,56
	.byte   1		// offset 0
	.byte   129		// offset 1
	.byte   250		// offset 2
	.byte   0		// offset 3
	.byte   0		// offset 4
	.byte   15		// offset 5
	.byte   0		// offset 6
	.byte   0		// offset 7
	.byte   126		// offset 8
	.byte   250		// offset 9
	.byte   0		// offset 10
	.byte   130		// offset 11
	.byte   110		// offset 12
	.byte   0		// offset 13
	.byte   2		// offset 14
	.byte   129		// offset 15
	.byte   0		// offset 16
	.byte   0		// offset 17
	.byte   0		// offset 18
	.byte   0		// offset 19
	.byte   0		// offset 20
	.byte   0		// offset 21
	.byte   126		// offset 22
	.byte   251		// offset 23
	.byte   0		// offset 24
	.byte   130		// offset 25
	.byte   120		// offset 26
	.byte   0		// offset 27
	.byte   3		// offset 28
	.byte   130		// offset 29
	.byte   0		// offset 30
	.byte   0		// offset 31
	.byte   0		// offset 32
	.byte   0		// offset 33
	.byte   0		// offset 34
	.byte   0		// offset 35
	.byte   126		// offset 36
	.byte   254		// offset 37
	.byte   0		// offset 38
	.byte   130		// offset 39
	.byte   126		// offset 40
	.byte   0		// offset 41
	.byte   4		// offset 42
	.byte   1		// offset 43
	.byte   4		// offset 44
	.byte   252		// offset 45
	.byte   0		// offset 46
	.byte   6		// offset 47
	.byte   6		// offset 48
	.byte   0		// offset 49
	.byte   126		// offset 50
	.byte   255		// offset 51
	.byte   0		// offset 52
	.byte   130		// offset 53
	.byte   90		// offset 54
	.byte   80		// offset 55

	.p2align  0
snd_march:
	.type   snd_march,@object
	.global snd_march
	.size   snd_march,8
	.short   17		// offset 0
	.short   65524		// offset 2
	.short   0		// offset 4
	.short   2		// offset 6

	.p2align  0
snd_shot:
	.type   snd_shot,@object
	.global snd_shot
	.size   snd_shot,8
	.short   18		// offset 0
	.short   1		// offset 2
	.short   180		// offset 4
	.short   4		// offset 6

	.p2align  0
snd_boom:
	.type   snd_boom,@object
	.global snd_boom
	.size   snd_boom,8
	.short   16		// offset 0
	.short   2		// offset 2
	.short   5		// offset 4
	.short   5		// offset 6

	.p2align  0
snd_death:
	.type   snd_death,@object
	.global snd_death
	.size   snd_death,8
	.short   16		// offset 0
	.short   3		// offset 2
	.short   6		// offset 4
	.short   30		// offset 6

	.p2align  0
snd_ufo:
	.type   snd_ufo,@object
	.global snd_ufo
	.size   snd_ufo,8
	.short   19		// offset 0
	.short   4		// offset 2
	.short   120		// offset 4
	.short   65535		// offset 6

	.p2align  0
snd_ufo_off:
	.type   snd_ufo_off,@object
	.global snd_ufo_off
	.size   snd_ufo_off,8
	.short   19		// offset 0
	.short   0		// offset 2
	.short   0		// offset 4
	.short   1		// offset 6

	.p2align  0
snd_ufo_boom:
	.type   snd_ufo_boom,@object
	.global snd_ufo_boom
	.size   snd_ufo_boom,8
	.short   16		// offset 0
	.short   3		// offset 2
	.short   4		// offset 4
	.short   20		// offset 6

	.p2align  0
march_pitch:
	.type   march_pitch,@object
	.global march_pitch
	.size   march_pitch,4
	.byte   20		// offset 0
	.byte   12		// offset 1
	.byte   4		// offset 2
	.byte   0		// offset 3

	.p2align  0
idx_rank:
	.type   idx_rank,@object
	.global idx_rank
	.size   idx_rank,55
	.byte   0		// offset 0
	.byte   0		// offset 1
	.byte   0		// offset 2
	.byte   0		// offset 3
	.byte   0		// offset 4
	.byte   0		// offset 5
	.byte   0		// offset 6
	.byte   0		// offset 7
	.byte   0		// offset 8
	.byte   0		// offset 9
	.byte   0		// offset 10
	.byte   1		// offset 11
	.byte   1		// offset 12
	.byte   1		// offset 13
	.byte   1		// offset 14
	.byte   1		// offset 15
	.byte   1		// offset 16
	.byte   1		// offset 17
	.byte   1		// offset 18
	.byte   1		// offset 19
	.byte   1		// offset 20
	.byte   1		// offset 21
	.byte   2		// offset 22
	.byte   2		// offset 23
	.byte   2		// offset 24
	.byte   2		// offset 25
	.byte   2		// offset 26
	.byte   2		// offset 27
	.byte   2		// offset 28
	.byte   2		// offset 29
	.byte   2		// offset 30
	.byte   2		// offset 31
	.byte   2		// offset 32
	.byte   3		// offset 33
	.byte   3		// offset 34
	.byte   3		// offset 35
	.byte   3		// offset 36
	.byte   3		// offset 37
	.byte   3		// offset 38
	.byte   3		// offset 39
	.byte   3		// offset 40
	.byte   3		// offset 41
	.byte   3		// offset 42
	.byte   3		// offset 43
	.byte   4		// offset 44
	.byte   4		// offset 45
	.byte   4		// offset 46
	.byte   4		// offset 47
	.byte   4		// offset 48
	.byte   4		// offset 49
	.byte   4		// offset 50
	.byte   4		// offset 51
	.byte   4		// offset 52
	.byte   4		// offset 53
	.byte   4		// offset 54

	.p2align  0
idx_col5:
	.type   idx_col5,@object
	.global idx_col5
	.size   idx_col5,55
	.byte   0		// offset 0
	.byte   5		// offset 1
	.byte   10		// offset 2
	.byte   15		// offset 3
	.byte   20		// offset 4
	.byte   25		// offset 5
	.byte   30		// offset 6
	.byte   35		// offset 7
	.byte   40		// offset 8
	.byte   45		// offset 9
	.byte   50		// offset 10
	.byte   0		// offset 11
	.byte   5		// offset 12
	.byte   10		// offset 13
	.byte   15		// offset 14
	.byte   20		// offset 15
	.byte   25		// offset 16
	.byte   30		// offset 17
	.byte   35		// offset 18
	.byte   40		// offset 19
	.byte   45		// offset 20
	.byte   50		// offset 21
	.byte   0		// offset 22
	.byte   5		// offset 23
	.byte   10		// offset 24
	.byte   15		// offset 25
	.byte   20		// offset 26
	.byte   25		// offset 27
	.byte   30		// offset 28
	.byte   35		// offset 29
	.byte   40		// offset 30
	.byte   45		// offset 31
	.byte   50		// offset 32
	.byte   0		// offset 33
	.byte   5		// offset 34
	.byte   10		// offset 35
	.byte   15		// offset 36
	.byte   20		// offset 37
	.byte   25		// offset 38
	.byte   30		// offset 39
	.byte   35		// offset 40
	.byte   40		// offset 41
	.byte   45		// offset 42
	.byte   50		// offset 43
	.byte   0		// offset 44
	.byte   5		// offset 45
	.byte   10		// offset 46
	.byte   15		// offset 47
	.byte   20		// offset 48
	.byte   25		// offset 49
	.byte   30		// offset 50
	.byte   35		// offset 51
	.byte   40		// offset 52
	.byte   45		// offset 53
	.byte   50		// offset 54

	.p2align  0
rank11:
	.type   rank11,@object
	.global rank11
	.size   rank11,5
	.byte   0		// offset 0
	.byte   11		// offset 1
	.byte   22		// offset 2
	.byte   33		// offset 3
	.byte   44		// offset 4

	.p2align  0
alien_spr:
	.type   alien_spr,@object
	.global alien_spr
	.size   alien_spr,20
	.global k_squid0
	.2byte    k_squid0		// offset 0
	.global k_squid1
	.2byte    k_squid1		// offset 2
	.global k_crab0
	.2byte    k_crab0		// offset 4
	.global k_crab1
	.2byte    k_crab1		// offset 6
	.global k_crab0
	.2byte    k_crab0		// offset 8
	.global k_crab1
	.2byte    k_crab1		// offset 10
	.global k_oct0
	.2byte    k_oct0		// offset 12
	.global k_oct1
	.2byte    k_oct1		// offset 14
	.global k_oct0
	.2byte    k_oct0		// offset 16
	.global k_oct1
	.2byte    k_oct1		// offset 18

	.p2align  0
bomb_pat:
	.type   bomb_pat,@object
	.global bomb_pat
	.size   bomb_pat,6
	.global k_bomb0
	.2byte    k_bomb0		// offset 0
	.global k_bomb1
	.2byte    k_bomb1		// offset 2
	.global k_bomb2
	.2byte    k_bomb2		// offset 4

	.p2align  0
key_codes:
	.type   key_codes,@object
	.global key_codes
	.size   key_codes,9
	.byte   97		// offset 0
	.byte   65		// offset 1
	.byte   25		// offset 2
	.byte   66		// offset 3
	.byte   50		// offset 4
	.byte   121		// offset 5
	.byte   98		// offset 6
	.byte   73		// offset 7
	.byte   112		// offset 8

	.p2align  0
key_masks:
	.type   key_masks,@object
	.global key_masks
	.size   key_masks,9
	.byte   1		// offset 0
	.byte   1		// offset 1
	.byte   1		// offset 2
	.byte   2		// offset 3
	.byte   2		// offset 4
	.byte   2		// offset 5
	.byte   4		// offset 6
	.byte   4		// offset 7
	.byte   8		// offset 8

	.p2align  0
hud_places:
	.type   hud_places,@object
	.global hud_places
	.size   hud_places,8
	.short   1000		// offset 0
	.short   100		// offset 2
	.short   10		// offset 4
	.short   1		// offset 6

	.p2align  0
player_job:
	.type   player_job,@object
	.local  player_job
	.size   player_job,2
	.short   0		// offset 0

	.p2align  0
laser_job:
	.type   laser_job,@object
	.local  laser_job
	.size   laser_job,2
	.short   0		// offset 0

	.p2align  0
hazard_job:
	.type   hazard_job,@object
	.local  hazard_job
	.size   hazard_job,2
	.short   0		// offset 0

	.p2align  0
fleet_job:
	.type   fleet_job,@object
	.local  fleet_job
	.size   fleet_job,2
	.short   0		// offset 0

	.p2align  0
score_table:
	.type   score_table,@object
	.local  score_table
	.size   score_table,24
	.global k_ufo
	.2byte    k_ufo		// offset 0
	.global k_ufo
	.2byte    k_ufo		// offset 2
	.2byte    .str.170		// offset 4
	.global k_squid0
	.2byte    k_squid0		// offset 6
	.global k_squid1
	.2byte    k_squid1		// offset 8
	.2byte    .str.171		// offset 10
	.global k_crab0
	.2byte    k_crab0		// offset 12
	.global k_crab1
	.2byte    k_crab1		// offset 14
	.2byte    .str.172		// offset 16
	.global k_oct0
	.2byte    k_oct0		// offset 18
	.global k_oct1
	.2byte    k_oct1		// offset 20
	.2byte    .str.173		// offset 22

	.p2align  0
.local.points.13005:
	.type   .local.points.13005,@object
	.local  .local.points.13005
	.size   .local.points.13005,5
	.byte   30		// offset 0
	.byte   20		// offset 1
	.byte   20		// offset 2
	.byte   10		// offset 3
	.byte   10		// offset 4

	.type   score,@object
	.global score
	.comm   score,2,1

	.type   lives,@object
	.global lives
	.comm   lives,1,1

	.type   wave,@object
	.global wave
	.comm   wave,1,1

	.type   phase,@object
	.global phase
	.comm   phase,1,1

	.type   acccon_copy,@object
	.global acccon_copy
	.comm   acccon_copy,1,1

	.type   key_bits,@object
	.global key_bits
	.comm   key_bits,1,1

	.type   alive,@object
	.global alive
	.comm   alive,1,1

	.type   fl_on,@object
	.global fl_on
	.comm   fl_on,55,1

	.type   fl_col,@object
	.global fl_col
	.comm   fl_col,1,1

	.type   fl_row,@object
	.global fl_row
	.comm   fl_row,1,1

	.type   fl_old_col,@object
	.global fl_old_col
	.comm   fl_old_col,1,1

	.type   fl_old_row,@object
	.global fl_old_row
	.comm   fl_old_row,1,1

	.type   fl_mover,@object
	.global fl_mover
	.comm   fl_mover,1,1

	.type   fl_dir,@object
	.global fl_dir
	.comm   fl_dir,1,1

	.type   fl_dy,@object
	.global fl_dy
	.comm   fl_dy,1,1

	.type   fl_frame,@object
	.global fl_frame
	.comm   fl_frame,1,1

	.type   fl_lo,@object
	.global fl_lo
	.comm   fl_lo,1,1

	.type   fl_hi,@object
	.global fl_hi
	.comm   fl_hi,1,1

	.type   fl_bot,@object
	.global fl_bot
	.comm   fl_bot,1,1

	.type   fl_landed,@object
	.global fl_landed
	.comm   fl_landed,1,1

	.type   cannon_x,@object
	.global cannon_x
	.comm   cannon_x,2,1

	.type   fire_want,@object
	.global fire_want
	.comm   fire_want,1,1

	.type   ufo_x,@object
	.global ufo_x
	.comm   ufo_x,2,1

	.type   ufo_on,@object
	.global ufo_on
	.comm   ufo_on,1,1

	.type   ufo_dir,@object
	.global ufo_dir
	.comm   ufo_dir,1,1

	.type   shot_on,@object
	.global shot_on
	.comm   shot_on,1,1

	.type   shot_x,@object
	.global shot_x
	.comm   shot_x,2,1

	.type   shot_col,@object
	.global shot_col
	.comm   shot_col,1,1

	.type   shot_y,@object
	.global shot_y
	.comm   shot_y,1,1

	.type   shot_event,@object
	.global shot_event
	.comm   shot_event,1,1

	.type   shot_hit_col,@object
	.global shot_hit_col
	.comm   shot_hit_col,1,1

	.type   shot_hit_row,@object
	.global shot_hit_row
	.comm   shot_hit_row,1,1

	.type   shot_hit_rank,@object
	.global shot_hit_rank
	.comm   shot_hit_rank,1,1

	.type   bomb_on,@object
	.global bomb_on
	.comm   bomb_on,3,1

	.type   bomb_col,@object
	.global bomb_col
	.comm   bomb_col,3,1

	.type   bomb_y,@object
	.global bomb_y
	.comm   bomb_y,3,1

	.type   bomb_anim,@object
	.global bomb_anim
	.comm   bomb_anim,3,1

	.type   bomb_hit,@object
	.global bomb_hit
	.comm   bomb_hit,1,1

	.type   drop_col,@object
	.global drop_col
	.comm   drop_col,1,1

	.type   march_gap,@object
	.global march_gap
	.comm   march_gap,1,1

	.type   march_step,@object
	.global march_step
	.comm   march_step,1,1

	.type   play_pool,@object
	.local  play_pool
	.comm   play_pool,96,1

	.type   play_used,@object
	.local  play_used
	.comm   play_used,2,1

	.type   rng_state,@object
	.local  rng_state
	.comm   rng_state,2,1

	.type   ufo_wait,@object
	.local  ufo_wait
	.comm   ufo_wait,2,1

	.type   landed,@object
	.local  landed
	.comm   landed,1,1

	.type   hud_dirty,@object
	.local  hud_dirty
	.comm   hud_dirty,1,1

	.type   frames_played,@object
	.local  frames_played
	.comm   frames_played,1,1

	.type   bomb_t,@object
	.local  bomb_t
	.comm   bomb_t,1,1

	.type   boom_t,@object
	.local  boom_t
	.comm   boom_t,1,1

	.type   boom_col,@object
	.local  boom_col
	.comm   boom_col,1,1

	.type   boom_row,@object
	.local  boom_row
	.comm   boom_row,1,1

	.type   death_t,@object
	.local  death_t
	.comm   death_t,1,1

	.type   wave_t,@object
	.local  wave_t
	.comm   wave_t,1,1

	.type   over_t,@object
	.local  over_t
	.comm   over_t,1,1

	.type   jobs_ok,@object
	.local  jobs_ok
	.comm   jobs_ok,1,1

	.section ".rodata", "aMS", @progbits
.str.136:
	.byte 0x53
	.byte 0x43
	.byte 0x4f
	.byte 0x52
	.byte 0x45
	.byte 0x00
	.type .str.136, @object
	.size .str.136, 6

.str.137:
	.byte 0x57
	.byte 0x41
	.byte 0x56
	.byte 0x45
	.byte 0x00
	.type .str.137, @object
	.size .str.137, 5

.str.138:
	.byte 0x4c
	.byte 0x49
	.byte 0x56
	.byte 0x45
	.byte 0x53
	.byte 0x00
	.type .str.138, @object
	.size .str.138, 6

.str.170:
	.byte 0x3d
	.byte 0x20
	.byte 0x31
	.byte 0x30
	.byte 0x30
	.byte 0x20
	.byte 0x50
	.byte 0x4f
	.byte 0x49
	.byte 0x4e
	.byte 0x54
	.byte 0x53
	.byte 0x00
	.type .str.170, @object
	.size .str.170, 13

.str.171:
	.byte 0x3d
	.byte 0x20
	.byte 0x33
	.byte 0x30
	.byte 0x20
	.byte 0x50
	.byte 0x4f
	.byte 0x49
	.byte 0x4e
	.byte 0x54
	.byte 0x53
	.byte 0x00
	.type .str.171, @object
	.size .str.171, 12

.str.172:
	.byte 0x3d
	.byte 0x20
	.byte 0x32
	.byte 0x30
	.byte 0x20
	.byte 0x50
	.byte 0x4f
	.byte 0x49
	.byte 0x4e
	.byte 0x54
	.byte 0x53
	.byte 0x00
	.type .str.172, @object
	.size .str.172, 12

.str.173:
	.byte 0x3d
	.byte 0x20
	.byte 0x31
	.byte 0x30
	.byte 0x20
	.byte 0x50
	.byte 0x4f
	.byte 0x49
	.byte 0x4e
	.byte 0x54
	.byte 0x53
	.byte 0x00
	.type .str.173, @object
	.size .str.173, 12

.str.205:
	.byte 0x44
	.byte 0x41
	.byte 0x56
	.byte 0x45
	.byte 0x43
	.byte 0x43
	.byte 0x20
	.byte 0x49
	.byte 0x4e
	.byte 0x56
	.byte 0x41
	.byte 0x44
	.byte 0x45
	.byte 0x52
	.byte 0x53
	.byte 0x00
	.type .str.205, @object
	.size .str.205, 16

.str.206:
	.byte 0x5a
	.byte 0x20
	.byte 0x58
	.byte 0x20
	.byte 0x4f
	.byte 0x52
	.byte 0x20
	.byte 0x41
	.byte 0x52
	.byte 0x52
	.byte 0x4f
	.byte 0x57
	.byte 0x53
	.byte 0x20
	.byte 0x4d
	.byte 0x4f
	.byte 0x56
	.byte 0x45
	.byte 0x00
	.type .str.206, @object
	.size .str.206, 19

.str.207:
	.byte 0x52
	.byte 0x45
	.byte 0x54
	.byte 0x55
	.byte 0x52
	.byte 0x4e
	.byte 0x2f
	.byte 0x53
	.byte 0x50
	.byte 0x41
	.byte 0x43
	.byte 0x45
	.byte 0x20
	.byte 0x46
	.byte 0x49
	.byte 0x52
	.byte 0x45
	.byte 0x53
	.byte 0x2c
	.byte 0x20
	.byte 0x45
	.byte 0x53
	.byte 0x43
	.byte 0x41
	.byte 0x50
	.byte 0x45
	.byte 0x20
	.byte 0x51
	.byte 0x55
	.byte 0x49
	.byte 0x54
	.byte 0x53
	.byte 0x00
	.type .str.207, @object
	.size .str.207, 33

.str.208:
	.byte 0x57
	.byte 0x52
	.byte 0x49
	.byte 0x54
	.byte 0x54
	.byte 0x45
	.byte 0x4e
	.byte 0x20
	.byte 0x49
	.byte 0x4e
	.byte 0x20
	.byte 0x43
	.byte 0x2b
	.byte 0x2b
	.byte 0x32
	.byte 0x30
	.byte 0x20
	.byte 0x57
	.byte 0x49
	.byte 0x54
	.byte 0x48
	.byte 0x20
	.byte 0x44
	.byte 0x41
	.byte 0x56
	.byte 0x45
	.byte 0x43
	.byte 0x43
	.byte 0x00
	.type .str.208, @object
	.size .str.208, 29

.str.209:
	.byte 0x42
	.byte 0x59
	.byte 0x20
	.byte 0x44
	.byte 0x41
	.byte 0x56
	.byte 0x45
	.byte 0x20
	.byte 0x41
	.byte 0x4c
	.byte 0x4c
	.byte 0x49
	.byte 0x53
	.byte 0x4f
	.byte 0x4e
	.byte 0x00
	.type .str.209, @object
	.size .str.209, 16

.str.280:
	.byte 0x20
	.byte 0x49
	.byte 0x4e
	.byte 0x56
	.byte 0x41
	.byte 0x44
	.byte 0x45
	.byte 0x44
	.byte 0x20
	.byte 0x00
	.type .str.280, @object
	.size .str.280, 10

.str.281:
	.byte 0x47
	.byte 0x41
	.byte 0x4d
	.byte 0x45
	.byte 0x20
	.byte 0x4f
	.byte 0x56
	.byte 0x45
	.byte 0x52
	.byte 0x00
	.type .str.281, @object
	.size .str.281, 10

.str.282:
	.byte 0x50
	.byte 0x52
	.byte 0x45
	.byte 0x53
	.byte 0x53
	.byte 0x20
	.byte 0x53
	.byte 0x50
	.byte 0x41
	.byte 0x43
	.byte 0x45
	.byte 0x00
	.type .str.282, @object
	.size .str.282, 12

.str.363:
	.byte 0x47
	.byte 0x45
	.byte 0x54
	.byte 0x20
	.byte 0x52
	.byte 0x45
	.byte 0x41
	.byte 0x44
	.byte 0x59
	.byte 0x00
	.type .str.363, @object
	.size .str.363, 10

	.section ".debug_line", "", @progbits, 1
