/* tfield_test.c - changing values that stay in their place (tfield.h) */
#include <stdio.h>
#include "../../src/dsomod/tfield.h"

static int bad, checks;

static void is(const char *what, const char *got, const char *want)
{
    checks++;
    if (!strcmp(got, want)) return;
    bad++;
    printf("BAD %-40s \"%s\", want \"%s\"\n", what, got, want);
}

static const char *show(tf_mem_t *m, const char *v, long t)
{
    static char b[3][48];
    static int k;
    char *o = b[k++ % 3];
    int n = tf_num(v, (int)strlen(v));
    if (!n) return v;
    int d = tf_steady(m, v, n, o, 48, t);
    if (d != tf_num(o, (int)strlen(o))) { bad++; printf("BAD length of the number in \"%s\": %d\n", o, d); }
    return o;
}

int main(void)
{
    tf_mem_t m = { 0 };
    is("as phoenix", show(&m, "120mV", 100), "120mV");
    is("a tenth", show(&m, "120.8mV", 101), "120.8mV");
    is("the zero comes back", show(&m, "120mV", 102), "120.0mV");
    is("shorter", show(&m, "4mV", 103), "4.0mV");
    is("negative", show(&m, "-57.6mV", 104), "-57.6mV");
    is("zero keeps the unit", show(&m, "0.00V", 105), "0.0mV");
    is("after some seconds without a tenth", show(&m, "120mV", 116), "120mV");
    is("and then without", show(&m, "121mV", 117), "121mV");
    is("zero, no decimals", show(&m, "0.00V", 118), "0mV");
    is("another unit", show(&m, "1.2V", 119), "1.2V");
    is("zero in volts", show(&m, "0.00V", 120), "0.00V");
    is("two decimals", show(&m, "1.2V", 121), "1.20V");
    is("zero for long", show(&m, "0.00V", 140), "0.00V");
    tf_mem_t f = { 0 };
    is("frequency", show(&f, "999.99KHz", 1), "999.99KHz");
    is("frequency, more digits", show(&f, "1000.00KHz", 2), "1000.00KHz");
    is("frequency, MHz", show(&f, "1.00MHz", 3), "1.00MHz");
    is("no value", show(&f, "*****", 4), "*****");
    is("percent", show(&f, "50%", 5), "50%");
    is("percent with decimals", show(&f, "49.82%", 6), "49.82%");
    is("percent again", show(&f, "50%", 7), "50.00%");
    tf_mem_t h = { 0 };
    is("below 1 kHz", show(&h, "999.93Hz", 1), "999.93Hz");
    is("1 kHz", show(&h, "1.00KHz", 2), "1.00KHz");
    is("just below 1 kHz again", show(&h, "999.93Hz", 3), "1.00KHz");
    is("further below", show(&h, "962.1Hz", 4), "0.96KHz");
    is("far below", show(&h, "500Hz", 5), "500Hz");
    is("stays", show(&h, "999Hz", 6), "999Hz");
    tf_mem_t t = { 0 };
    is("1 ms", show(&t, "1ms", 1), "1ms");
    is("just below 1 ms", show(&t, "998.4us", 2), "1.00ms");
    is("1 ms again", show(&t, "1ms", 3), "1.00ms");
    is("negative", show(&t, "-998.4us", 4), "-1.00ms");
    is("after some seconds", show(&t, "998.4us", 20), "998.4us");
    is("seconds", show(&t, "1s", 21), "1s");
    is("two prefixes away", show(&t, "999us", 22), "999us");
    tf_mem_t w = { 0 };
    is("1 V", show(&w, "1.2V", 1), "1.2V");
    is("below 1 V", show(&w, "960mV", 2), "0.96V");
    static const struct { const char *s; int n; } N[] = {
        { "-160.8mV", 6 }, { "0.00V", 4 }, { "10", 2 }, { "", 0 }, { "-", 0 }, { "mV", 0 }, { ".5V", 0 }, { "1.2.3", 0 }, { "12:30", 0 }, { "20mV/10ms", 0 }, { "+5V", 2 } };
    for (unsigned i = 0; i < sizeof N / sizeof N[0]; i++) {
        checks++;
        if (tf_num(N[i].s, (int)strlen(N[i].s)) != N[i].n) { bad++; printf("BAD number in \"%s\"\n", N[i].s); }
    }
    tf_mem_t l = { 0 };
    char o[24];
    tf_steady(&l, "123456789012345678mV", 18, o, 24, 1);
    is("no room: as it is", o, "123456789012345678mV");
    printf("%d checks, %d wrong\n", checks, bad);
    return bad != 0;
}
