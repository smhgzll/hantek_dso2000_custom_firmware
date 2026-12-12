/* features.c - features that can be turned off (phase 7, docs/EXPERIMENTAL.md)
 *
 *   dsomod feature                  each one, on or off, and where it shows
 *   dsomod feature on|off NAME      set FEATURE_NAME in /etc/dsomod/features.conf
 *
 * The experimental ones are off until turned on; the spectrum analyzer is on
 * until turned off (md_feature_default, menud.h). The flag is read from features.conf first,
 * then from dsomod.conf (where it may have been put by hand). A native menu
 * item with "feature = NAME" appears only while its flag is on: menuext.c
 * reads the menus when phoenix starts, so a change shows after a phoenix
 * restart (leaving the dsomod menu restarts it). The web page shows its
 * experimental panels from GET /api/features.
 */
#include "dsomod.h"
#include "menud.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

const feature_t g_features[] = {
    { "AUDIO", "Audio analyzer", "Save/Recall > Save WAV; web Analyzer > Audio" },
    { "SDR",   "SDR receiver",   "web Analyzer > SDR (under the FFT)" },
    { "CURVE", "Curve tracer",   "Wave Gen > Curve Tracer, Curve R (D models)" },
    { "SEGMENTS", "Segments",    "Acquire > Segments; web Analyzer > Segments" },
    { "TV",       "Analog TV",   "web Analyzer > TV (under the FFT)" },
    { "EXT",      "Ext module",  "System > Ext Module; web Info > External module" },
    { "PLUGINS",  "Plugins",     "plugins' items; Measure > Plugin Meas; Tools > Plugins; web Info > Plugins" },
    { "SPECTRUM", "Spectrum analyzer", "Apps > Spectrum; Math > Spectrum; :SPECtrum SCPI; web Spectrum tab" },
    { "MQTT",     "MQTT client", "System > MQTT, MQTT Info; dsomod_mqtt.txt on a USB stick" },
};
const int g_nfeatures = (int)(sizeof g_features / sizeof g_features[0]);

const feature_t *feature_find(const char *name)
{
    for (int i = 0; i < g_nfeatures; i++)
        if (!strcasecmp(g_features[i].name, name)) return &g_features[i];
    return NULL;
}

int feature_on(const char *name)
{
    char key[48];
    snprintf(key, sizeof key, "FEATURE_%s", name);
    conf_t c = {0};
    if (!conf_load(&c, FEATURES_CONF)) {
        const char *v = conf_get(&c, key, NULL);
        if (v) return v[0] == '1';
    }
    conf_t m = {0};
    conf_load(&m, MAIN_CONF);
    return conf_get(&m, key, md_feature_default(name) ? "1" : "0")[0] == '1';
}

int feature_set(const char *name, int on)
{
    const feature_t *f = feature_find(name);
    if (!f) return -1;
    char key[48];
    snprintf(key, sizeof key, "FEATURE_%s", f->name);
    conf_t c = {0};
    conf_load(&c, FEATURES_CONF);
    conf_set(&c, key, on ? "1" : "0");
    return conf_save(&c, FEATURES_CONF,
                     "# experimental features (dsomod feature, docs/EXPERIMENTAL.md)\n");
}

int cmd_feature(int argc, char **argv)
{
    if (argc < 2 || !strcmp(argv[1], "list")) {
        for (int i = 0; i < g_nfeatures; i++)
            printf("%-9s %-3s %s: %s\n", g_features[i].name, feature_on(g_features[i].name) ? "on" : "off",
                   g_features[i].title, g_features[i].where);
        return 0;
    }
    int on = !strcmp(argv[1], "on"), off = !strcmp(argv[1], "off");
    if ((!on && !off) || argc < 3) {
        fprintf(stderr, "usage: dsomod feature [list] | on NAME | off NAME\n");
        return 2;
    }
    const feature_t *f = feature_find(argv[2]);
    if (!f) { fprintf(stderr, "feature: no feature %s (dsomod feature lists them)\n", argv[2]); return 2; }
    if (feature_set(f->name, on)) { fprintf(stderr, "feature: cannot write %s\n", FEATURES_CONF); return 1; }
    /* (a feature on the web page only has "web" first in where it shows) */
    if (!strncmp(f->where, "web ", 4)) printf("%s %s: the web page follows within 10 s.\n", f->title, on ? "on" : "off");
    else printf("%s %s. Its menu items change at phoenix's next start (dsomod phoenix-restart).\n",
                f->title, on ? "on" : "off");
    return 0;
}
