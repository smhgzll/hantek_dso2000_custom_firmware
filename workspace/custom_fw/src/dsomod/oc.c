/* CPU / DDR PLL overclocking for Allwinner F1C100s/F1C200s
 *
 * Based on DavidAlfa's oc_manager script (EEVblog), reimplemented in C:
 *   CCU base 0x01C20000
 *   PLL_CPU_CTRL  +0x00 : [31]EN [28]LOCK [17:16]P [12:8]N [5:4]K [1:0]M
 *                         f = 24MHz*(N+1)*(K+1) / ((M+1)*2^P)
 *   PLL_DDR_CTRL  +0x20 : [31]EN [28]LOCK [20]CFG_UPDATE [12:8]N [5:4]K [1:0]M
 *                         f = 24MHz*(N+1)*(K+1) / (M+1)
 * Stock: CPU N=16 -> 408MHz, DDR N=12 -> 312MHz (156MHz DDR clock).
 * N is changed one step at a time, waiting for PLL lock each step.
 *
 * On anything that is not real suniv hardware (e.g. QEMU versatilepb, where
 * 0x01C20000 is plain RAM!) the registers are simulated in /tmp.
 */
#include "dsomod.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>

#define CCU_BASE      0x01C20000u
#define PLL_CPU       0x00
#define PLL_DDR       0x20
#define SIM_FILE      "/tmp/dsomod_sim_ccu"

static volatile uint32_t *ccu;
static uint32_t sim[2];

static int ccu_map(void)
{
    if (ccu) return 0;
    if (!oc_hw_ok()) {                       /* simulation */
        FILE *f = fopen(SIM_FILE, "rb");
        if (!f || fread(sim, 4, 2, f) != 2) {
            sim[0] = 0x90000000u | (CPU_N_STOCK << 8);
            sim[1] = 0x90000000u | (DDR_N_STOCK << 8);
        }
        if (f) fclose(f);
        ccu = sim;                            /* index 0 = CPU, 1 = DDR */
        return 0;
    }
    int fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) { perror("/dev/mem"); return -1; }
    void *m = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, CCU_BASE);
    close(fd);
    if (m == MAP_FAILED) { perror("mmap ccu"); return -1; }
    ccu = m;
    return 0;
}

static uint32_t rd(int off)
{
    if (ccu == sim) return sim[off == PLL_DDR];
    return ccu[off / 4];
}

static void wr(int off, uint32_t v)
{
    if (ccu == sim) {
        sim[off == PLL_DDR] = (v & ~(1u << 20)) | (1u << 28);
        FILE *f = fopen(SIM_FILE, "wb");
        if (f) { fwrite(sim, 4, 2, f); fclose(f); }
        return;
    }
    ccu[off / 4] = v;
}

int oc_hw_ok(void) { return hw_is_suniv(); }

static void decode(uint32_t r, pll_t *p)
{
    p->raw = r;
    p->enabled = !!(r & (1u << 31));
    p->locked  = !!(r & (1u << 28));
    p->n = (r >> 8) & 0x1f;
    p->k = (r >> 4) & 0x3;
    p->m = r & 0x3;
    p->p = (r >> 16) & 0x3;
}

int oc_read(pll_t *cpu, pll_t *ddr)
{
    if (ccu_map()) return -1;
    if (cpu) decode(rd(PLL_CPU), cpu);
    if (ddr) { decode(rd(PLL_DDR), ddr); ddr->p = 0; }
    return 0;
}

int pll_mhz(const pll_t *p)
{
    return 24 * (p->n + 1) * (p->k + 1) / ((p->m + 1) << p->p);
}

static int wait_lock(int off)
{
    for (int i = 0; i < 100; i++) {
        if (rd(off) & (1u << 28)) return 0;
        usleep(1000);
    }
    return -1;
}

static int step_to(int off, int target, int maxn, void (*log)(const char *))
{
    char msg[96];
    if (ccu_map()) return -1;
    if (target < 1 || target > maxn) {
        snprintf(msg, sizeof msg, "refusing N=%d (allowed 1..%d)", target, maxn);
        if (log) log(msg);
        return -1;
    }
    pll_t p; decode(rd(off), &p);
    if (p.k || p.m || (off == PLL_CPU && p.p)) {
        /* we only ever touch N; unexpected K/M/P means someone else changed it */
        snprintf(msg, sizeof msg, "PLL has K/M/P set (0x%08x), not touching", p.raw);
        if (log) log(msg);
        return -1;
    }
    while (p.n != target) {
        p.n += (target > p.n) ? 1 : -1;
        uint32_t v = (rd(off) & ~(0x1fu << 8)) | ((uint32_t)p.n << 8);
        if (off == PLL_DDR) v |= 1u << 20;             /* latch new DDR config */
        wr(off, v);
        usleep(100000);
        if (wait_lock(off)) {
            snprintf(msg, sizeof msg, "PLL did not lock at N=%d", p.n);
            if (log) log(msg);
            return -1;
        }
    }
    snprintf(msg, sizeof msg, "%s PLL N=%d -> %d MHz%s", off == PLL_CPU ? "CPU" : "DDR",
             p.n, 24 * (p.n + 1), oc_hw_ok() ? "" : " (simulated)");
    if (log) log(msg);
    klog("%s", msg);
    return 0;
}

