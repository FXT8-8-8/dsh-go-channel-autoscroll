/*
 * dsh-go 渠道自动定位 —— Dart AOT inline hook（dsh-go 2.3.3 / Dart 3.13.5）
 *
 * 4 个 hook（只读采集或仅改 d0，不碰写屏障、不调 jumpTo）：
 *  1) showModelSheet(0x2d3be48)：面板打开时清残留
 *  2) _ChannelBar.build(0x3a675ec)：解出 shown 与 groups，得到选中下标与渠道数，
 *     按「采集到的真实总宽度 / 渠道数」估算 initialScrollOffset 并 arm
 *  3) ScrollController 构造内(0x1d073d8)：改写 d0(initialScrollOffset) 完成定位
 *  4) ScrollPosition.applyContentDimensions(0x259b4ec)：只读采集真实 maxScrollExtent + vdim
 *
 * 注意：g_*_trampoline 必须是非 static 全局符号，dart_hook_asm.S 通过 GOT 读取。
 */
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <android/log.h>

#define OFF_CHANNELBAR_BUILD 0x3a675ecULL
#define OFF_SC_LOCAL_IS      0x1d073d8ULL
#define OFF_SHEET_OPEN       0x2d3be48ULL
#define OFF_APPLY_CD         0x259b4ecULL

extern void dart_probe_raw(const char *tag, unsigned long long v1, unsigned long long v2);
extern void dart_hook_asm_entry(void);
extern void dart_hook_sheet_entry(void);
extern void dart_hook_sclocal_entry(void);
extern void dart_hook_applycd_entry(void);

/* 汇编 GOT 读取，必须 GLOBAL */
uintptr_t g_trampoline_ptr = 0;
uintptr_t g_applycd_trampoline = 0;
uintptr_t g_sheet_trampoline = 0;
uintptr_t g_sclocal_trampoline = 0;

static volatile int g_attach_armed = 0;
static volatile int g_sheet_opening = 0;
static volatile int g_sheet_detail = 0;
static volatile int g_found_index = -1;
static volatile int g_found_count = 0;
static volatile double g_est_target = -1.0;
static volatile double g_last_vdim = 411.4;
static volatile double g_last_total = -1.0;
static volatile int g_total_glen = -1;
static volatile int g_total_valid = 0;
static volatile double g_live_max = -1.0;
static volatile double g_est_maxs = -1.0;

static const unsigned char PRO_BUILD[16] = {
    0xfd,0x79,0xbf,0xa9,0xfd,0x03,0x0f,0xaa,0xef,0x21,0x00,0xd1,0xa1,0x83,0x1f,0xf8};
static const unsigned char PRO_SHEET[16] = {
    0xfd,0x79,0xbf,0xa9,0xfd,0x03,0x0f,0xaa,0xef,0x01,0x01,0xd1,0xa1,0x03,0x1f,0xf8};
static const unsigned char PRO_SCLOCAL[16] = {
    0xa0,0x03,0x1e,0xfc,0x45,0xf8,0x7f,0xd3,0xa2,0x78,0x1f,0x53,0x45,0x20,0x00,0x11};
static const unsigned char PRO_APPLYCD[16] = {
    0xfd,0x79,0xbf,0xa9,0xfd,0x03,0x0f,0xaa,0xef,0xc1,0x00,0xd1,0x60,0xc7,0x79,0xf9};

static uintptr_t g_seg_lo = 0, g_seg_hi = 0;
static uintptr_t file_off_to_addr(uint64_t file_off) {
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f) return 0;
    char line[512];
    uintptr_t result = 0;
    g_seg_lo = g_seg_hi = 0;
    while (fgets(line, sizeof(line), f)) {
        if (!strstr(line, "libapp.so") || !strstr(line, "r-xp")) continue;
        uintptr_t vs, ve, fo;
        if (sscanf(line, "%lx-%lx %*s %lx", &vs, &ve, &fo) == 3) {
            if (file_off >= fo && file_off < fo + (ve - vs)) {
                result = vs + (uintptr_t)(file_off - fo);
                g_seg_lo = vs; g_seg_hi = ve;
                break;
            }
        }
    }
    fclose(f);
    return result;
}

