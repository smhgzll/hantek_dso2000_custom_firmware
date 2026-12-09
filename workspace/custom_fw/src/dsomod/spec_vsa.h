/* spec_vsa.h - vector signal analysis (digital demodulation) for dsomod's
 * spectrum analyzer: BPSK, QPSK, 8PSK and 16QAM measured from a real (not
 * I/Q) record of ADC samples, the way a Keysight 89600 VSA does it.
 *
 * Written for the scope's ARM926EJ-S (no FPU): every loop over the full
 * record is integer (sfft.c's DDC and FFT, the matched filter, the carrier
 * and clock searches, the symbol interpolator); single-precision float is
 * used per symbol (a few thousand values) and double for the small solves.
 * The same file builds on a PC: tests/spectrum/test_vsa.py checks it
 * against signals made with NumPy.
 *
 * What svsa_run does, in order:
 *   carrier    cfg.fc, or (cfg.fc = 0) the centre of the occupied band of
 *   (coarse)   a Welch spectrum (Hann, up to 16 segments): the midpoints of
 *              its -10 dB edges; the band must stand 10 dB above the 20th
 *              percentile and be 0.3 to 3 symbol rates wide
 *   DDC        sddc_run mixes it to 0 Hz, low-passes and keeps every D-th
 *              sample, D = fs / (8 rsym) rounded down: 8 to 16 samples a
 *              symbol (below 16 samples a symbol in the record D = 1; below
 *              8 the matched filter's output is upsampled by 2)
 *   matched    root raised cosine (cfg.alpha) applied in the frequency
 *   filter     domain on the whole record (one fixed-point FFT of the DDC
 *              output, one inverse FFT a pass): exact for any roll-off,
 *              centred on the carrier and scaled to the symbol rate as
 *              known at that point; the first pass is centred on the
 *              centroid of the band's power
 *   timing     Oerder & Meyr: the symbol-rate line of |y|^2 in blocks of
 *              64 .. 128 symbols; a line through the block phases gives the
 *              phase and the symbol rate (the rate is kept only if it adds
 *              the blocks up better than the nominal rate). Then the symbol
 *              phase that brings the moduli closest to the constellation's
 *              rings (16 phases a symbol; 16QAM: ring scale by least
 *              squares)
 *   symbols    8-point Lagrange interpolation (a 1024-phase Q14 table) at
 *              t_n = t_c + (n - n_c) T, T not an integer number of samples
 *   carrier    the M-th power line of the symbols (M = 2 BPSK, 4 QPSK and
 *   (fine)     16QAM: inner and corner points only, 8 8PSK), which repeats
 *              every rsym / M; of the candidates within half a symbol rate
 *              of the band's centroid the one whose line in the M-th power
 *              of the oversampled y is strongest, weighted by a Gaussian
 *              about the centroid (its own spread). The matched filter is
 *              then run again on that carrier at the rate found
 *   refinement iterated: decisions, least squares of v = A d + B conj(d) + C
 *              (A gain and phase, B I/Q imbalance, C origin offset; BPSK:
 *              B = 0), a Gauss-Newton step of the phase ramp (residual
 *              frequency) and of t_c and T (timing and clock) from the
 *              residuals and the signal's slope, re-interpolation; if the
 *              clock moved by more than 30 ppm, once more on a matched
 *              filter at the refined rate
 *
 * Metrics, on the corrected symbols m_n (A, B, C, the phase ramp undone:
 * m = (conj(A) w - B conj(w)) / (|A|^2 - |B|^2), w = v - C) against the
 * ideal points r_n (the constellation has rms 1, all points equally likely):
 *   evm_rms_pct     100 sqrt(mean |m - r|^2)        (reference: rms 1)
 *   evm_pk_pct      100 max |m - r|, at symbol evm_pk_sym
 *   mag_err_rms_pct 100 sqrt(mean (|m| - |r|)^2)
 *   phase_err_rms_deg sqrt(mean arg(m conj r)^2), degrees
 *   mer_db          10 log10(sum |r|^2 / sum |m - r|^2)
 *   rho             |sum m conj(r)|^2 / (sum |m|^2 sum |r|^2)
 *   iq_offset_db    20 log10(|C| / sqrt(|A|^2 + |B|^2)): the origin offset
 *                   against the constellation's rms (-200 dB: none)
 *   gain_imb_db     20 log10(|A + B| / |A - B|): the I axis's gain over the
 *                   Q axis's (A + B is where the I axis lands, j (A - B) the
 *                   Q axis)
 *   quad_err_deg    arg(A - B) - arg(A + B): the angle between the I and Q
 *                   axes minus 90 degrees (> 0: more than 90 apart)
 *   BPSK has no Q information: gain_imb_db and quad_err_deg are NaN. Both
 *   are relative to the decided constellation's axes: when the decisions are
 *   rotated by 90 degrees against the transmitter's (see below) the I and Q
 *   axes swap and both change sign; an 8PSK rotation by 45 degrees mixes
 *   them.
 *   fc_found        the carrier (DDC frequency + the fitted phase ramp);
 *                   freq_err_hz = fc_found - cfg.fc (0 when cfg.fc = 0)
 *   rsym_found      the symbol rate from the fitted T; clock_err_ppm =
 *                   1e6 (rsym_found / cfg.rsym - 1)
 *   amp_v           sqrt(|A|^2 + |B|^2) in volts: the gain from the ideal
 *                   constellation (rms 1) to the complex envelope at the
 *                   symbol instants (x = Re{e(t) exp(j 2 pi fc t)}; the
 *                   matched filter has unit gain in its flat band, so a
 *                   transmitted RRC whose raised cosine peaks at 1 gives the
 *                   symbol values themselves): the rms over a long, random
 *                   symbol stream, not over this record's symbols
 * The constellation's rotation is ambiguous by its symmetry (M-th power):
 * decisions are right up to that rotation (no sync word is searched).
 *
 * Constellations (Gray coded; dec[] indexes con_i / con_q):
 *   BPSK  0: +1, 1: -1
 *   QPSK  (+-1 +-j) / sqrt 2; bit 0 set: I < 0, bit 1 set: Q < 0
 *   8PSK  exp(j k pi / 4) at index k ^ (k >> 1)
 *   16QAM ((2i - 3) + j (2q - 3)) / sqrt 10 at index (g(i) << 2) | g(q),
 *         g(v) = v ^ (v >> 1)
 *
 * Failure (svsa_run returns -1, r->err says why): bad configuration, too
 * few samples, a symbol rate above fs / 4, a band that does not fit between
 * DC and fs / 2, fewer than 20 symbols, no memory, no carrier (auto search:
 * no band or one of the wrong width), no symbol clock (O&M line below 0.3 %
 * of the power, or a rate more than 1 % off), no M-th power line (below 6
 * times the mean bin or a quarter of the symbols used), a singular fit, or
 * lock failed: EVM above 0.35 of the distance between neighbouring ideal
 * points (BPSK 70 %, QPSK 49.5 %, 8PSK 26.8 %, 16QAM 22.1 %; noise alone
 * gives more). It never reads x beyond n and never writes to it.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

enum { SV_BPSK, SV_QPSK, SV_8PSK, SV_16QAM, SV_N };
extern const char *const SV_NAMES[SV_N];        /* "BPSK", "QPSK", "8PSK", "16QAM" */

