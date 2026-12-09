/* spec_io.c - the spectrum analyzer's files: spectra as CSV and JSON,
 * records as SigMF, the trace file the web page reads, the reference
 * trace, limit lines, the tracking generator's sweeps, calibration
 * profiles, the internal spur map, EMI limit presets, and samples from a
 * file (SigMF or CSV) as a source (docs/SPECTRUM_ARCHITECTURE.md).
 *
 * Every file is written to NAME.PID first and renamed, so a reader never
 * sees half a file.
 */
#include "spec.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ------------------------------------------------------------- helpers */
static FILE *wopen(const char *path, char *tmp, size_t tn)
{
    snprintf(tmp, tn, "%s.%d", path, (int)getpid());
    return fopen(tmp, "w");
}

static int wclose(FILE *f, const char *tmp, const char *path)
{
    int bad = ferror(f);
    if (fclose(f) || bad || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

int sio_usb_name(const char *stem, const char *ext, char *path, size_t n)
{
    char m[4096];
    if (read_file("/proc/mounts", m, sizeof m) < 0 || !strstr(m, " " USB_ROOT " ")) return -1;
    for (int i = 1; i < 1000; i++) {
        snprintf(path, n, USB_ROOT "/%s_%03d.%s", stem, i, ext);
        if (!file_exists(path)) return 0;
    }
    return -1;
}

static void iso_time(char *b, size_t n)
{
    time_t t = time(NULL);
    strftime(b, n, "%Y-%m-%dT%H:%M:%SZ", gmtime(&t));
}

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') fprintf(f, "\\%c", c);
        else if (c < 0x20) fprintf(f, "\\u%04x", c);
        else fputc(c, f);
    }
    fputc('"', f);
}

/* a number for JSON: NaN and infinities are not JSON */
static void json_num(FILE *f, double v)
{
    if (isfinite(v)) fprintf(f, "%.7g", v);
    else fputs("null", f);
}

static double v2_fs(const spec_acq_t *a, int ch)
{
    return 0.5 * pow(127 * a->vpc[ch & 1], 2);
}

/* ------------------------------------------------------------- spectra */
int sio_save_csv(const char *path, const spec_set_t *s, const spec_acq_t *a, const spec_chan_t *c, int ch)
{
    if (!c->on || !c->P || c->nbins < 2) return -1;
    char tmp[160], ts[32];
    FILE *f = wopen(path, tmp, sizeof tmp);
    if (!f) return -1;
    iso_time(ts, sizeof ts);
    fprintf(f, "# dsomod spectrum %s, %s, CH%d\n", DSOMOD_VERSION, ts, ch + 1);
    fprintf(f, "# model %s, sample rate %.9g Sa/s (phoenix %.9g), %d samples%s\n", a->model, a->fs, a->fs_acq, a->n,
            a->decimated ? " (screen samples, decimated)" : "");
    fprintf(f, "# window %s, RBW %.6g Hz (ENBW %.4f bins), %d segments averaged, %d spectra averaged\n",
            SW_NAMES[s->win], c->info.rbw, c->info.enbw_bins, c->info.segs, c->navg);
    fprintf(f, "# %.6g V/div, probe x%g, %.6g V a sample unit, clipped %d, offset %+.2f dB, reference %g ohm\n",
            a->vdiv[ch & 1], a->probe[ch & 1], a->vpc[ch & 1], a->clipped[ch & 1], s->offset, s->rref);
    fprintf(f, "# nominal bandwidth %.4g Hz: above it the levels are not verified (Extended)\n", a->bw_nominal);
    fprintf(f, "frequency_hz,level_%s,power_v2,raw_v2\n", SU_NAMES[s->unit]);
    double fs2 = v2_fs(a, ch);
    for (int k = 0; k < c->nbins; k++) {
        double p = c->P[k];
        fprintf(f, "%.6f,%.3f,%.6g,%.6g\n", c->f0 + k * c->df,
                spu_from_v2(s->unit, p > 1e-30 ? p : 1e-30, s->rref, fs2) + s->offset, p, c->Praw ? c->Praw[k] : p);
    }
    return wclose(f, tmp, path);
}