static int verify_bytes(uintptr_t addr, uint64_t file_off, uintptr_t lo, uintptr_t hi) {
    if (!lo || addr < lo || addr + 16 > hi) return -7;
    unsigned char b[16];
    memcpy(b, (void*)addr, 16);
    const unsigned char *want =
        (file_off == OFF_CHANNELBAR_BUILD) ? PRO_BUILD :
        (file_off == OFF_SHEET_OPEN)       ? PRO_SHEET :
        (file_off == OFF_SC_LOCAL_IS)      ? PRO_SCLOCAL :
        (file_off == OFF_APPLY_CD)         ? PRO_APPLYCD : 0;
    if (!want) return -6;
    if (memcmp(b, want, 16) == 0) return 0;
    unsigned long long got = 0, exp = 0;
    memcpy(&got, b, 8); memcpy(&exp, want, 8);
    dart_probe_raw("VBY", got, exp);
    return -5;
}

static int do_hook(uintptr_t target, uintptr_t handler, unsigned char *tramp,
                   uintptr_t *tramp_ptr_slot, uint64_t file_off,
                   uintptr_t lo, uintptr_t hi) {
    if (verify_bytes(target, file_off, lo, hi) != 0) return -10;
    unsigned char origin[16];
    memcpy(origin, (void*)target, 16);
    unsigned char patch[16] = {0x50,0,0,0x58, 0,0x02,0x1f,0xd6, 0,0,0,0,0,0,0,0};
    memcpy(patch+8, &handler, 8);
    memcpy(tramp, origin, 16);
    uintptr_t back = target + 16;
    unsigned char bp[16] = {0x50,0,0,0x58, 0,0x02,0x1f,0xd6, 0,0,0,0,0,0,0,0};
    memcpy(bp+8, &back, 8);
    memcpy(tramp+16, bp, 16);
    *tramp_ptr_slot = (uintptr_t)tramp;
    if (mprotect(tramp, 4096, PROT_READ | PROT_EXEC) != 0) return -1;
    __builtin___clear_cache((char*)tramp, (char*)(tramp+32));
    long page = sysconf(_SC_PAGESIZE);
    uintptr_t ps = target & ~(uintptr_t)(page-1);
    uintptr_t pend = target + 16;
    size_t plen = (pend - ps + (uintptr_t)page - 1) & ~(uintptr_t)(page-1);
    if (mprotect((void*)ps, plen, PROT_READ|PROT_WRITE) != 0) return -2;
    memcpy((void*)target, patch, 16);
    if (mprotect((void*)ps, plen, PROT_READ|PROT_EXEC) != 0) return -3;
    __builtin___clear_cache((char*)target, (char*)(target+16));
    return 0;
}

static unsigned char *alloc_exec_stub(void) {
    void *p = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return (p == MAP_FAILED) ? 0 : (unsigned char *)p;
}

static int page_mapped(unsigned long long addr) {
    unsigned long long page = addr & ~0xfffULL;
    unsigned char vec = 0;
    register long x0 __asm__("x0") = (long)page;
    register long x1 __asm__("x1") = 4096;
    register long x2 __asm__("x2") = (long)&vec;
    register long x8 __asm__("x8") = 232;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x8) : "cc", "memory");
    return x0 == 0;
}

struct dsh_iovec { void *base; unsigned long long len; };
static volatile long g_pid = 0;
static long get_self_pid(void) {
    register long x0 __asm__("x0");
    register long x8 __asm__("x8") = 172;
    __asm__ volatile("svc #0" : "=r"(x0) : "r"(x8) : "cc", "memory");
    return x0;
}
static int safe_read(unsigned long long src, void *dst, unsigned long long n) {
    struct dsh_iovec l, r;
    if (!g_pid) g_pid = get_self_pid();
    l.base = dst; l.len = n;
    r.base = (void*)src; r.len = n;
    register long x0 __asm__("x0") = g_pid;
    register long x1 __asm__("x1") = (long)&l;
    register long x2 __asm__("x2") = 1;
    register long x3 __asm__("x3") = (long)&r;
    register long x4 __asm__("x4") = 1;
    register long x5 __asm__("x5") = 0;
    register long x8 __asm__("x8") = 270;
    __asm__ volatile("svc #0" : "+r"(x0)
        : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8) : "cc", "memory");
    return x0 == (long)n;
}

/* 面板配置与动态值：dsh_app 私有目录（本进程可读写，SELinux 放行）。
 * 内容由 MainHook 的 CfgProvider 桥与面板双向同步；用纯 syscall 读写，避免在 Dart 线程调 stdio。 */
#define CFG_PATH "/data/user/0/io.github.ccch1mneyyy.dsh_app/files/cas.cfg"
#define LIVE_PATH "/data/user/0/io.github.ccch1mneyyy.dsh_app/files/cas.live"

