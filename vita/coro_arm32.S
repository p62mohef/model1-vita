@ Coroutine switch for 32-bit ARM (AAPCS, hard float): the callee-saved registers and FPSCR.
	.syntax unified
	.arm
	.fpu neon
	.text
	.global coro_switch
	.type coro_switch, %function
coro_switch:                @ (coro_ctx *from, coro_ctx *to)
	push {r4-r11, lr}
	sub sp, sp, #4          @ (r4-r11, lr: 36 bytes; 40 keeps the stack 8-aligned)
	vpush {d8-d15}
	vmrs r2, fpscr
	push {r2, r3}
	str sp, [r0]
	ldr sp, [r1]
	pop {r2, r3}
	vmsr fpscr, r2
	vpop {d8-d15}
	add sp, sp, #4
	pop {r4-r11, pc}
	.size coro_switch, .-coro_switch

	.global coro_start
	.type coro_start, %function
coro_start:                 @ r4: the function, r5: its argument
	mov r0, r5
	blx r4
	udf #0
	.size coro_start, .-coro_start