int sio_save_json(const char *path, const spec_set_t *s, const spec_acq_t *a, const spec_view_t *v)
{
    char tmp[160], ts[32];
    FILE *f = wopen(path, tmp, sizeof tmp);
    if (!f) return -1;
    iso_time(ts, sizeof ts);
    fprintf(f, "{\"dsomod\":");
    json_str(f, DSOMOD_VERSION);
    fprintf(f, ",\"time\":\"%s\",\"settings\":{", ts);
    const char **keys;
    int nk = spec_keys(&keys);
    for (int i = 0; i < nk; i++) {
        char val[64];
        spec_get_key(s, keys[i], val, sizeof val);
        fprintf(f, "%s", i ? "," : "");
        json_str(f, keys[i]);
        fputc(':', f);
        json_str(f, val);
    }
    fprintf(f, "},\"acquisition\":{\"model\":");
    json_str(f, a->model);
    fprintf(f, ",\"fs\":%.9g,\"fs_acq\":%.9g,\"tdiv\":%.6g,\"n\":%d,\"decimated\":%d,\"frame_ms\":", a->fs, a->fs_acq,
            a->tdiv, a->n, a->decimated);
    json_num(f, a->frame_ms);
    fprintf(f, ",\"rec_s\":");
    json_num(f, a->rec_s);
    fprintf(f, ",\"duty\":");
    json_num(f, a->duty);
    fprintf(f, ",\"vdiv\":[%.6g,%.6g],\"vpc\":[%.6g,%.6g],\"clipped\":[%d,%d],\"bw_nominal\":%.6g},", a->vdiv[0],
            a->vdiv[1], a->vpc[0], a->vpc[1], a->clipped[0], a->clipped[1], a->bw_nominal);
    fprintf(f, "\"f_lo\":%.6f,\"f_hi\":%.6f,\"fmax_ok\":%.6f,\"unit\":\"%s\",\"points\":%d,\"traces\":[", v->f_lo,
            v->f_hi, v->fmax_ok, SU_NAMES[s->unit], v->npts);
    int first = 1;
    for (int t = 0; t < SPEC_TRACES; t++) {
        if (!v->tr_on[t]) continue;
        fprintf(f, "%s{\"trace\":%d,\"mode\":\"%s\",\"ch\":%d,\"levels\":[", first ? "" : ",", t + 1,
                SPEC_TM_NAMES[s->trace[t]], v->tr_ch[t] + 1);
        first = 0;
        for (int i = 0; i < v->npts; i++) {
            fprintf(f, "%s", i ? "," : "");
            json_num(f, v->tr[t][i] > 0 ? sui_level(s, v->tr[t][i]) : NAN);
        }
        fputs("]}", f);
    }
    fputs("],\"markers\":[", f);
    first = 1;
    for (int m = 0; m < SPEC_MARKERS; m++) {
        if (!v->mk[m].on) continue;
        fprintf(f, "%s{\"n\":%d,\"mode\":\"%s\",\"f\":%.6f,\"level\":", first ? "" : ",", m + 1,
                SPEC_MK_NAMES[v->mk[m].mode], v->mk[m].f);
        json_num(f, v->mk[m].v > 0 ? sui_level(s, v->mk[m].v) : NAN);
        fputs(",\"text\":", f);
        json_str(f, v->mk[m].txt);
        fputc('}', f);
        first = 0;
    }
    fputs("],\"measurement\":[", f);
    for (int i = 0; i < v->nmeas; i++) {
        fprintf(f, "%s", i ? "," : "");
        json_str(f, v->meas[i]);
    }
    fputs("],\"status\":", f);
    json_str(f, v->status);
    fputs(",\"warning\":", f);
    json_str(f, v->warn);
    fputs("}\n", f);
    return wclose(f, tmp, path);
}

/* SigMF (sigmf.org, v1.x): STEM.sigmf-data holds the samples as real
 * signed 16-bit little endian (ri16_le) in ADC units; STEM.sigmf-meta the
 * rate, the time and "dsomod:volts_per_unit" to scale them to volts. The
 * scope samples a real signal: there is no I/Q, the frequency is 0. */
