#include "boot_trace.h"

#ifdef __riscv
extern "C" void ap01StockLog(unsigned kind, unsigned value) {
    ap01BootEvent(Ap01BootEvent::StockLog, static_cast<int32_t>((kind << 24) | value));
}

extern "C" void ap01StockPairLog(unsigned wifi, unsigned online, unsigned paired, unsigned retry) {
    ap01StockLog(1, (retry << 16) | ((paired != 0) << 9) | ((online != 0) << 8) | wifi);
}

// These windows are pinned to 0055 by the packager. Each ends in a stock call,
// so its incoming return address is also the stock continuation. Keep all
// integer arguments and volatile results around the integer-only observation.
asm(R"(
    .macro observe_integer direction
    .set .Lap01offset, 0
    .irp reg,ra,t0,t1,t2,t3,t4,t5,t6,a0,a1,a2,a3,a4,a5,a6,a7
    \direction\()w \reg, .Lap01offset(sp)
    .set .Lap01offset, .Lap01offset+4
    .endr
    .endm

    .macro save_observation
    addi sp, sp, -64
    observe_integer s
    .endm

    .macro restore_observation
    observe_integer l
    addi sp, sp, 64
    .endm

    .macro probe name
    .section .text.ap01StockBootProbes,"ax",@progbits
    .balign 2
    .global \name
    .type \name, @function
\name:
    addi sp, sp, -16
    sw ra, 12(sp)
    .endm

    .macro leave_probe name
    lw ra, 12(sp)
    addi sp, sp, 16
    ret
    .size \name, .-\name
    .endm

    .macro stock_call address
    li ra, \address
    jalr ra
    .endm

    probe ap01StockPair
    sw a5, 8(sp)
    li a0, 3
    stock_call 0xa007e5ee
    stock_call 0xa00afe56
    save_observation
    mv a2, a0
    lw a0, 72(sp)
    mv a1, s5
    lbu a3, 0(s4)
    call ap01StockPairLog
    restore_observation
    leave_probe ap01StockPair

    probe ap01StockLogoCleanup
    save_observation
    li a0, 2
    li a1, 0
    call ap01StockLog
    restore_observation
    stock_call 0xa00b9d42
    save_observation
    li a0, 3
    li a1, 0
    call ap01StockLog
    restore_observation
    mv a0, s6
    li a1, 0
    stock_call 0xa007f712
    leave_probe ap01StockLogoCleanup

    .macro lookup_probe name kind tag
    probe \name
    addi a2, s0, -20
    li a1, \tag
    stock_call 0xa00b9cca
    save_observation
    snez a1, a0
    lw a2, -20(s0)
    snez a2, a2
    slli a2, a2, 1
    or a1, a1, a2
    li a0, \kind
    call ap01StockLog
    restore_observation
    leave_probe \name
    .endm

    lookup_probe ap01StockLogoLookup, 4, 9
    lookup_probe ap01StockHomeLookup, 5, 1
    lookup_probe ap01StockMiHomeLookup, 6, 1
)");
#endif
