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
#include <time.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>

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

/* ------------------------------------------------------------- profiles
 * Chosen from the community limits in the README ("Overclocking: safe
 * limits", EEVblog reports): most units run the CPU at 648 MHz without
 * freezing, 672-720 MHz often freeze. RAM errors corrupt data silently and
 * crashes start at a DDR PLL of 360 MHz from a cold start, so no profile
 * touches the RAM clock: a RAM step stays a manual choice. */
const oc_profile_t oc_profiles[OC_NPROFILES] = {
    { "stock",  CPU_N_STOCK, DDR_N_STOCK, "CPU 408 MHz, RAM stock" },
    { "mild",   22,          DDR_N_STOCK, "CPU 552 MHz (4 steps under the limit), RAM stock" },
    { "strong", 26,          DDR_N_STOCK, "CPU 648 MHz (the community safe limit), RAM stock" },
};

const char *oc_profile_of(int cpu_n, int ddr_n)
{
    for (int i = 0; i < OC_NPROFILES; i++)
        if (oc_profiles[i].cpu_n == cpu_n && oc_profiles[i].ddr_n == ddr_n) return oc_profiles[i].name;
    return "custom";
}

static const oc_profile_t *profile_find(const char *name)
{
    for (int i = 0; i < OC_NPROFILES; i++)
        if (!strcmp(oc_profiles[i].name, name)) return &oc_profiles[i];
    return NULL;
}

#define OC_HEADER "# dsomod overclock settings (dsomod menu > Overclock, dsomod oc)\n"

/* Use CPU_N/MEM_N at every start. A new setting starts with OC_TRIAL_BOOTS
 * trial starts (oc_boot). Stock clocks: overclock off at boot. */
int oc_save_boot(conf_t *cf, int cpu_n, int ddr_n)
{
    int stock = cpu_n == CPU_N_STOCK && ddr_n == DDR_N_STOCK;
    if (cpu_n < 1 || cpu_n > CPU_N_MAX || ddr_n < 1 || ddr_n > DDR_N_MAX) return -1;
    conf_set_int(cf, "ENABLED", !stock);
    conf_set_int(cf, "CPU_N", cpu_n);
    conf_set_int(cf, "MEM_N", ddr_n);
    conf_set(cf, "PROFILE", oc_profile_of(cpu_n, ddr_n));
    conf_set_int(cf, "TRIAL", stock ? 0 : OC_TRIAL_BOOTS);
    conf_set(cf, "FAILSAFE", "");
    unlink(OC_PENDING);
    mkdir(CONF_DIR, 0755);
    int e = conf_save(cf, OC_CONF, OC_HEADER);
    sync();
    return e;
}

/* ------------------------------------------------------- stability test
 * CPU: integer work (xorshift, multiply, divide, CRC-32) whose answers were
 * computed on a PC. RAM: a buffer much larger than the 16 KB data cache is
 * written with three patterns (its addresses, their inverse, a pseudo-random
 * stream), read back and compared, then copied half to half and compared.
 * It cannot prove a clock is stable: a pass only means no error was seen. */
#define CPU_CRC  0x93a421feu    /* crc32 of 16384 xorshift32 words, LE */
#define CPU_SUM  0x7f8dc804u
static volatile uint32_t g_seed = 0x2545F491u;

static uint32_t xs(uint32_t *x)
{
    uint32_t v = *x;
    v ^= v << 13; v ^= v >> 17; v ^= v << 5;
    return *x = v;
}

static int cpu_check(uint32_t *blk)          /* 16384 words; 0 = right answers */
{
    uint32_t x = g_seed, s = 0;
    for (uint32_t i = 0; i < 16384; i++) blk[i] = xs(&x);
    for (uint32_t i = 0; i < 16384; i++) {
        s = s * 31 + blk[i] * (i | 1);
        s ^= blk[i] / ((i & 0xff) + 3);
    }
    return zcrc32(0, (const uint8_t *)blk, 65536) == CPU_CRC && s == CPU_SUM ? 0 : -1;
}

static uint32_t pat(volatile uint32_t *p, int kind, uint32_t seed, uint32_t *x)
{
    uint32_t a = (uint32_t)(uintptr_t)p ^ seed;
    return kind == 0 ? a : kind == 1 ? ~a : xs(x);
}