int sio_save_sigmf(const char *stem, const spec_acq_t *a, const int16_t *x, int n, int ch, double vpc,
                   char *err, size_t el)
{
    char data[160], meta[160], tmp[176], ts[32];
    if (!x || n <= 0) { snprintf(err, el, "no samples"); return -1; }
    snprintf(data, sizeof data, "%s.sigmf-data", stem);
    snprintf(meta, sizeof meta, "%s.sigmf-meta", stem);
    FILE *f = wopen(data, tmp, sizeof tmp);
    if (!f) { snprintf(err, el, "cannot write %s: %s", data, strerror(errno)); return -1; }
    int16_t buf[512];
    for (int i = 0; i < n;) {
        int k = 0;
        for (; k < 512 && i < n; k++, i++) {
            uint16_t u = (uint16_t)x[i];
            uint8_t *b = (uint8_t *)&buf[k];
            b[0] = (uint8_t)u; b[1] = (uint8_t)(u >> 8);
        }
        fwrite(buf, 2, (size_t)k, f);
    }
    if (wclose(f, tmp, data)) { snprintf(err, el, "cannot write %s", data); return -1; }
    f = wopen(meta, tmp, sizeof tmp);
    if (!f) { snprintf(err, el, "cannot write %s", meta); unlink(data); return -1; }
    iso_time(ts, sizeof ts);
    fprintf(f, "{\n  \"global\": {\n    \"core:datatype\": \"ri16_le\",\n    \"core:sample_rate\": %.9g,\n"
            "    \"core:version\": \"1.0.0\",\n    \"core:num_channels\": 1,\n    \"core:hw\": ", a->fs);
    char hw[64];
    snprintf(hw, sizeof hw, "Hantek %s CH%d", a->model[0] ? a->model : "DSO2000", ch + 1);
    json_str(f, hw);
    fprintf(f, ",\n    \"core:recorder\": \"dsomod %s\",\n    \"core:description\": \"real samples of an oscilloscope "
            "channel, ADC units; volts = sample * dsomod:volts_per_unit\",\n", DSOMOD_VERSION);
    fprintf(f, "    \"dsomod:volts_per_unit\": %.9g,\n    \"dsomod:volts_per_div\": %.6g,\n    \"dsomod:probe\": %g,\n"
            "    \"dsomod:clipped\": %d,\n    \"dsomod:decimated\": %d,\n    \"dsomod:bandwidth_nominal_hz\": %.6g\n  },\n",
            vpc, a->vdiv[ch & 1], a->probe[ch & 1], a->clipped[ch & 1], a->decimated, a->bw_nominal);
    fprintf(f, "  \"captures\": [ { \"core:sample_start\": 0, \"core:frequency\": 0, \"core:datetime\": \"%s\" } ],\n"
            "  \"annotations\": []\n}\n", ts);
    if (wclose(f, tmp, meta)) { snprintf(err, el, "cannot write %s", meta); return -1; }
    return 0;
}

/* the trace file (GET /api/spec/trace): little endian, a header, then
 * npts float32 levels in the display unit for each trace that is on, the
 * reference trace and the limit lines when shown (NaN: no value there).
 *   0  "DSPT"   4 version (1)   8 npts   12 flags (bits 0-3 traces on,
 *   4 reference, 5 upper limit, 6 lower limit, 7 extended, 8 stopped,
 *   9 synthetic, 10 limit failed)   16 f_lo (double)   24 f_hi (double)
 *   32 fmax_ok (double)   40 ref (float)   44 dB/div (float)   48 unit
 *   (int32, SU_*)   52 app (int32)   56 time (int64, s)   64 data */
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }
static void putd(uint8_t *p, double d) { uint64_t u; memcpy(&u, &d, 8); put64(p, u); }
static void putf(uint8_t *p, float d) { uint32_t u; memcpy(&u, &d, 4); put32(p, u); }

