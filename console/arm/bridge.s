@ Between the translated program and C, on ARM. The registers of the program: see console/to_arm.py. The offsets into
@ the context at r10: console/rt/psprecomp/cpu.h.
	.syntax unified
	.arch armv6k
	.fpu vfpv2
	.arm
	.text
	.align 2

@ The program calls the firmware: r12 is the number of the function.
	.globl rt_hle
rt_hle:
	add r11, r10, #16
	stmia r11, {r0-r3, r9}
	str sp, [r10, #116]
	str lr, [r10, #124]
	ldr sp, [r10, #160]
	mov r0, r12
	bl rt_hle_c
	vldr s0, [r10, #164]
	ldr r4, [r10, #8]
	ldr sp, [r10, #116]
	ldr pc, [r10, #124]

@ One of the program's text routines begins, which C may do instead: r12 is which (console/ps2/english.c).
	.globl rt_hook
rt_hook:
	add r11, r10, #16
	stmia r11, {r0-r3, r9}
	str sp, [r10, #116]
	str lr, [r10, #124]
	ldr sp, [r10, #160]
	vpush {s0-s15}
	mov r0, r12
	bl rt_hook_c
	vpop {s0-s15}
	movs r12, r0
	ldr sp, [r10, #116]
	ldr lr, [r10, #124]
	ldreq r4, [r10, #8]
	bxeq lr
	add r11, r10, #16
	ldmia r11, {r0-r3, r9}
	bx r12

@ C calls the program: rt_enter_guest(context, code)
	.globl rt_enter_guest
rt_enter_guest:
	push {r4-r11, lr}
	vpush {d8-d15}
	mov r10, r0
	mov r11, r1
	ldr r12, [r10, #160]
	push {r12}
	str sp, [r10, #160]
	ldr r4, [r10, #8]
	add r12, r10, #64
	ldmia r12, {r5-r8}
	add r12, r10, #16
	ldmia r12, {r0-r3, r9}
	ldr sp, [r10, #116]
	adr lr, 1f
	bx r11
1:	str r4, [r10, #8]
	ldr sp, [r10, #160]
	pop {r12}
	str r12, [r10, #160]
	vpop {d8-d15}
	pop {r4-r11, pc}

@ rt_switch(&from, to)
	.globl rt_switch
rt_switch:
	push {r4-r11, lr}
	vpush {d8-d15}
	str sp, [r0]
	mov sp, r1
	vpop {d8-d15}
	pop {r4-r11, pc}

	.globl rt_stack_new
rt_stack_new:
	bic r0, r0, #7
	sub r0, r0, #100            @ d8-d15, r4-r11, pc: what rt_switch takes off, which leaves the stack in eights
	str r1, [r0, #96]
	bx lr

@ A jump through a pointer: r12 is the PSP's address of the function. The game's own registers stay as they are.
	.globl rt_jump
rt_jump:
	str r0, [r10, #144]
	ldr r11, =0x9E3779B1
	ldr r0, =jump_shift
	mul r11, r12, r11
	ldr r0, [r0]
	mov r0, r11, lsr r0
	ldr r11, =jump_table
	add r11, r11, r0, lsl #3
1:	ldr r0, [r11], #8
	cmp r0, r12
	ldreq r11, [r11, #-4]
	ldreq r0, [r10, #144]
	bxeq r11
	cmp r0, #0
	bne 1b
	mov r0, r12
	mov r1, lr
	ldr sp, [r10, #160]
	bl rt_missing

	.globl rt_null
rt_null:
	mov r0, #0
	mov r1, lr
	ldr sp, [r10, #160]
	bl rt_missing

	.globl rt_break
rt_break:
	mov r0, r11
	mov r1, lr
	ldr sp, [r10, #160]
	bl rt_broken

@ An instruction of the vector unit: r11 is what does it, r12 its value. C leaves s16 and up alone.
	.globl rt_vfpu
rt_vfpu:
	push {r0-r4, lr}
	vpush {s0-s15}
	mov r4, sp
	bic sp, sp, #7
	mov r0, r10
	mov r1, r12
	blx r11
	mov sp, r4
	vpop {s0-s15}
	pop {r0-r4, pc}

@ At the head of a loop, now and then: may another thread run? $ra is in the context, and everything else is kept.
	.globl rt_tick
rt_tick:
	push {r0-r4, r9, lr}
	vpush {s0-s15}
	ldr r0, [r10, #148]
	push {r0}
	str sp, [r10, #116]
	ldr sp, [r10, #160]
	bl rt_tick_c
	ldr sp, [r10, #116]
	pop {lr}
	vpop {s0-s15}
	pop {r0-r4, r9, r12}
	bx r12

@ A seldom instruction done by C: r11 = f(context, r11, r12)
	.macro slow name
	.globl rt_\name
rt_\name:
	push {r0-r4, lr}
	mov r4, sp
	bic sp, sp, #7
	mov r0, r10
	mov r1, r11
	mov r2, r12
	bl rt_\name\()_c
	mov r11, r0
	mov sp, r4
	pop {r0-r4, pc}
	.endm
	slow div
	slow divu
	slow madd
	slow maddu
	slow msub
	slow msubu
	slow bitrev
	slow lwl
	slow lwr
	slow swl
	slow swr
	.ltorg

	.section .note.GNU-stack, "", %progbits