/* write, read back; -1 and *bad = word index on a mismatch */
static int ram_pass(volatile uint32_t *b, size_t n, int kind, uint32_t seed, int fault, size_t *bad)
{
    uint32_t x = seed | 1;
    for (size_t i = 0; i < n; i++) b[i] = pat(&b[i], kind, seed, &x);
    if (fault) b[n / 2] ^= 0x10;             /* DSOMOD_OC_FAULT: test the failure path */
    x = seed | 1;
    for (size_t i = 0; i < n; i++)
        if (b[i] != pat(&b[i], kind, seed, &x)) { *bad = i; return -1; }
    return 0;
}

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* 0 = no error seen in secs seconds; -1 = an error (why: what) */
static int oc_test(int secs, void (*log)(const char *), char *why, size_t wl)
{
    char msg[128];
    pll_t c = {0}, d = {0};
    struct sysinfo si;
    oc_read(&c, &d);
    sysinfo(&si);
    size_t sz = (size_t)si.freeram * si.mem_unit / 4;
    if (sz > 4u << 20) sz = 4u << 20;
    if (sz < 256u << 10) sz = 256u << 10;
    sz &= ~(size_t)0xffff;
    oom_adj(1000);                         /* if memory runs out, this goes first */
    uint32_t *buf = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (buf == MAP_FAILED) {
        oom_adj(0);
        snprintf(why, wl, "stability test: no memory for its buffer");
        if (log) log("FAIL: no memory for the test buffer");
        return -1;
    }
    snprintf(msg, sizeof msg, "testing CPU %d MHz, RAM (DDR PLL) %d MHz%s: %d s, %u KB",
             pll_mhz(&c), pll_mhz(&d), oc_hw_ok() ? "" : " (simulated)", secs, (unsigned)(sz >> 10));
    if (log) log(msg);
    int fault = getenv("DSOMOD_OC_FAULT") != NULL, rounds = 0, rc = 0;
    size_t n = sz / 4, bad = 0;
    double t0 = now_s(), next = t0 + 10;
    why[0] = 0;
    while (now_s() - t0 < secs) {
        uint32_t seed = 0x9e3779b9u * (uint32_t)(rounds + 1);
        if (cpu_check(buf)) { snprintf(why, wl, "stability test: wrong CPU result (round %d)", rounds + 1); rc = -1; break; }
        for (int k = 0; k < 3 && !rc; k++)
            if (ram_pass(buf, n, k, seed, fault && rounds == 1 && k == 0, &bad)) {
                snprintf(why, wl, "stability test: RAM error at word %u, pattern %d (round %d)",
                         (unsigned)bad, k + 1, rounds + 1);
                rc = -1;
            }
        if (rc) break;
        memcpy(buf + n / 2, buf, n / 2 * 4);
        if (memcmp(buf + n / 2, buf, n / 2 * 4)) { snprintf(why, wl, "stability test: RAM copy differs (round %d)", rounds + 1); rc = -1; break; }
        rounds++;
        if (log && now_s() >= next) {
            snprintf(msg, sizeof msg, "  %3.0f s: %d round(s), no error", now_s() - t0, rounds);
            log(msg);
            next += 10;
        }
    }
    munmap(buf, sz);
    oom_adj(0);
    if (!rc) snprintf(msg, sizeof msg, "PASS: %d round(s), %u MB written and read back, no error",
                      rounds, (unsigned)(((uint64_t)rounds * (sz * 3 + sz / 2)) >> 20));
    else snprintf(msg, sizeof msg, "FAIL: %s", why + strlen("stability test: "));
    if (log) log(msg);
    klog("overclock %s", msg);
    return rc;
}

/* ------------------------------------------------------------- CLI */
static void puts_log(const char *s) { puts(s); fflush(stdout); }

static void back_to_stock(void (*log)(const char *))
{
    oc_set_ddr_n(DDR_N_STOCK, log);
    oc_set_cpu_n(CPU_N_STOCK, log);
}

static int oc_status(void)
{
    pll_t c, d;
    if (oc_read(&c, &d)) return 1;
    conf_t cf = {0}; conf_load(&cf, OC_CONF);
    int cn = conf_int(&cf, "CPU_N", CPU_N_STOCK), dn = conf_int(&cf, "MEM_N", DDR_N_STOCK);
    int en = conf_int(&cf, "ENABLED", 0), trial = conf_int(&cf, "TRIAL", 0);
    const char *fs = conf_get(&cf, "FAILSAFE", "");
    printf("hardware : %s\n", oc_hw_ok() ? "Allwinner suniv (real registers)" : "SIMULATED (not suniv)");
    printf("CPU PLL  : 0x%08x N=%d K=%d M=%d P=%d -> %d MHz %s\n", c.raw, c.n, c.k, c.m, c.p, pll_mhz(&c), c.locked ? "locked" : "UNLOCKED");
    printf("DDR PLL  : 0x%08x N=%d K=%d M=%d     -> %d MHz %s\n", d.raw, d.n, d.k, d.m, pll_mhz(&d), d.locked ? "locked" : "UNLOCKED");
    printf("running  : %s\n", oc_profile_of(c.n, d.n));
    printf("config   : ENABLED=%d CPU_N=%d MEM_N=%d pending=%s\n", en, cn, dn, file_exists(OC_PENDING) ? "yes" : "no");
    printf("at boot  : %s", en ? oc_profile_of(cn, dn) : "stock (off)");
    if (en) printf(", CPU %d MHz, RAM (DDR PLL) %d MHz", 24 * (cn + 1), 24 * (dn + 1));
    if (en && trial > 0) printf(", trial: %d start(s) left to confirm", trial);
    else if (en) printf(", confirmed");
    printf("\n");
    if (fs[0]) printf("failsafe : %s\n", fs);
    return 0;
}