static int save_csv_trace(const char *path, const spec_view_t *v)
{
    char tmp[160];
    FILE *f = wopen(path, tmp, sizeof tmp);
    if (!f) return -1;
    fprintf(f, "# dsomod spectrum reference trace: %d points %.6f .. %.6f Hz (V^2 a point)\n", v->npts, v->f_lo, v->f_hi);
    for (int i = 0; i < v->npts; i++)
        fprintf(f, "%.6f,%.6g\n", v->f_lo + (i + 0.5) * (v->f_hi - v->f_lo) / v->npts, v->ref_tr[i]);
    return wclose(f, tmp, path);
}

int sio_save_trace(const char *path, const spec_set_t *s, const spec_view_t *v)
{
    size_t L = strlen(path);
    if (L > 4 && !strcmp(path + L - 4, ".csv")) return save_csv_trace(path, v);
    int np = v->npts > 0 && v->npts <= SPEC_NPTS ? v->npts : 0;
    uint32_t flags = 0;
    for (int t = 0; t < SPEC_TRACES; t++) if (v->tr_on[t]) flags |= 1u << t;
    int lim_hi = 0, lim_lo = 0;
    if (v->lim_on)
        for (int i = 0; i < np; i++) { if (v->lim_hi[i] > 0) lim_hi = 1; if (v->lim_lo[i] > 0) lim_lo = 1; }
    if (v->ref_on) flags |= 1u << 4;
    if (lim_hi) flags |= 1u << 5;
    if (lim_lo) flags |= 1u << 6;
    if (v->ext_on) flags |= 1u << 7;
    if (v->stopped) flags |= 1u << 8;
    if (v->synthetic) flags |= 1u << 9;
    if (v->lim_fail) flags |= 1u << 10;
    uint8_t h[64];
    memset(h, 0, sizeof h);
    memcpy(h, "DSPT", 4);
    put32(h + 4, 1);
    put32(h + 8, (uint32_t)np);
    put32(h + 12, flags);
    putd(h + 16, v->f_lo);
    putd(h + 24, v->f_hi);
    putd(h + 32, v->fmax_ok);
    putf(h + 40, (float)s->ref);
    putf(h + 44, (float)s->dbdiv);
    put32(h + 48, (uint32_t)s->unit);
    put32(h + 52, (uint32_t)s->app);
    put64(h + 56, (uint64_t)time(NULL));
    char tmp[160];
    FILE *f = wopen(path, tmp, sizeof tmp);
    if (!f) return -1;
    fwrite(h, 1, sizeof h, f);
    uint8_t row[SPEC_NPTS * 4];
    const float *src[SPEC_TRACES + 3];
    int ns = 0;
    for (int t = 0; t < SPEC_TRACES; t++) if (v->tr_on[t]) src[ns++] = v->tr[t];
    if (v->ref_on) src[ns++] = v->ref_tr;
    if (lim_hi) src[ns++] = v->lim_hi;
    if (lim_lo) src[ns++] = v->lim_lo;
    for (int k = 0; k < ns; k++) {
        for (int i = 0; i < np; i++) putf(row + 4 * i, src[k][i] > 0 ? (float)sui_level(s, src[k][i]) : NAN);
        fwrite(row, 4, (size_t)np, f);
    }
    return wclose(f, tmp, path);
}

int sio_load_trace(const char *path, float *tr, int max)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[128];
    int n = 0;
    while (n < max && fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        char *c = strchr(line, ',');
        tr[n++] = (float)atof(c ? c + 1 : line);
    }
    fclose(f);
    return n;
}

/* CSV lines "frequency_hz,upper[,lower]" in the display unit (a lower
 * limit -300 or none: no lower limit), sorted by frequency */
int sio_load_limit(const char *path, double *f, double *hi, double *lo, int max)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    char line[160];
    int n = 0;
    while (n < max && fgets(line, sizeof line, fp)) {
        char *p = line;
        while (isspace((unsigned char)*p)) p++;
        if (*p == '#' || !*p || isalpha((unsigned char)*p)) continue;
        double a, b, c = -300;
        int k = sscanf(p, "%lf , %lf , %lf", &a, &b, &c);
        if (k < 2 || !isfinite(a) || !isfinite(b)) continue;
        if (n && a < f[n - 1]) continue;              /* must rise */
        f[n] = a; hi[n] = b; lo[n] = k >= 3 ? c : -300;
        n++;
    }
    fclose(fp);
    return n;
}

