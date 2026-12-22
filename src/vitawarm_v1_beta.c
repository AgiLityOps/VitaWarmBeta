#include <psp2kern/ctrl.h>
#include <psp2kern/display.h>
#include <psp2kern/io/fcntl.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/kernel/sysmem/memtype.h>
#include <psp2kern/kernel/threadmgr/thread.h>
#include <psp2kern/types.h>

/*
 * *KERNEL plugin. No hooks. Starts off. The thread polls the hotkey.
 * module_start does not touch MMIO and does not open ux0.
 */

#define VW_PAGE 0x1000u
#define VW_GREEN 0x190u
#define VW_BLUE 0x0E6u
#define VW_IDENTITY 0x200u
#define VW_HOTKEY (SCE_CTRL_SELECT | SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)
#define VW_LOG "ux0:data/VitaWarm/vitawarm_v1_beta.txt"

static volatile int g_stop;
static volatile int g_enabled;
static SceUID g_thread = -1;
static int g_last_err;

static int value_ok(uint32_t value) {
    return value == VW_GREEN || value == VW_BLUE || value == VW_IDENTITY;
}

static int off_refused(uint32_t off) {
    return off == 0x40u || off == 0x54u || off == 0x58u || off == 0x90u;
}

static int paddr_ok(uint32_t pa) {
    return pa == 0xE3101000u || pa == 0xE3102000u || pa == 0xE5020000u || pa == 0xE5021000u || pa == 0xE5022000u;
}

static void zero_bytes(void *dst, unsigned n) {
    unsigned char *p = (unsigned char *)dst;
    unsigned i;
    for (i = 0; i < n; i++) {
        p[i] = 0;
    }
}

