/* test_proto.cpp - the firmware's protocol code (ext_proto.cpp) on the PC,
 * with a looped-back fake board, against ../../protocol_v1.txt.
 *
 *   make test-ext        (in workspace/custom_fw)
 */
#include "ext_proto.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <regex>
#include <string>

static int g_out[8];
static uint32_t g_pwm[8];

static int fake_read(ExtReading *r, int max)
{
    static const ExtReading v[] = {
        { "temp", 23.4f, "C", 1 }, { "vbat", 3.712f, "V", 3 }, { "adc0", 1650.0f, "mV", 0 }, { "count", 42.0f, "", 0 },
    };
    int k = 0;
    for (; k < max && k < 4; k++) r[k] = v[k];
    return k;
}
static void fake_out(int p, int v) { g_out[p] = v; }
static int fake_in(int p) { return g_out[p]; }
static bool fake_pwm(int p, uint32_t hz, float) { g_pwm[p] = hz; return true; }
static uint32_t fake_freq(int p) { return g_pwm[p]; }
static void fake_pulse(int, uint32_t) {}

int main(int argc, char **argv)
{
    ExtHal h = { "test-board", "0.9.0", 8, fake_read, fake_out, fake_in, fake_pwm, fake_freq, fake_pulse };
    std::ifstream f(argc > 1 ? argv[1] : "../../protocol_v1.txt");
    if (!f) { std::puts("no vectors file"); return 2; }
    std::string ln;
    int n = 0, bad = 0;
    char out[EXT_LINE_MAX + 1];
    while (std::getline(f, ln)) {
        if (ln.empty() || ln[0] == '#') continue;
        size_t bar = ln.find(" | ");
        if (bar == std::string::npos) continue;
        std::string cmd = ln.substr(0, bar), want = ln.substr(bar + 3);
        ext_handle(cmd.c_str(), out, sizeof out, &h);
        bool ok = std::regex_match(std::string(out), std::regex(want));
        n++;
        if (!ok) bad++;
        std::printf("%s %-20s -> %s\n", ok ? "ok  " : "FAIL", cmd.c_str(), out);
    }
    /* a line longer than the limit, and a small answer buffer */
    std::string longl(EXT_LINE_MAX + 5, 'A');
    ext_handle(longl.c_str(), out, sizeof out, &h);
    bool ok = !std::strcmp(out, "ERR line too long");
    n++; if (!ok) bad++;
    std::printf("%s long line -> %s\n", ok ? "ok  " : "FAIL", out);
    char small[20];
    ext_handle("READ?", small, sizeof small, &h);
    ok = !std::strcmp(small, "temp=23.4 C");
    n++; if (!ok) bad++;
    std::printf("%s READ? into 20 bytes -> %s (whole readings only)\n", ok ? "ok  " : "FAIL", small);
    std::printf(bad ? "%d of %d FAILED\n" : "all %d passed\n", bad ? bad : n, n);
    return bad ? 1 : 0;
}