/* ------------------------------------------------------------- tracking generator */
int sio_save_tg(const char *path, const spec_tg_t *t)
{
    if (t->done <= 0) return -1;
    char tmp[160], ts[32];
    FILE *f = wopen(path, tmp, sizeof tmp);
    if (!f) return -1;
    iso_time(ts, sizeof ts);
    fprintf(f, "# dsomod tracking generator sweep %s, %s: %d of %d points\n", DSOMOD_VERSION, ts, t->done, t->n);
    fprintf(f, "frequency_hz,gain_db,phase_deg,normalised_db,valid,limit_fail\n");
    for (int i = 0; i < t->done; i++) {
        double nd = t->norm_n == t->n ? t->g_db[i] - t->norm[i] : NAN;
        fprintf(f, "%.6f,%.4f,%.3f,%.4f,%d,%d\n", t->f[i], t->g_db[i], t->ph[i], nd, t->ok[i], t->fail[i]);
    }
    return wclose(f, tmp, path);
}

int sio_load_tgnorm(const char *path, spec_tg_t *t)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[160];
    int n = 0;
    double f0 = 0, f1 = 0;
    while (n < SPEC_TG_MAX && fgets(line, sizeof line, f)) {
        if (!isdigit((unsigned char)line[0])) continue;
        double fr, g;
        if (sscanf(line, "%lf,%lf", &fr, &g) != 2) continue;
        if (!n) f0 = fr;
        f1 = fr;
        t->norm[n++] = g;
    }
    fclose(f);
    t->norm_n = n;
    t->norm_f0 = f0;
    t->norm_f1 = f1;
    return n ? 0 : -1;
}

/* ------------------------------------------------------------- calibration profiles */
static int cal_name_ok(const char *n)
{
    if (!n[0] || n[0] == '.') return 0;
    for (const char *p = n; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_' && *p != '.') return 0;
    return 1;
}

/* SPEC_CAL_DIR/NAME.csv: "# key=value" lines (name, date, max_gain_db),
 * then "frequency_hz,correction_db,uncertainty_db" sorted by frequency */
int sio_load_cal(const char *name, spec_cal_t *c, char *err, size_t el)
{
    char path[160];
    memset(c, 0, sizeof *c);
    c->max_gain_db = 10;
    if (!cal_name_ok(name)) { if (err) snprintf(err, el, "bad profile name"); return -1; }
    snprintf(c->name, sizeof c->name, "%s", name);
    snprintf(path, sizeof path, SPEC_CAL_DIR "/%s.csv", name);
    FILE *f = fopen(path, "r");
    if (!f) { if (err) snprintf(err, el, "no profile %s", name); return -1; }
    char line[160];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '#') {
            char *e = strchr(line, '=');
            if (!e) continue;
            *e = 0;
            char *k = line + 1;
            while (*k == ' ') k++;
            if (!strcmp(k, "date")) snprintf(c->date, sizeof c->date, "%s", e + 1);
            else if (!strcmp(k, "max_gain_db")) c->max_gain_db = atof(e + 1);
            continue;
        }
        double fr, d, u = 0.5;
        int k = sscanf(line, "%lf,%lf,%lf", &fr, &d, &u);
        if (k < 2 || c->n >= 64 || !isfinite(fr) || !isfinite(d)) continue;
        if (c->n && fr <= c->f[c->n - 1]) continue;
        c->f[c->n] = fr; c->corr_db[c->n] = d; c->unc_db[c->n] = u;
        c->n++;
    }
    fclose(f);
    if (!c->n) { if (err) snprintf(err, el, "profile %s has no points", name); return -1; }
    return 0;
}

