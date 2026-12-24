/*
 * 纯汇编 probe：raw syscall write，不调用任何 libc/PLT。
 * void dart_probe_raw(const char *tag, uint64_t v1, uint64_t v2)
 *
 * 帧布局（0x200）：
 *   0x00 tag ptr / 0x08 v1 / 0x10 v2 / 0x20 fd
 *   0x28 buf（0xD8 = 216 字节，到 0x100）
 *   0x100 x19 / 0x108 x20 / 0x110 x30
 * tag 拷贝限长 96 字节，绝不越界。
 */
    .text
    .global dart_probe_raw
    .type   dart_probe_raw, %function
dart_probe_raw:
    sub     sp, sp, #0x200
    stp     x19, x20, [sp, #0x100]  /* callee-saved */
    str     x30, [sp, #0x110]       /* lr */
    str     x0, [sp, #0x00]         /* tag */
    str     x1, [sp, #0x08]         /* v1 */
    str     x2, [sp, #0x10]         /* v2 */

    /* openat(AT_FDCWD, path, O_WRONLY|O_CREAT|O_APPEND, 0644) -> fd @0x20 */
    /* probe_path 是 .asciz 字符串本体，直接取地址（adrp+add），不能解引用 */
    mov     x0, #-100
    adrp    x1, probe_path
    add     x1, x1, :lo12:probe_path
    mov     x2, #0x441
    mov     x3, #0x1a4
    mov     x8, #56
    svc     #0
     cmn     x0, #4095
     b.cs    1f
     str     w0, [sp, #0x20]

     mov     x19, sp
     add     x19, x19, #0x28        /* buf */
     mov     x20, x19

     /* tag */
     ldr     x0, [sp, #0x00]
     mov     x2, #96                /* tag 最多 96 字节，防溢出 */
0:  ldrb    w1, [x0], #1
     cbz     w1, 2f
     strb    w1, [x20], #1
     sub     x2, x2, #1
     cbz     x2, 2f
     b       0b
2:  mov     w1, #' '
     strb    w1, [x20], #1
    ldr     x1, [sp, #0x08]
    bl      put_hex
    mov     w1, #' '
    strb    w1, [x20], #1
    ldr     x1, [sp, #0x10]
    bl      put_hex
    mov     w1, #'\n'
    strb    w1, [x20], #1

     /* write(fd, buf, len) */
     ldr     w0, [sp, #0x20]
     mov     x1, sp
     add     x1, x1, #0x28
     sub     x2, x20, x1
     mov     x8, #64
     svc     #0
     ldr     w0, [sp, #0x20]
     mov     x8, #57                /* close */
     svc     #0
1:
    ldp     x19, x20, [sp, #0x100]
    ldr     x30, [sp, #0x110]
    add     sp, sp, #0x200
    ret

/* x1=val, x20=写指针；破坏 x0,x1,x2 */
put_hex:
    mov     x2, #16
3:  sub     x2, x2, #1
    lsl     x3, x2, #2
    lsr     x0, x1, x3
    and     x0, x0, #0xf
    cmp     x0, #10
    b.lt    4f
    add     x0, x0, #87            /* 'a'-10 */
    b       5f
4:  add     x0, x0, #48            /* '0' */
5:  strb    w0, [x20], #1
    cbnz    x2, 3b
    ret
    .size   dart_probe_raw, . - dart_probe_raw

    .data
    .global probe_path
probe_path:
    .asciz "/data/user/0/io.github.ccch1mneyyy.dsh_app/files/dshgo_aot_probe.log"