static long sys_open(const char *path, int flags, int mode) {
    register long x0 __asm__("x0") = -100; /* AT_FDCWD */
    register long x1 __asm__("x1") = (long)path;
    register long x2 __asm__("x2") = flags;
    register long x3 __asm__("x3") = mode;
    register long x8 __asm__("x8") = 56; /* openat(dirfd, path, flags, mode) */
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x8) : "cc", "memory");
    return x0;
}
static long sys_read(long fd, void *buf, unsigned long n) {
    register long x0 __asm__("x0") = fd;
    register long x1 __asm__("x1") = (long)buf;
    register long x2 __asm__("x2") = n;
    register long x8 __asm__("x8") = 63; /* read */
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x8) : "cc", "memory");
    return x0;
}
static long sys_write(long fd, const void *buf, unsigned long n) {
    register long x0 __asm__("x0") = fd;
    register long x1 __asm__("x1") = (long)buf;
    register long x2 __asm__("x2") = n;
    register long x8 __asm__("x8") = 64; /* write */
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x8) : "cc", "memory");
    return x0;
}
static long sys_close(long fd) {
    register long x0 __asm__("x0") = fd;
    register long x8 __asm__("x8") = 57; /* close */
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "cc", "memory");
    return x0;
}
static double parse_num(const char *s, int len) {
    if (len <= 0) return -1.0;
    double v = 0.0; int i = 0, dot = 0, frac = 1;
    if (s[0] == '-') return -1.0;
    for (; i < len; i++) {
        char c = s[i];
        if (c == '|' || c == '\n' || c == '\r' || c == ' ') break;
        if (c == '.') { if (dot) return -1.0; dot = 1; continue; }
        if (c < '0' || c > '9') return -1.0;
        if (dot) { v += (double)(c - '0') / (double)(frac * 10); frac *= 10; }
        else v = v * 10.0 + (double)(c - '0');
    }
    return v > 0.0 ? v : -1.0;
}
/* 读 cfg：返回 3 个值，-1 表示留空（动态）。 */
static void read_cfg(double *total, double *width, double *count) {
    *total = *width = *count = -1.0;
    long fd = sys_open(CFG_PATH, 0, 0); /* O_RDONLY */
    dart_probe_raw("CFGo", (unsigned long long)fd, 0);
    if (fd < 0) return;
    char buf[128];
    long n = sys_read(fd, buf, sizeof(buf) - 1);
    sys_close(fd);
    if (n <= 0) return;
    buf[n] = 0;
    int field = 0, start = 0;
    for (int i = 0; i <= n && field < 3; i++) {
        if (i == n || buf[i] == '|' || buf[i] == '\n') {
            double v = parse_num(buf + start, i - start);
            if (field == 0) *total = v;
            else if (field == 1) *width = v;
            else *count = v;
            field++; start = i + 1;
        }
    }
}
static void write_live(double total, double width, double count) {
    long fd = sys_open(LIVE_PATH, 0x241, 0666); /* O_WRONLY|O_CREAT|O_TRUNC：只保留最新一行 */
    dart_probe_raw("LIVo", (unsigned long long)fd, 0);
    if (fd < 0) return;
    char buf[128];
    int n = snprintf(buf, sizeof(buf), "%.1f|%.1f|%.0f\n", total, width, count);
    if (n > 0) sys_write(fd, buf, (unsigned long)n);
    sys_close(fd);
}

static int safe_str(unsigned long long base, unsigned int comp, char *out, int cap, unsigned long long hib) {
    (void)base;
    if ((comp & 7U) != 1U) return 0;
    unsigned long long sf = hib + (comp & 0xfffffffeULL);
    if (sf <= hib || sf >= hib + 0x40000000ULL) return 0;
    if (!page_mapped(sf)) return 0;
    unsigned int hdr, len_smi;
    if (!safe_read(sf, &hdr, 4)) return 0;
    if (!safe_read(sf + 8, &len_smi, 4)) return 0;
    unsigned int cid = (hdr >> 12) & 0xfffffU;
    unsigned int len = len_smi >> 1;
    if (cid != 94U && cid != 95U) return 0;
    if (len == 0 || (int)len >= cap) return 0;
    char tmp[128];
    unsigned long long dsize = (cid == 95U) ? (unsigned long long)len * 2ULL : (unsigned long long)len;
    if (dsize == 0 || dsize > sizeof(tmp)) return 0;
    if (!safe_read(sf + 16, tmp, dsize)) return 0;
    for (unsigned int k = 0; k < len; k++) out[k] = (cid == 95U) ? tmp[k * 2] : tmp[k];
    out[len] = 0;
    return (int)len;
}