int sio_save_cal(const char *name, const spec_cal_t *c)
{
    if (!cal_name_ok(name)) return -1;
    mkdir(CONF_DIR, 0755);
    mkdir(SPEC_CAL_DIR, 0755);
    char path[160], tmp[176];
    snprintf(path, sizeof path, SPEC_CAL_DIR "/%s.csv", name);
    FILE *f = wopen(path, tmp, sizeof tmp);
    if (!f) return -1;
    fprintf(f, "# dsomod spectrum calibration profile (docs/SPECTRUM_CALIBRATION.md)\n# name=%s\n# date=%s\n"
            "# max_gain_db=%g\n# frequency_hz,correction_db,uncertainty_db\n", name, c->date, c->max_gain_db);
    for (int i = 0; i < c->n; i++) fprintf(f, "%.6f,%.4f,%.3f\n", c->f[i], c->corr_db[i], c->unc_db[i]);
    return wclose(f, tmp, path);
}

/* the correction at f: linear between the points, the end values outside
 * (with 3 dB more uncertainty), never more gain than max_gain_db (a
 * correction must not lift the noise of a band the scope does not pass) */
double sio_cal_db(const spec_cal_t *c, double f, double *unc)
{
    double d, u;
    if (!c || c->n <= 0) { if (unc) *unc = 0; return 0; }
    if (f <= c->f[0]) { d = c->corr_db[0]; u = c->unc_db[0] + (f < c->f[0] ? 3 : 0); }
    else if (f >= c->f[c->n - 1]) { d = c->corr_db[c->n - 1]; u = c->unc_db[c->n - 1] + (f > c->f[c->n - 1] ? 3 : 0); }
    else {
        int j = 0;
        while (j < c->n - 2 && c->f[j + 1] < f) j++;
        double t = (f - c->f[j]) / (c->f[j + 1] - c->f[j]);
        d = c->corr_db[j] + t * (c->corr_db[j + 1] - c->corr_db[j]);
        u = c->unc_db[j] + t * (c->unc_db[j + 1] - c->unc_db[j]);
    }
    if (d > c->max_gain_db) d = c->max_gain_db;
    if (unc) *unc = u;
    return d;
}

int sio_load_spurs(const char *path, double *f, int max)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    char line[128];
    int n = 0;
    while (n < max && fgets(line, sizeof line, fp)) {
        if (!isdigit((unsigned char)line[0])) continue;
        double v = atof(line);
        if (v > 0) f[n++] = v;
    }
    fclose(fp);
    return n;
}

/* ------------------------------------------------------------- samples from a file */
/* a number after "key": in a small JSON text */
static int json_numkey(const char *js, const char *key, double *out)
{
    const char *p = strstr(js, key);
    if (!p) return -1;
    p = strchr(p + strlen(key), ':');
    if (!p) return -1;
    char *e;
    double d = strtod(p + 1, &e);
    if (e == p + 1) return -1;
    *out = d;
    return 0;
}

static int json_strkey(const char *js, const char *key, char *out, size_t n)
{
    const char *p = strstr(js, key);
    if (!p || !(p = strchr(p + strlen(key), ':')) || !(p = strchr(p, '"'))) return -1;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < n) out[i++] = *p++;
    out[i] = 0;
    return 0;
}

#define FILE_MAX_SAMPLES (1 << 20)