int oc_set_cpu_n(int n, void (*log)(const char *)) { return step_to(PLL_CPU, n, CPU_N_MAX, log); }
int oc_set_ddr_n(int n, void (*log)(const char *)) { return step_to(PLL_DDR, n, DDR_N_MAX, log); }

/* ------------------------------------------------------------- CLI */
static void puts_log(const char *s) { puts(s); fflush(stdout); }

static int oc_status(void)
{
    pll_t c, d;
    if (oc_read(&c, &d)) return 1;
    conf_t cf = {0}; conf_load(&cf, OC_CONF);
    printf("hardware : %s\n", oc_hw_ok() ? "Allwinner suniv (real registers)" : "SIMULATED (not suniv)");
    printf("CPU PLL  : 0x%08x N=%d K=%d M=%d P=%d -> %d MHz %s\n", c.raw, c.n, c.k, c.m, c.p, pll_mhz(&c), c.locked ? "locked" : "UNLOCKED");
    printf("DDR PLL  : 0x%08x N=%d K=%d M=%d     -> %d MHz %s\n", d.raw, d.n, d.k, d.m, pll_mhz(&d), d.locked ? "locked" : "UNLOCKED");
    printf("config   : ENABLED=%ld CPU_N=%ld MEM_N=%ld pending=%s\n", conf_int(&cf, "ENABLED", 0),
           conf_int(&cf, "CPU_N", CPU_N_STOCK), conf_int(&cf, "MEM_N", DDR_N_STOCK),
           file_exists(OC_PENDING) ? "yes" : "no");
    return 0;
}

/* boot-time apply with crash failsafe (called from S97dsomod.sh) */
static int oc_boot(void)
{
    conf_t cf = {0};
    if (conf_load(&cf, OC_CONF) || !conf_int(&cf, "ENABLED", 0)) return 0;

    if (file_exists(OC_PENDING)) {
        /* last boot applied OC but never reached the "stable" mark */
        unlink(OC_PENDING);
        conf_set_int(&cf, "ENABLED", 0);
        conf_save(&cf, OC_CONF, "# dsomod overclock settings - OC DISABLED BY FAILSAFE (previous boot did not survive)\n");
        klog("overclock failsafe: previous boot crashed, overclock disabled");
        return 0;
    }
    int delay = conf_int(&cf, "BOOT_DELAY", 30);
    for (int i = 0; i < delay; i++) {
        if (file_exists(USB_ROOT "/DISABLE_OC")) { klog("DISABLE_OC on USB, skipping"); return 0; }
        sleep(1);
    }
    if (file_exists(USB_ROOT "/DISABLE_OC")) { klog("DISABLE_OC on USB, skipping"); return 0; }

    int fd = open(OC_PENDING, O_CREAT | O_WRONLY, 0644); if (fd >= 0) close(fd);
    sync();
    oc_set_cpu_n(conf_int(&cf, "CPU_N", CPU_N_STOCK), NULL);
    oc_set_ddr_n(conf_int(&cf, "MEM_N", DDR_N_STOCK), NULL);
    sleep(conf_int(&cf, "STABLE_SECS", 120));
    unlink(OC_PENDING);
    sync();
    klog("overclock stable");
    return 0;
}

int cmd_oc(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "status";
    if (!strcmp(sub, "status")) return oc_status();
    if (!strcmp(sub, "boot"))   return oc_boot();
    if (!strcmp(sub, "stock"))  return (oc_set_cpu_n(CPU_N_STOCK, puts_log) | oc_set_ddr_n(DDR_N_STOCK, puts_log)) ? 1 : 0;
    if (!strcmp(sub, "cpu") && argc > 2) return oc_set_cpu_n(atoi(argv[2]), puts_log) ? 1 : 0;
    if (!strcmp(sub, "ddr") && argc > 2) return oc_set_ddr_n(atoi(argv[2]), puts_log) ? 1 : 0;
    fprintf(stderr, "usage: dsomod oc [status|boot|stock|cpu N|ddr N]\n"
                    "  f = 24MHz*(N+1); CPU stock N=%d (max %d), DDR stock N=%d (max %d)\n",
            CPU_N_STOCK, CPU_N_MAX, DDR_N_STOCK, DDR_N_MAX);
    return 2;
}