/* handler 1：_ChannelBar.build */
void c_dart_handler(uintptr_t *regs) {
    static volatile int log_count = 0;
    int log_this = 0;
    if (log_count < 2) { log_count++; log_this = 1; }
    else if (g_sheet_detail) { log_this = 1; g_sheet_detail = 0; }

    uintptr_t r1 = regs[1];
    unsigned int heap32 = (unsigned int)regs[16];
    unsigned long long hib = (unsigned long long)heap32 << 32;
    if (hib == 0 || hib > 0x80000000000ULL) return;
    if ((r1 & 7) != 1) return;
    if (r1 < hib || r1 >= hib + 0x80000000ULL) return;

    unsigned int shown_c, groups_c;
    if (!safe_read((unsigned long long)r1 + 0xf, &shown_c, 4)) return;
    if (!safe_read((unsigned long long)r1 + 0xb, &groups_c, 4)) return;
    if (log_this) dart_probe_raw("CB", shown_c, groups_c);

    unsigned int glen_smi, gdata_c;
    if ((groups_c & 7U) != 1U) return;
    unsigned long long gf = hib + (groups_c & 0xfffffffeULL);
    if (gf <= hib || gf >= hib + 0x40000000ULL) return;
    if (!page_mapped(gf)) return;
    if (!safe_read(gf + 0xc, &glen_smi, 4)) return;
    if (!safe_read(gf + 0x10, &gdata_c, 4)) return;
    unsigned int glen = glen_smi >> 1;
    if (log_this) dart_probe_raw("GL", glen, gdata_c);
    if ((gdata_c & 7U) != 1U || glen == 0 || glen > 40) return;
    unsigned long long af = hib + (gdata_c & 0xfffffffeULL);
    if (af <= hib || af >= hib + 0x40000000ULL) return;
    if (!page_mapped(af) || !page_mapped(af + 0x10 + (unsigned long long)glen * 4)) return;

    unsigned int cand[4];
    if (!safe_read((unsigned long long)r1 + 0x7,  &cand[0], 4)) return;
    if (!safe_read((unsigned long long)r1 + 0xb,  &cand[1], 4)) return;
    if (!safe_read((unsigned long long)r1 + 0xf,  &cand[2], 4)) return;
    if (!safe_read((unsigned long long)r1 + 0x13, &cand[3], 4)) return;
    int found = 0;
    for (unsigned int i = 0; i < glen && !found; i++) {
        unsigned int e;
        if (!safe_read(af + 0x10 + i * 4, &e, 4)) continue;
        if ((e & 7U) != 1U) continue;
        unsigned long long ef = hib + (e & 0xfffffffeULL);
        if (ef <= hib || ef >= hib + 0x40000000ULL) continue;
        if (!page_mapped(ef)) continue;
        unsigned int hdr;
        if (!safe_read(ef, &hdr, 4)) continue;
        if (((hdr >> 12) & 0xfffffU) != 4060U) continue;
        unsigned int s[3];
        if (!safe_read(ef + 0x8,  &s[0], 4)) continue;
        if (!safe_read(ef + 0xc,  &s[1], 4)) continue;
        if (!safe_read(ef + 0x10, &s[2], 4)) continue;
        for (int a = 0; a < 4 && !found; a++) {
            char sh[64];
            int sl = safe_str(hib, cand[a], sh, sizeof(sh), hib);
            if (sl <= 0) continue;
            for (int b = 0; b < 3 && !found; b++) {
                char idb[64];
                int il = safe_str(hib, s[b], idb, sizeof(idb), hib);
                if (il != sl || memcmp(idb, sh, (size_t)sl) != 0) continue;
                found = 1;
                if (log_this) dart_probe_raw(sh, i, (unsigned long long)a * 4 + b);
                dart_probe_raw("IDX", ((unsigned long long)i << 32) | (unsigned long long)a,
                                     (unsigned long long)b | ((unsigned long long)glen << 4));
                g_found_index = (int)i;
                g_found_count = (int)glen;
                g_sheet_opening = 1;
                g_attach_armed = 1;
                double vdim = (g_last_vdim >= 405.0 && g_last_vdim <= 420.0) ? g_last_vdim : 411.4;
                double cfg_total, cfg_width, cfg_count;
                read_cfg(&cfg_total, &cfg_width, &cfg_count);
                double total = -1.0;
                int total_src = 0;
                double step_chk = (g_last_total > 0.0) ? (g_last_total / (double)glen) : -1.0;
                if (g_total_valid && g_total_glen == (int)glen
                    && g_last_total > 0.0 && step_chk >= 70.0 && step_chk <= 140.0) {
                    total = g_last_total;
                    total_src = 1;
                }
                if (cfg_total > 0.0) { total = cfg_total; total_src = 4; }
                if (total <= 0.0) {
                    total = (double)glen * 110.0;
                    total_src = 3;
                }
                double est_count = (cfg_count > 0.0) ? cfg_count : (double)glen;
                double maxs = total - vdim;
                if (maxs < 0.0) maxs = 0.0;
                g_est_maxs = maxs; /* 与注入夹取同源：含 cfg 覆盖的边界 */
                int is_last = ((int)i + 1 == (int)glen);
                double tgt = -1.0;
                if (is_last && total_src == 1 && maxs > 0.0) {
                    tgt = maxs - 15.0;
                }
                if (tgt < 0.0) {
                    double step = (cfg_width > 0.0) ? cfg_width : (total / est_count);
                    tgt = (double)i * step + step / 2.0 - vdim / 2.0;
                }
                if (tgt < 0.0) tgt = 0.0;
                if (tgt > maxs) tgt = maxs;
                double safe_cap = maxs - (is_last ? 15.0 : 45.0);
                if (safe_cap < 0.0) safe_cap = 0.0;
                if (tgt > safe_cap) tgt = safe_cap;
                g_est_target = tgt;
                uint64_t tb; memcpy(&tb, &tgt, 8);
                dart_probe_raw("EST", (unsigned long long)tb,
                               (unsigned long long)(unsigned)(i | (total_src << 24)));
            }
        }
    }
    if (!found) {
        g_attach_armed = 0;
        if (log_this) dart_probe_raw("MISS", shown_c, glen);
    }
}