static int load_sigmf(const char *path, int16_t **x, int *n, double *fs, double *vpc, char *err, size_t el)
{
    char stem[160], meta[176], data[176];
    snprintf(stem, sizeof stem, "%s", path);
    char *dot = strstr(stem, ".sigmf");
    if (dot) *dot = 0;
    snprintf(meta, sizeof meta, "%s.sigmf-meta", stem);
    snprintf(data, sizeof data, "%s.sigmf-data", stem);
    char js[4096];
    if (read_file(meta, js, sizeof js) < 0) { snprintf(err, el, "cannot read %s", meta); return -1; }
    char dt[24] = "";
    double rate = 0, vu = 0, nch = 1;
    json_strkey(js, "\"core:datatype\"", dt, sizeof dt);
    json_numkey(js, "\"core:sample_rate\"", &rate);
    json_numkey(js, "\"core:num_channels\"", &nch);
    if (json_numkey(js, "\"dsomod:volts_per_unit\"", &vu)) vu = 0;
    if (rate <= 0) { snprintf(err, el, "no core:sample_rate"); return -1; }
    if (nch != 1) { snprintf(err, el, "one channel only"); return -1; }
    int bytes = 0, isf = 0, be = 0;
    if (!strcmp(dt, "ri8") || !strcmp(dt, "ri8_le")) bytes = 1;
    else if (!strcmp(dt, "ri16_le")) bytes = 2;
    else if (!strcmp(dt, "ri16_be")) { bytes = 2; be = 1; }
    else if (!strcmp(dt, "rf32_le")) { bytes = 4; isf = 1; }
    else { snprintf(err, el, "datatype %s: real ri8, ri16 or rf32_le only (the scope's samples are real)", dt); return -1; }
    FILE *f = fopen(data, "rb");
    if (!f) { snprintf(err, el, "cannot read %s", data); return -1; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    long cnt = len / bytes;
    if (cnt > FILE_MAX_SAMPLES) cnt = FILE_MAX_SAMPLES;
    if (cnt < 64) { fclose(f); snprintf(err, el, "too few samples"); return -1; }
    uint8_t *raw = malloc((size_t)cnt * (size_t)bytes);
    int16_t *o = malloc((size_t)cnt * 2);
    if (!raw || !o || fread(raw, (size_t)bytes, (size_t)cnt, f) != (size_t)cnt) {
        fclose(f); free(raw); free(o); snprintf(err, el, "cannot read the samples"); return -1;
    }
    fclose(f);
    double scale = vu > 0 ? vu : 1.0 / SPEC_CODES_DIV;
    if (isf) {
        /* volts: scale to +-127 units like the scope's ADC (at least 8 bits kept) */
        float mx = 0;
        for (long i = 0; i < cnt; i++) { float v; memcpy(&v, raw + 4 * i, 4); if (fabsf(v) > mx) mx = fabsf(v); }
        scale = mx > 0 ? mx / 8000.0 : 1;
        for (long i = 0; i < cnt; i++) { float v; memcpy(&v, raw + 4 * i, 4); o[i] = (int16_t)lrintf(v / (float)scale); }
    } else if (bytes == 1) {
        for (long i = 0; i < cnt; i++) o[i] = (int8_t)raw[i];
    } else {
        for (long i = 0; i < cnt; i++)
            o[i] = (int16_t)(be ? (raw[2 * i] << 8 | raw[2 * i + 1]) : (raw[2 * i] | raw[2 * i + 1] << 8));
    }
    free(raw);
    *x = o; *n = (int)cnt; *fs = rate; *vpc = scale;
    return 0;
}

/* CSV: "time_s,volts" lines (the rate from the time column) or one volts
 * column with "# sample_rate=..." */
static int load_csv(const char *path, int16_t **x, int *n, double *fs, double *vpc, char *err, size_t el)
{
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, el, "cannot read %s", path); return -1; }
    int cap = 65536, k = 0;
    float *v = malloc((size_t)cap * 4);
    double t0 = NAN, t1 = NAN, rate = 0;
    char line[160];
    while (v && fgets(line, sizeof line, f) && k < FILE_MAX_SAMPLES) {
        if (line[0] == '#') {
            char *p = strstr(line, "sample_rate=");
            if (p) rate = atof(p + 12);
            continue;
        }
        double a, b;
        int m = sscanf(line, "%lf,%lf", &a, &b);
        if (m < 1) continue;
        if (k == cap) {
            float *nv = realloc(v, (size_t)cap * 2 * 4);
            if (!nv) break;
            v = nv; cap *= 2;
        }
        if (m == 2) { if (!k) t0 = a; t1 = a; v[k++] = (float)b; }
        else v[k++] = (float)a;
    }
    fclose(f);
    if (!v || k < 64) { free(v); snprintf(err, el, "too few samples"); return -1; }
    if (isfinite(t0) && isfinite(t1) && t1 > t0) rate = (k - 1) / (t1 - t0);
    if (rate <= 0) { free(v); snprintf(err, el, "no sample rate (time column or # sample_rate=)"); return -1; }
    float mx = 0;
    for (int i = 0; i < k; i++) if (fabsf(v[i]) > mx) mx = fabsf(v[i]);
    double scale = mx > 0 ? mx / 8000.0 : 1;
    int16_t *o = malloc((size_t)k * 2);
    if (!o) { free(v); snprintf(err, el, "out of memory"); return -1; }
    for (int i = 0; i < k; i++) o[i] = (int16_t)lrint(v[i] / scale);
    free(v);
    *x = o; *n = k; *fs = rate; *vpc = scale;
    return 0;
}

