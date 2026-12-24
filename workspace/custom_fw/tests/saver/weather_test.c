/* weather_test.c - host test: reading the weather service's answer (weather.c).
 * No network: https_get() here gives what the test wants. The answers are made
 * up, in the service's form. Then the same answer broken in thousands of
 * ways: what is read must stay in its limits (built with UBSan). */
#include "saver.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *g_answer;                                /* NULL: no network */
static char g_path[500];
char *https_get(const char *host, const char *path, char *err, size_t en)
{
    snprintf(g_path, sizeof g_path, "%s%s", host, path);
    if (!g_answer) { snprintf(err, en, "no network"); return NULL; }
    return strdup(g_answer);
}
static int g_bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); g_bad = 1; } } while (0)

static const char A[] =
"{\"latitude\":51.5,\"longitude\":-0.12,\"utc_offset_seconds\":0,\"timezone\":\"Europe/London\",\"elevation\":23.0,"
"\"current_units\":{\"time\":\"iso8601\",\"temperature_2m\":\"\\u00b0C\",\"weather_code\":\"wmo code\"},"
"\"current\":{\"time\":\"2026-12-24T16:15\",\"interval\":900,\"temperature_2m\":-3.46,\"relative_humidity_2m\":89,\"apparent_temperature\":-7.0,\"weather_code\":73,\"wind_speed_10m\":14.6},"
"\"daily_units\":{\"time\":\"iso8601\",\"weather_code\":\"wmo code\"},"
"\"daily\":{\"time\":[\"2026-12-24\",\"2026-12-25\",\"2026-12-26\",\"2026-12-27\",\"2026-12-28\"],\"weather_code\":[73,3,0,61,95],"
"\"temperature_2m_max\":[1.2,3.0,-0.4,12,8.05],\"temperature_2m_min\":[-5.5,-0.04,-9.9,4.4,2.0],"
"\"sunrise\":[\"2026-12-24T08:04\",\"2026-12-25T08:05\"],\"sunset\":[\"2026-12-24T15:55\",\"2026-12-25T15:56\"]}}";

static int sane(const weather_t *w)
{
    if (abs(w->temp) > 1000 || w->hum < 0 || w->hum > 100 || w->wind < 0 || w->wind > 999 || w->code < 0 || w->code > 99) return 0;
    if (w->rise < -1 || w->rise > 1439 || w->set < -1 || w->set > 1439 || w->n < 0 || w->n > WX_DAYS) return 0;
    for (int i = 0; i < w->n; i++) if (w->day[i].wd < 0 || w->day[i].wd > 6 || w->day[i].code < 0 || w->day[i].code > 99 || abs(w->day[i].hi) > 1000 || abs(w->day[i].lo) > 1000) return 0;
    return 1;
}