/* handler 13：showModelSheet */
void c_sheet_handler(uintptr_t *regs) {
    (void)regs;
    g_sheet_detail = 1;
    g_est_target = -1.0;
    g_est_maxs = -1.0;
    g_attach_armed = 0;
    g_sheet_opening = 0;
    g_live_max = -1.0;
    dart_probe_raw("SHEET", 1, 0);
}

/* handler 15：ScrollController 构造内改写 d0 */
void c_sclocal_handler(uintptr_t *regs) {
    if (!g_attach_armed || g_est_target < 0.0) return;
    double off = g_est_target;
    int is_last = (g_found_index >= 0 && g_found_count > 0 && g_found_index + 1 == g_found_count);
    double margin = is_last ? 15.0 : 45.0;
    double dyn_max = -1.0;
    if (g_est_maxs > 0.0) {
        /* 与估算同源：cfg 覆盖的总宽边界也在这里生效，不被真实 max 夹没 */
        dyn_max = g_est_maxs - margin;
    } else if (g_total_valid && g_total_glen == g_found_count && g_last_total > 0.0 && g_last_vdim > 0.0) {
        dyn_max = g_last_total - g_last_vdim - margin;
    } else if (g_live_max > 0.0) {
        dyn_max = g_live_max - margin;
    }
    if (dyn_max > 0.0 && off > dyn_max) off = dyn_max;
    if (off < 0.0) off = 0.0;
    uint64_t bits; memcpy(&bits, &off, 8);
    regs[8] = bits;
    g_attach_armed = 0;
    g_est_target = -1.0;
    dart_probe_raw("SCL", bits, (unsigned long long)regs[1]);
}