int sio_load_file(const char *path, int16_t **x, int *n, double *fs, double *vpc, char *err, size_t el)
{
    *x = NULL; *n = 0;
    if (strstr(path, ".sigmf")) return load_sigmf(path, x, n, fs, vpc, err, el);
    size_t L = strlen(path);
    if (L > 4 && !strcasecmp(path + L - 4, ".csv")) return load_csv(path, x, n, fs, vpc, err, el);
    snprintf(err, el, "SigMF (.sigmf-meta) or CSV only");
    return -1;
}

/* ------------------------------------------------------------- EMI limit lines */
/* The presets are the conducted (mains port) limits as commonly quoted for
 * CISPR 32 / EN 55032 (and CISPR 11 group 1 alike), in dBuV at the LISN's
 * output, 150 kHz .. 30 MHz; in the first range the limit falls linearly
 * with log f. They are a pre-compliance guide: check them against the
 * standard that applies to the product (docs/SPECTRUM_KNOWN_LIMITATIONS.md).
 * Outside 150 kHz .. 30 MHz there is no preset: NAN. */
typedef struct { double f0, f1, qp0, qp1, av0, av1; } emil_t;
static const emil_t EMIL_B[] = {
    { 150e3, 500e3, 66, 56, 56, 46 },
    { 500e3, 5e6, 56, 56, 46, 46 },
    { 5e6, 30e6, 60, 60, 50, 50 },
};
static const emil_t EMIL_A[] = {
    { 150e3, 500e3, 79, 79, 66, 66 },
    { 500e3, 30e6, 73, 73, 60, 60 },
};

#define EMI_FILE CONF_DIR "/spectrum-emilimit.csv"

/* EL_FILE: "frequency_hz,qp_dbuv,avg_dbuv" lines; read again when it changes */
static double emi_file_limit(int qp, double f)
{
    static double ff[64], fq[64], fa[64];
    static int nf = -1;
    static time_t mt;
    struct stat st;
    if (stat(EMI_FILE, &st)) return NAN;
    if (nf < 0 || st.st_mtime != mt) {
        mt = st.st_mtime;
        nf = sio_load_limit(EMI_FILE, ff, fq, fa, 64);
    }
    if (nf < 2 || f < ff[0] || f > ff[nf - 1]) return NAN;
    int j = 0;
    while (j < nf - 2 && ff[j + 1] < f) j++;
    double u = (log(f) - log(ff[j])) / (log(ff[j + 1]) - log(ff[j]));
    const double *v = qp ? fq : fa;
    if (!qp && fa[j] <= -299) return NAN;
    return v[j] + u * (v[j + 1] - v[j]);
}

double sio_emi_limit(int preset, int qp, double f)
{
    const emil_t *t;
    int n;
    if (preset == EL_FILE) return emi_file_limit(qp, f);
    if (preset == EL_CLASSB) { t = EMIL_B; n = (int)(sizeof EMIL_B / sizeof *EMIL_B); }
    else if (preset == EL_CLASSA) { t = EMIL_A; n = (int)(sizeof EMIL_A / sizeof *EMIL_A); }
    else return NAN;
    for (int i = 0; i < n; i++) {
        if (f < t[i].f0 || f > t[i].f1) continue;
        double u = (log(f) - log(t[i].f0)) / (log(t[i].f1) - log(t[i].f0));
        return qp ? t[i].qp0 + u * (t[i].qp1 - t[i].qp0) : t[i].av0 + u * (t[i].av1 - t[i].av0);
    }
    return NAN;
}