int main(void)
{
    weather_t w = { .city = "London", .at = 7 };
    CHECK(!wx_parse(A, &w));
    CHECK(!strcmp(w.city, "London") && w.at == 7);
    CHECK(w.temp == -35 && w.feels == -70 && w.hum == 89 && w.wind == 15 && w.code == 73);
    CHECK(w.rise == 484 && w.set == 955 && w.n == 5);
    CHECK(w.day[0].wd == 4 && w.day[4].wd == 1 && w.day[1].code == 3 && w.day[0].hi == 12 && w.day[0].lo == -55 && w.day[2].hi == -4 && w.day[4].hi == 81);
    CHECK(!strcmp(wx_kind(73).text, "Snow") && wx_kind(73).snow == 2 && wx_kind(99).storm && wx_kind(45).fog && !wx_kind(0).clouds);
    for (int c = -5; c < 130; c++) { wx_kind_t k = wx_kind(c); CHECK(k.text && k.clouds >= 0 && k.clouds < 4 && k.rain < 4 && k.snow < 4); }
    weather_t o = w;
    CHECK(wx_parse("", &w) && wx_parse("{}", &w) && wx_parse("{\"error\":true,\"reason\":\"no\"}", &w) && wx_parse("[1,2]", &w) && wx_parse("{\"current\":{\"temperature_2m\":null}}", &w));
    CHECK(!memcmp(&o, &w, sizeof w));                       /* a bad answer changes nothing */
    /* cut short, and with other characters in it */
    size_t n = strlen(A);
    char *b = malloc(n + 1);
    uint32_t seed = 11;
    int read_ok = 0;
    static const char C[] = "{}[]\",:\\0123456789-.eu \t";
    for (size_t i = 0; i <= n; i++) { memcpy(b, A, i); b[i] = 0; weather_t x = o; if (!wx_parse(b, &x)) { read_ok++; CHECK(sane(&x)); } }
    for (int i = 0; i < 200000; i++) {
        memcpy(b, A, n + 1);
        for (int k = 0; k < 1 + i % 5; k++) { seed = seed * 1664525 + 1013904223; b[(seed >> 8) % n] = C[(seed >> 3) % (sizeof C - 1)]; }
        weather_t x = o;
        if (!wx_parse(b, &x)) { read_ok++; if (!sane(&x)) { printf("not sane: %s\n", b); g_bad = 1; break; } }
    }
    free(b);
    /* the city: none set, a name that cannot be one, no network; then one that is stored */
    char m[128];
    int la, lo;
    unlink(WX_CONF);
    CHECK(!wx_city(NULL, 0, &la, &lo) && wx_fetch(m, sizeof m) == 1 && !strcmp(m, "Weather: no city is set"));
    CHECK(wx_city_set("x", m, sizeof m) == 1 && wx_city_set("a\nb", m, sizeof m) == 1);
    CHECK(wx_city_set("London", m, sizeof m) == 1 && !strcmp(m, "Weather: no network"));
    CHECK(!wx_city(NULL, 0, &la, &lo));
    g_answer = "{\"generationtime_ms\":0.5}";
    CHECK(wx_city_set("Nowhere", m, sizeof m) == 1 && !strcmp(m, "Weather: no city with the name Nowhere was found"));
    g_answer = "{\"results\":[{\"id\":1,\"name\":\"S\\u00e3o \\\"X\\\"\",\"latitude\":-23.5475,\"longitude\":-46.63611,\"country\":\"Brazil\"}]}";
    CHECK(!wx_city_set(" S\xc3\xa3o ", m, sizeof m) && !strcmp(m, "Weather: S\xc3\xa3o \"X\", Brazil"));
    CHECK(strstr(g_path, "&name=S%C3%A3o") && !g_path[strlen(g_path)] && g_path[strlen(g_path) - 1] == 'o');
    CHECK(wx_city(m, sizeof m, &la, &lo) && la == -235 && lo == -466);
    g_answer = A;
    CHECK(!wx_fetch(m, sizeof m) && strstr(g_path, "latitude=-23.5&longitude=-46.6&") && !strcmp(m, "Weather: S\xc3\xa3o \"X\", -3.5 C, Snow"));
    CHECK(!wx_load(&w) && w.temp == -35 && w.n == 5 && !strcmp(w.city, "S\xc3\xa3o \"X\"") && w.at > 1700000000);
    g_answer = "{\"current\":{}}";
    CHECK(wx_fetch(m, sizeof m) == 1 && !strcmp(m, "Weather: the answer cannot be read") && !wx_load(&w));     /* the last one stays */
    FILE *f = fopen(WX_CONF, "w");
    fputs("CITY=Test Town\nLAT10=-335\nLON10=1512\nAFTER=5\n", f); fclose(f);
    CHECK(wx_city(m, sizeof m, &la, &lo) && !strcmp(m, "Test Town") && la == -335 && lo == 1512);
    CHECK(!wx_city_set("", m, sizeof m) && !wx_city(NULL, 0, NULL, NULL));
    conf_t c = { 0 };
    conf_load(&c, WX_CONF);
    CHECK(conf_int(&c, "AFTER", 0) == 5);                   /* the other settings stay */
    printf("weather: %s, %d of the broken answers were still read\n", g_bad ? "FAILED" : "ok", read_ok);
    return g_bad;
}