static void failsafe(const conf_t *cf, const char *why)
{
    conf_t now = {0};                        /* the file as it is now (the menu may have saved) */
    if (conf_load(&now, OC_CONF)) now = *cf;
    conf_set_int(&now, "ENABLED", 0);
    conf_set_int(&now, "TRIAL", 0);
    conf_set(&now, "FAILSAFE", why);
    conf_save(&now, OC_CONF, OC_HEADER);
    unlink(OC_PENDING);
    sync();
    klog("overclock failsafe: %s; overclock off at boot", why);
}

static int skip_now(void)
{
    if (!file_exists(USB_ROOT "/DISABLE_OC")) return 0;
    klog("DISABLE_OC on USB, overclock skipped");
    return 1;
}

/* Boot-time apply (S97dsomod.sh), with a failsafe:
 *  - it waits BOOT_DELAY seconds and for the boot counter's confirmation of
 *    this start (dsomod-boot, if installed: phoenix up and stable), so a
 *    start that fails for another reason never runs overclocked;
 *  - OC_PENDING exists from applying until the end of the window
 *    (STABLE_SECS; TRIAL_SECS in a trial start). Found at the next start, it
 *    means that start crashed or was switched off: overclock goes off;
 *  - the first TRIAL starts after a change are trials: a stability test
 *    right after applying (a failure: stock clocks at once) and the longer
 *    window. Each trial that lasts its window counts one down. */
static int oc_boot(void)
{
    conf_t cf = {0};
    if (conf_load(&cf, OC_CONF) || !conf_int(&cf, "ENABLED", 0)) return 0;
    int cpu_n = conf_int(&cf, "CPU_N", CPU_N_STOCK), ddr_n = conf_int(&cf, "MEM_N", DDR_N_STOCK);
    int trial = conf_int(&cf, "TRIAL", 0);

    if (file_exists(OC_PENDING)) {
        failsafe(&cf, trial > 0 ? "a trial start ended (crash or power-off) within its window"
                                : "the last start ended (crash or power-off) within STABLE_SECS");
        return 0;
    }
    int delay = conf_int(&cf, "BOOT_DELAY", 30), wait_ok = conf_int(&cf, "CONFIRM_WAIT", 600);
    int counter = file_exists(BOOT_GUARD);   /* without it nothing confirms a start */
    for (int i = 0; i < delay || (counter && !file_exists(BOOT_OK)); i++) {
        if (skip_now()) return 0;
        if (i >= delay + wait_ok) { klog("overclock skipped: this start was not confirmed (dsomod-boot status)"); return 0; }
        sleep(1);
    }
    if (skip_now()) return 0;

    int fd = open(OC_PENDING, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd >= 0) { dprintf(fd, "%s\n", trial > 0 ? "trial" : "stable"); close(fd); }
    sync();
    double t0 = now_s();
    if (oc_set_cpu_n(cpu_n, NULL) || oc_set_ddr_n(ddr_n, NULL)) {
        back_to_stock(NULL);
        failsafe(&cf, "the clocks could not be set");
        return 0;
    }
    if (trial > 0) {
        char why[96];
        int secs = conf_int(&cf, "TEST_SECS", 60);
        setpriority(PRIO_PROCESS, 0, 19);    /* phoenix first */
        if (secs > 0 && oc_test(secs, NULL, why, sizeof why)) {
            back_to_stock(NULL);
            failsafe(&cf, why);
            return 0;
        }
    }
    int window = trial > 0 ? conf_int(&cf, "TRIAL_SECS", 600) : conf_int(&cf, "STABLE_SECS", 120);
    while (now_s() - t0 < window) sleep(1);
    unlink(OC_PENDING);
    sync();
    if (trial <= 0) { klog("overclock stable"); return 0; }
    /* count the trial down, unless the settings changed meanwhile */
    conf_t now = {0};
    if (!conf_load(&now, OC_CONF) && conf_int(&now, "ENABLED", 0) && conf_int(&now, "TRIAL", 0) == trial
        && conf_int(&now, "CPU_N", CPU_N_STOCK) == cpu_n && conf_int(&now, "MEM_N", DDR_N_STOCK) == ddr_n) {
        conf_set_int(&now, "TRIAL", trial - 1);
        conf_save(&now, OC_CONF, OC_HEADER);
        sync();
    }
    if (trial > 1) klog("overclock trial start passed, %d to go", trial - 1);
    else klog("overclock confirmed after %d trial starts", OC_TRIAL_BOOTS);
    return 0;
}