static unsigned slen(const char *s) {
    unsigned n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static void log_line(const char *s) {
    SceUID fd = ksceIoOpen(VW_LOG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
    if (fd < 0) {
        return;
    }
    ksceIoWrite(fd, s, slen(s));
    ksceIoClose(fd);
}

static void log_err(int rc) {
    char line[16];
    static const char hex[] = "0123456789ABCDEF";
    unsigned v = (unsigned)rc;
    unsigned i;
    if (rc == g_last_err) {
        return;
    }
    g_last_err = rc;
    line[0] = 'E';
    line[1] = 'R';
    line[2] = 'R';
    line[3] = ' ';
    for (i = 0; i < 8u; i++) {
        line[4u + i] = hex[(v >> (28u - 4u * i)) & 0xFu];
    }
    line[12] = '\n';
    line[13] = 0;
    log_line(line);
}

static void log_reapply(uint32_t a148, uint32_t a158, uint32_t b148, uint32_t b158) {
    char line[56];
    static const char hex[] = "0123456789ABCDEF";
    uint32_t w[4];
    unsigned i;
    unsigned p = 0;
    const char *tag = "REAPPLY";
    w[0] = a148;
    w[1] = a158;
    w[2] = b148;
    w[3] = b158;
    while (*tag && p < sizeof(line) - 1u) {
        line[p++] = *tag++;
    }
    for (i = 0; i < 4u && p + 10u < sizeof(line); i++) {
        unsigned b;
        line[p++] = ' ';
        for (b = 0; b < 8u; b++) {
            line[p++] = hex[(w[i] >> (28u - 4u * b)) & 0xFu];
        }
    }
    line[p++] = '\n';
    line[p] = 0;
    log_line(line);
}

static int load32(const volatile uint32_t *page, uint32_t off, const uint32_t *allow, unsigned nallow, uint32_t *out) {
    unsigned i;
    uint32_t value;
    int ok = 0;
    if (page == 0 || out == 0 || allow == 0 || off_refused(off) || (off & 3u) != 0u || off >= VW_PAGE) {
        return -21;
    }
    for (i = 0; i < nallow; i++) {
        if (allow[i] == off) {
            ok = 1;
            break;
        }
    }
    if (!ok) {
        return -23;
    }
    asm volatile("dmb sy" ::: "memory");
    value = *(const volatile uint32_t *)((uintptr_t)page + off);
    asm volatile("dmb sy" ::: "memory");
    *out = value;
    return 0;
}

static int store_148(volatile uint32_t *page, uint32_t value) __attribute__((noinline));
static int store_158(volatile uint32_t *page, uint32_t value) __attribute__((noinline));

static int store_148(volatile uint32_t *page, uint32_t value) {
    if (page == 0 || !value_ok(value)) {
        return -47;
    }
    asm volatile("dmb sy" ::: "memory");
    asm volatile("dsb sy" ::: "memory");
    *(volatile uint32_t *)((uintptr_t)page + 0x148u) = value;
    asm volatile("dmb sy" ::: "memory");
    asm volatile("dsb sy" ::: "memory");
    return 0;
}

static int store_158(volatile uint32_t *page, uint32_t value) {
    if (page == 0 || !value_ok(value)) {
        return -47;
    }
    asm volatile("dmb sy" ::: "memory");
    asm volatile("dsb sy" ::: "memory");
    *(volatile uint32_t *)((uintptr_t)page + 0x158u) = value;
    asm volatile("dmb sy" ::: "memory");
    asm volatile("dsb sy" ::: "memory");
    return 0;
}

static int map_page(uint32_t pa, SceUID *uid_out, void **page) {
    SceKernelAllocMemBlockKernelOpt opt;
    SceUID uid;
    void *va = 0;
    int rc;
    *uid_out = -1;
    *page = 0;
    if (!paddr_ok(pa)) {
        return -24;
    }
    zero_bytes(&opt, sizeof(opt));
    opt.size = (SceSize)sizeof(opt);
    opt.attr = (SceUInt32)SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_PADDR;
    opt.paddr = pa;
    uid = ksceKernelAllocMemBlock("vitawarm4", SCE_KERNEL_MEMBLOCK_TYPE_KERNEL_IO_SO_RW, VW_PAGE, &opt);
    if (uid < 0) {
        return (int)uid;
    }
    rc = ksceKernelGetMemBlockBase(uid, &va);
    if (rc < 0 || va == 0) {
        ksceKernelFreeMemBlock(uid);
        return rc < 0 ? rc : -25;
    }
    *uid_out = uid;
    *page = va;
    return 0;
}

static void unmap_page(SceUID uid) {
    if (uid >= 0) {
        ksceKernelFreeMemBlock(uid);
    }
}

static int read_at(uint32_t pa, uint32_t off, const uint32_t *allow, unsigned n, uint32_t *out) {
    SceUID uid = -1;
    void *page = 0;
    int rc = map_page(pa, &uid, &page);
    if (rc < 0) {
        return rc;
    }
    rc = load32((const volatile uint32_t *)page, off, allow, n, out);
    unmap_page(uid);
    return rc;
}

/* 0 when the LCD path is gated, asleep, or not the handheld head. */
static int display_ready(void) {
    static const uint32_t gate_off[1] = {0x80u};
    static const uint32_t ctrl_off[1] = {0x00u};
    uint32_t reset80 = 0;
    uint32_t gate80 = 0;
    uint32_t ctrl0 = 0;
    if (ksceDisplayGetPrimaryHead() != 0) {
        return 0;
    }
    if (read_at(0xE3101000u, 0x80u, gate_off, 1u, &reset80) < 0) {
        return 0;
    }
    if (read_at(0xE3102000u, 0x80u, gate_off, 1u, &gate80) < 0) {
        return 0;
    }
    if ((reset80 & 7u) != 0u || (gate80 & 0xFu) == 0u) {
        return 0;
    }
    if (read_at(0xE5022000u, 0x00u, ctrl_off, 1u, &ctrl0) < 0) {
        return 0;
    }
    return (ctrl0 & 1u) != 0u;
}

static int plane_safe(volatile uint32_t *page) {
    static const uint32_t offs[7] = {0x100u, 0x13Cu, 0x140u, 0x144u, 0x14Cu, 0x150u, 0x154u};
    uint32_t w = 0;
    unsigned i;
    if (load32(page, 0x100u, offs, 7u, &w) < 0 || w != 1u) {
        return 0;
    }
    for (i = 1; i < 7u; i++) {
        if (load32(page, offs[i], offs, 7u, &w) < 0 || (w & 0xFFFu) != 0u) {
            return 0;
        }
    }
    return 1;
}

static int read_pair(uint32_t pa, uint32_t *g, uint32_t *b) {
    static const uint32_t offs[2] = {0x148u, 0x158u};
    SceUID uid = -1;
    void *page = 0;
    int rc = map_page(pa, &uid, &page);
    if (rc < 0) {
        return rc;
    }
    rc = load32((const volatile uint32_t *)page, 0x148u, offs, 2u, g);
    if (rc == 0) {
        rc = load32((const volatile uint32_t *)page, 0x158u, offs, 2u, b);
    }
    unmap_page(uid);
    return rc;
}

static int apply_plane(uint32_t pa) {
    SceUID uid = -1;
    void *page = 0;
    int rc = map_page(pa, &uid, &page);
    if (rc < 0) {
        log_err(rc);
        return rc;
    }
    if (!plane_safe((volatile uint32_t *)page) || ksceDisplayWaitVblankStart() < 0) {
        unmap_page(uid);
        return 0;
    }
    rc = store_148((volatile uint32_t *)page, VW_GREEN);
    if (rc == 0) {
        rc = store_158((volatile uint32_t *)page, VW_BLUE);
    }
    unmap_page(uid);
    if (rc < 0) {
        log_err(rc);
    } else {
        g_last_err = 0;
    }
    return rc;
}

static void apply_both(void) {
    if (!display_ready()) {
        return;
    }
    apply_plane(0xE5020000u);
    if (!display_ready()) {
        return;
    }
    apply_plane(0xE5021000u);
}

static void restore_plane(uint32_t pa) {
    static const uint32_t offs[2] = {0x148u, 0x158u};
    SceUID uid = -1;
    void *page = 0;
    uint32_t g = 0;
    uint32_t b = 0;
    int rc;
    if (!display_ready()) {
        return;
    }
    rc = map_page(pa, &uid, &page);
    if (rc < 0) {
        log_err(rc);
        return;
    }
    if (!plane_safe((volatile uint32_t *)page)) {
        unmap_page(uid);
        return;
    }
    if (load32((const volatile uint32_t *)page, 0x148u, offs, 2u, &g) < 0 ||
        load32((const volatile uint32_t *)page, 0x158u, offs, 2u, &b) < 0 || ksceDisplayWaitVblankStart() < 0) {
        unmap_page(uid);
        return;
    }
    if (g == VW_GREEN) {
        store_148((volatile uint32_t *)page, VW_IDENTITY);
    }
    if (b == VW_BLUE) {
        store_158((volatile uint32_t *)page, VW_IDENTITY);
    }
    unmap_page(uid);
}

static void restore_both(void) {
    restore_plane(0xE5020000u);
    restore_plane(0xE5021000u);
}

static void watchdog(void) {
    uint32_t a148 = 0;
    uint32_t a158 = 0;
    uint32_t b148 = 0;
    uint32_t b158 = 0;
    if (!display_ready()) {
        return;
    }
    if (read_pair(0xE5020000u, &a148, &a158) < 0 || read_pair(0xE5021000u, &b148, &b158) < 0) {
        return;
    }
    if (a148 == VW_GREEN && a158 == VW_BLUE && b148 == VW_GREEN && b158 == VW_BLUE) {
        return;
    }
    log_reapply(a148, a158, b148, b158);
    apply_both();
}

static int tint_thread(SceSize args, void *argp) {
    int held = 0;
    unsigned tick = 0;
    (void)args;
    (void)argp;
    while (!g_stop) {
        SceCtrlData pad;
        int down;
        zero_bytes(&pad, sizeof(pad));
        if (ksceCtrlPeekBufferPositive(0, &pad, 1) >= 0) {
            down = (pad.buttons & VW_HOTKEY) == VW_HOTKEY;
            if (down && !held) {
                held = 1;
                if (g_enabled) {
                    g_enabled = 0;
                    restore_both();
                    log_line("OFF\n");
                } else {
                    g_enabled = 1;
                    apply_both();
                    log_line("ON\n");
                }
            } else if (!down) {
                held = 0;
            }
        }
        tick++;
        if (g_enabled && (tick % 10u) == 0u) {
            watchdog();
        }
        ksceKernelDelayThread(100000);
    }
    if (g_enabled) {
        g_enabled = 0;
        restore_both();
        log_line("OFF\n");
    }
    return 0;
}

int module_start(SceSize args, const void *argp) {
    (void)args;
    (void)argp;
    g_stop = 0;
    g_enabled = 0;
    g_thread = ksceKernelCreateThread("VitaWarmThread", tint_thread, 0xA0, 0x2000, 0, 0, NULL);
    if (g_thread >= 0 && ksceKernelStartThread(g_thread, 0, NULL) < 0) {
        ksceKernelDeleteThread(g_thread);
        g_thread = -1;
    }
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, const void *argp) {
    int stat = 0;
    SceUInt timeout = 3000000;
    (void)args;
    (void)argp;
    g_stop = 1;
    if (g_thread >= 0) {
        ksceKernelWaitThreadEnd(g_thread, &stat, &timeout);
        ksceKernelDeleteThread(g_thread);
        g_thread = -1;
    }
    if (g_enabled) {
        g_enabled = 0;
        restore_both();
    }
    return 0;
}

int _start(SceSize args, const void *argp) __attribute__((weak, alias("module_start")));