/* handler 4：applyContentDimensions —— 只读采集真实总宽度 */
void c_applycd_handler(uintptr_t *regs) {
    uintptr_t pos = regs[1];
    unsigned int heap32 = (unsigned int)regs[16];
    unsigned long long hib = (unsigned long long)heap32 << 32;
    if (hib == 0 || hib > 0x80000000000ULL) return;
    if ((pos & 7) != 1 || pos < hib || pos >= hib + 0x80000000ULL) return;

    double p0 = 0.0, p1 = 0.0;
    uint64_t b0 = regs[8], b1 = regs[9];
    memcpy(&p0, &b0, 8); memcpy(&p1, &b1, 8);
    double maxse = p0 > p1 ? p0 : p1;

    unsigned int vd_c = 0;
    if (!safe_read(pos + 0x43, &vd_c, 4)) return;
    double vdim = 0.0;
    if ((vd_c & 7U) == 1U) {
        unsigned long long vd_o = hib + (vd_c & 0xfffffffeULL);
        if (!safe_read(vd_o + 8, &vdim, 8)) vdim = 0.0;
    }
    if (vdim < 405.0 || vdim > 420.0) return;
    if (maxse <= 0.0) {
        unsigned int mx_c = 0;
        if (safe_read(pos + 0x33, &mx_c, 4) && (mx_c & 7U) == 1U) {
            unsigned long long mx_o = hib + (mx_c & 0xfffffffeULL);
            safe_read(mx_o + 8, &maxse, 8);
        }
    }
    if (maxse < 50.0 || maxse > 6000.0) return;

    if (g_sheet_opening && g_found_count > 0) {
        double tot = maxse + vdim;
        double st = tot / (double)g_found_count;
        if (st >= 70.0 && st <= 140.0) {
            g_live_max = maxse;
            g_last_vdim = vdim;
            g_last_total = tot;
            g_total_glen = g_found_count;
            g_total_valid = 1;
            g_sheet_opening = 0;
            write_live(tot, st, (double)g_found_count);
            uint64_t mb; memcpy(&mb, &maxse, 8);
            dart_probe_raw("AC0", mb, 0);
        }
    } else if (!g_sheet_opening) {
        g_live_max = -1.0;
    }
}

/* ================== JNI 入口 ================== */
static volatile int g_ok_build = 0, g_ok_applycd = 0, g_ok_sheet = 0, g_ok_sclocal = 0;

void Java_io_github_fxt88_dshgo_channelautoscroll_MainHook_nativeInstall(void *env, void *thiz) {
    (void)env; (void)thiz;
    if (g_ok_build && g_ok_applycd && g_ok_sheet && g_ok_sclocal) return;
    uintptr_t a1 = 0, l1 = 0, h1 = 0;
    uintptr_t a4 = 0, l4 = 0, h4 = 0;
    uintptr_t a13 = 0, l13 = 0, h13 = 0;
    uintptr_t a15 = 0, l15 = 0, h15 = 0;
    if (!g_ok_build)   { a1  = file_off_to_addr(OFF_CHANNELBAR_BUILD); l1  = g_seg_lo; h1  = g_seg_hi; }
    if (!g_ok_applycd) { a4  = file_off_to_addr(OFF_APPLY_CD);         l4  = g_seg_lo; h4  = g_seg_hi; }
    if (!g_ok_sheet)   { a13 = file_off_to_addr(OFF_SHEET_OPEN);       l13 = g_seg_lo; h13 = g_seg_hi; }
    if (!g_ok_sclocal) { a15 = file_off_to_addr(OFF_SC_LOCAL_IS);      l15 = g_seg_lo; h15 = g_seg_hi; }
    unsigned char *t1  = g_ok_build   ? 0 : alloc_exec_stub();
    unsigned char *t4  = g_ok_applycd ? 0 : alloc_exec_stub();
    unsigned char *t13 = g_ok_sheet   ? 0 : alloc_exec_stub();
    unsigned char *t15 = g_ok_sclocal ? 0 : alloc_exec_stub();
    int r1  = (!g_ok_build   && a1  && t1)  ? do_hook(a1,  (uintptr_t)dart_hook_asm_entry,    t1,  &g_trampoline_ptr,     OFF_CHANNELBAR_BUILD, l1,  h1)  : 0;
    int r4  = (!g_ok_applycd && a4  && t4)  ? do_hook(a4,  (uintptr_t)dart_hook_applycd_entry,t4,  &g_applycd_trampoline, OFF_APPLY_CD,         l4,  h4)  : 0;
    int r13 = (!g_ok_sheet   && a13 && t13) ? do_hook(a13, (uintptr_t)dart_hook_sheet_entry,  t13, &g_sheet_trampoline,   OFF_SHEET_OPEN,       l13, h13) : 0;
    int r15 = (!g_ok_sclocal && a15 && t15) ? do_hook(a15, (uintptr_t)dart_hook_sclocal_entry,t15, &g_sclocal_trampoline, OFF_SC_LOCAL_IS,      l15, h15) : 0;
    dart_probe_raw("HOOK", (unsigned)r1 | ((unsigned)r4 << 8) | ((unsigned)r13 << 16) | ((unsigned)r15 << 24), 0);
    if (r1 == 0)  g_ok_build = 1;
    if (r4 == 0)  g_ok_applycd = 1;
    if (r13 == 0) g_ok_sheet = 1;
    if (r15 == 0) g_ok_sclocal = 1;
}
