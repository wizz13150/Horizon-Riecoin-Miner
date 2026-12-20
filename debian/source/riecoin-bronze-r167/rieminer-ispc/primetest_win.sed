#!/usr/bin/sed -f
/^\t\.type/s/.*//
/^\t\.size/s/.*//
/^\t\.section\t\"/s/.*//
/^\t\.section\t.rodata/s/.*/\t\.section\t\.rodata/
# Preserve the Win64 nonvolatile low 128 bits of XMM6..15 at the public
# boundary. The inner ISPC body keeps its original instructions and convention.
# The 216-byte frame is 48 bytes of outgoing arguments, 160 saved XMM bytes,
# and 8 alignment bytes. Forward caller stack arguments from +256/+264.
# SEH describes this trampoline; the legacy inner ISPC body has no SEH data.
/^fermat_test\(512\)\?:/s/^\(fermat_test\(512\)\?\):.*/	.seh_proc \1\
\1:\
	subq	$216, %rsp\
	.seh_stackalloc 216\
	movdqu	%xmm6, 48(%rsp)\
	.seh_savexmm %xmm6, 48\
	movdqu	%xmm7, 64(%rsp)\
	.seh_savexmm %xmm7, 64\
	movdqu	%xmm8, 80(%rsp)\
	.seh_savexmm %xmm8, 80\
	movdqu	%xmm9, 96(%rsp)\
	.seh_savexmm %xmm9, 96\
	movdqu	%xmm10, 112(%rsp)\
	.seh_savexmm %xmm10, 112\
	movdqu	%xmm11, 128(%rsp)\
	.seh_savexmm %xmm11, 128\
	movdqu	%xmm12, 144(%rsp)\
	.seh_savexmm %xmm12, 144\
	movdqu	%xmm13, 160(%rsp)\
	.seh_savexmm %xmm13, 160\
	movdqu	%xmm14, 176(%rsp)\
	.seh_savexmm %xmm14, 176\
	movdqu	%xmm15, 192(%rsp)\
	.seh_savexmm %xmm15, 192\
	.seh_endprologue\
	movl	256(%rsp), %eax\
	movl	%eax, 32(%rsp)\
	movl	264(%rsp), %eax\
	movl	%eax, 40(%rsp)\
	call	\1_win64_body\
	movdqu	48(%rsp), %xmm6\
	movdqu	64(%rsp), %xmm7\
	movdqu	80(%rsp), %xmm8\
	movdqu	96(%rsp), %xmm9\
	movdqu	112(%rsp), %xmm10\
	movdqu	128(%rsp), %xmm11\
	movdqu	144(%rsp), %xmm12\
	movdqu	160(%rsp), %xmm13\
	movdqu	176(%rsp), %xmm14\
	movdqu	192(%rsp), %xmm15\
	addq	$216, %rsp\
	retq\
	.seh_endproc\
\1_win64_body:\
	push	%rdi\
	push	%rsi\
	mov	%rcx, %rdi\
	mov	%rdx, %rsi\
	mov	%r8, %rdx\
	mov	%r9, %rcx\
        mov     56\(%rsp\), %r8\
        mov     64\(%rsp\), %r9/
/^[a-zA-Z_0-9]*: # @/s/\(.*\)/\1\
	push	%rdi\
	push	%rsi/
/^\tretq/s/.*/\
	pop	%rsi\
	pop	%rdi\
	retq/