static int oc_profile_cmd(int argc, char **argv)
{
    conf_t cf = {0};
    conf_load(&cf, OC_CONF);
    if (argc < 3) {
        int en = conf_int(&cf, "ENABLED", 0);
        const char *b = en ? oc_profile_of(conf_int(&cf, "CPU_N", CPU_N_STOCK), conf_int(&cf, "MEM_N", DDR_N_STOCK)) : "stock";
        for (int i = 0; i < OC_NPROFILES; i++)
            printf("%-7s %s%s\n", oc_profiles[i].name, oc_profiles[i].what,
                   !strcmp(b, oc_profiles[i].name) ? "  [at boot]" : "");
        if (!strcmp(b, "custom")) printf("custom  at boot: CPU_N=%ld MEM_N=%ld\n", conf_int(&cf, "CPU_N", 0), conf_int(&cf, "MEM_N", 0));
        return 0;
    }
    const oc_profile_t *p = profile_find(argv[2]);
    if (!p) { fprintf(stderr, "unknown profile %s (stock, mild, strong)\n", argv[2]); return 2; }
    if (argc > 3 && !strcmp(argv[3], "boot")) {
        if (oc_save_boot(&cf, p->cpu_n, p->ddr_n)) { fprintf(stderr, "cannot write %s\n", OC_CONF); return 1; }
        if (p->cpu_n == CPU_N_STOCK && p->ddr_n == DDR_N_STOCK) printf("overclock off at boot\n");
        else printf("profile %s at boot (%s), after %d trial starts\n", p->name, p->what, OC_TRIAL_BOOTS);
        return 0;
    }
    if (argc > 3) { fprintf(stderr, "usage: dsomod oc profile NAME [boot]\n"); return 2; }
    int e = oc_set_cpu_n(p->cpu_n, puts_log);
    if (!e) e = oc_set_ddr_n(p->ddr_n, puts_log);
    if (e) back_to_stock(puts_log);
    return e ? 1 : 0;
}

int cmd_oc(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "status";
    if (!strcmp(sub, "status"))  return oc_status();
    if (!strcmp(sub, "boot"))    return oc_boot();
    if (!strcmp(sub, "profile")) return oc_profile_cmd(argc, argv);
    if (!strcmp(sub, "stock"))   return (oc_set_cpu_n(CPU_N_STOCK, puts_log) | oc_set_ddr_n(DDR_N_STOCK, puts_log)) ? 1 : 0;
    if (!strcmp(sub, "cpu") && argc > 2) return oc_set_cpu_n(atoi(argv[2]), puts_log) ? 1 : 0;
    if (!strcmp(sub, "ddr") && argc > 2) return oc_set_ddr_n(atoi(argv[2]), puts_log) ? 1 : 0;
    if (!strcmp(sub, "test")) {
        int secs = argc > 2 ? atoi(argv[2]) : 60;
        char why[96];
        if (secs < 1 || secs > 3600) { fprintf(stderr, "test: 1..3600 seconds\n"); return 2; }
        if (!oc_test(secs, puts_log, why, sizeof why)) return 0;
        pll_t c = {0}, d = {0};
        oc_read(&c, &d);
        if (c.n != CPU_N_STOCK || d.n != DDR_N_STOCK) { puts_log("back to stock clocks"); back_to_stock(puts_log); }
        return 1;
    }
    fprintf(stderr, "usage: dsomod oc [status|profile [NAME [boot]]|test [SECS]|boot|stock|cpu N|ddr N]\n"
                    "  f = 24MHz*(N+1); CPU stock N=%d (max %d), DDR stock N=%d (max %d)\n",
            CPU_N_STOCK, CPU_N_MAX, DDR_N_STOCK, DDR_N_MAX);
    return 2;
}