typedef struct {
    int fmt;            /* SV_* */
    double fs;          /* sample rate of x, Sa/s */
    double fc;          /* carrier frequency, Hz; 0: find it from the record */
    double rsym;        /* nominal symbol rate, Bd */
    double alpha;       /* RRC roll-off (0.05 .. 1); the matched filter uses it */
    int max_sym;        /* symbols to analyse at most (measurement length); 0: all */
    /* additions (0 = default) */
    int sps_eye;        /* points a symbol in the eye and vector traces, 2 .. 32; 0: 8 */
    int eye_max;        /* eye traces at most (one per symbol from the first); 0: 256, < 0: all */
    int vec_max;        /* symbols in the vector trace at most; 0: 512, < 0: all */
} svsa_cfg_t;

typedef struct {
    int nsym;
    float *si, *sq;                 /* measured symbols after all corrections, scaled so the ideal constellation has rms 1 */
    uint8_t *dec;                   /* decided symbol index per symbol (Gray-coded constellation index) */
    int ncon; float con_i[16], con_q[16];   /* the ideal constellation, rms 1 */
    double evm_rms_pct, evm_pk_pct; int evm_pk_sym;
    double mag_err_rms_pct, phase_err_rms_deg;
    double fc_found, freq_err_hz;   /* carrier found; minus cfg.fc (0 if cfg.fc was 0) */
    double rsym_found, clock_err_ppm;
    double iq_offset_db;            /* origin offset relative to the constellation rms, dB (very negative = none) */
    double mer_db, quad_err_deg, gain_imb_db, rho;
    double amp_v;                   /* rms symbol amplitude in volts (input units, before normalisation) */
    int sps_eye;                    /* points per symbol in the eye and vector traces (e.g. 8) */
    int eye_n;                      /* eye traces, each 2 * sps_eye + 1 points */
    float *eye_i, *eye_q;           /* trace k = points [k (2 sps_eye + 1), ...): symbol k at its middle point */
    int vec_n; float *vi, *vq;      /* corrected baseband after the matched filter, sps_eye points a symbol (I/Q vector trace); point k sps_eye = symbol k */
    char err[96];                   /* why svsa_run failed */
    /* additions */
    double t_first;                 /* time of symbol 0 after x[0], s (the symbols follow every 1 / rsym_found) */
    int decim, taps;                /* the DDC's decimation and FIR length */
    double sps;                     /* samples a symbol where the symbols are interpolated */
    int iters;                      /* refinement passes made */
} svsa_res_t;

/* r is overwritten (call svsa_free on an earlier result first); 0 ok, -1
 * failed (r->err; nothing allocated) */
int    svsa_run(const svsa_cfg_t *cfg, const int16_t *x, int n, double vpc, svsa_res_t *r);
void   svsa_free(svsa_res_t *r);
/* an upper bound of the heap svsa_run allocates for this configuration and
 * record length, results included (plus 40 KB of static tables, built on
 * the first call, and about 10 KB of stack); 0 if the configuration is not
 * usable */
size_t svsa_bytes(const svsa_cfg_t *cfg, int n);
