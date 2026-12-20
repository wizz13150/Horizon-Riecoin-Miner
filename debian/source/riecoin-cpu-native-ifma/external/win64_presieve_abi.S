// Win64 boundary for the imported remainder and Fermat routines. Their numerical
// core uses SysV-style volatile XMM6..15, but the existing Windows argument
// shims preserve only RDI/RSI. Microsoft x64 requires the low 128 bits of
// XMM6..15 to survive a call. Upper YMM bits remain volatile.
// Build must rename the four original symbols to horizon_unchecked_* first.
// No arithmetic, vector grouping, or candidate semantics are changed here.
.text
.macro guarded public,raw
.globl \public
.seh_proc \public
\public:
 subq $216,%rsp
 .seh_stackalloc 216
 .set slot,48
 .irp reg,6,7,8,9,10,11,12,13,14,15
  movdqa %xmm\reg,slot(%rsp)
  .seh_savexmm %xmm\reg,slot
  .set slot,slot+16
 .endr
 .seh_endprologue
 // Copy the fifth and sixth arguments into the outgoing shadow area.
 movq 256(%rsp),%rax
 movq %rax,32(%rsp)
 movq 264(%rsp),%rax
 movq %rax,40(%rsp)
 call \raw
 .set slot,48
 .irp reg,6,7,8,9,10,11,12,13,14,15
  movdqa slot(%rsp),%xmm\reg
  .set slot,slot+16
 .endr
 addq $216,%rsp
 ret
.seh_endproc
.endm
guarded rie_mod_1s_2p_4times,horizon_unchecked_rie_mod_1s_2p_4times
guarded rie_mod_1s_2p_8times,horizon_unchecked_rie_mod_1s_2p_8times
guarded fermat_test,horizon_unchecked_fermat_test
guarded fermat_test512,horizon_unchecked_fermat_test512
