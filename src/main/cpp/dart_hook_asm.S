/* Dart hook 汇编入口。帧布局（C 侧 regs[i] = sp + i*8）：
 *   0..7=x0..x7  8..15=d0..d7  16=x28(HEAP) 17=x15  18=x29 19=x30
 */
    .text

.macro HOOK_ENTRY name, handler, tramp
    .global \name
    .type   \name, %function
\name:
    sub     sp, sp, #0x120
    stp     x0, x1, [sp, #0x00]
    stp     x2, x3, [sp, #0x10]
    stp     x4, x5, [sp, #0x20]
    stp     x6, x7, [sp, #0x30]
    stp     d0, d1, [sp, #0x40]
    stp     d2, d3, [sp, #0x50]
    stp     d4, d5, [sp, #0x60]
    stp     d6, d7, [sp, #0x70]
    str     x28, [sp, #0x80]
    str     x15, [sp, #0x88]
    stp     x29, x30, [sp, #0x90]

    mov     x0, sp
    bl      \handler

    ldp     x0, x1, [sp, #0x00]
    ldp     x2, x3, [sp, #0x10]
    ldp     x4, x5, [sp, #0x20]
    ldp     x6, x7, [sp, #0x30]
    ldp     d0, d1, [sp, #0x40]
    ldp     d2, d3, [sp, #0x50]
    ldp     d4, d5, [sp, #0x60]
    ldp     d6, d7, [sp, #0x70]
    ldr     x28, [sp, #0x80]
    ldr     x15, [sp, #0x88]
    ldp     x29, x30, [sp, #0x90]
    add     sp, sp, #0x120

    adrp    x16, :got:\tramp
    ldr     x16, [x16, :got_lo12:\tramp]
    ldr     x16, [x16]
    br      x16
    .size   \name, . - \name
.endm

    HOOK_ENTRY dart_hook_asm_entry,     c_dart_handler,     g_trampoline_ptr
    HOOK_ENTRY dart_hook_applycd_entry, c_applycd_handler,  g_applycd_trampoline
    HOOK_ENTRY dart_hook_sheet_entry,   c_sheet_handler,    g_sheet_trampoline
    HOOK_ENTRY dart_hook_sclocal_entry, c_sclocal_handler,  g_sclocal_trampoline
