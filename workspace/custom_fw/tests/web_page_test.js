/* Unit tests of the web page's pure functions: the DSOW parser, FFT, spectrum,
 * peaks, statistics, the virtual channel expressions, the Arb editor's helpers and
 * the Logic tab's parser, decoders and file writers, the audio analyzer, the
 * SDR, the analog TV decoder and the measurement logger
 * (the code between "ana:pure begin" and "ana:pure end" in web_index.html).
 *
 *   node tests/web_page_test.js src/dsomod/web_index.html      (make test-web)
 */
const fs = require("fs");
const src = fs.readFileSync(process.argv[2], "utf8");
const a = src.indexOf("/* ana:pure begin"), b = src.indexOf("/* ana:pure end */");
if (a < 0 || b < 0) throw new Error("markers");
require("vm").runInThisContext(src.slice(a, b));
let fails = 0;
const ok = (c, m) => { if (!c) { fails++; console.log("FAIL", m); } else console.log("ok  ", m); };
const near = (x, y, tol) => Math.abs(x - y) <= tol;
// live values: the same number of characters for every value of a range (eng, engFix)
{
  const e0 = src.indexOf("const SI = [["), e1 = src.indexOf("const engMem = ");
  if (e0 < 0 || e1 < e0) throw new Error("eng");
  const engFix = require("vm").runInThisContext("(() => {" + src.slice(e0, e1) + "return engFix; })()");
  const t = (v, u, d) => engFix(v, u, d).join("|");
  ok(t(0.12, "V") === "120.0|mV" && t(0.1208, "V") === "120.8|mV" && t(-0.004, "V") === "-4.000|mV", "live: millivolts " + t(0.12, "V"));
  ok(t(1e6, "Hz") === "1.000|MHz" && t(24.99998e6, "Hz") === "25.00|MHz" && t(999.4, "Hz") === "999.4|Hz", "live: frequencies " + t(1e6, "Hz"));
  ok(t(50, "%") === "50.00|%" && t(0, "V") === "0.000|V" && t(null, "V") === "—|" && t(undefined, "V") === "—|" && t(NaN, "s") === "—|", "live: percent, zero, none");
  ok(t(2.952e-7, "s", 5) === "295.20|ns" && t(-0.5, "V rms") === "-500.0|mV rms", "live: more digits, a long unit");
  const m = {}, k = v => engFix(v, "Hz", undefined, m).join("|");
  ok([k(1000), k(999.3), k(0), k(900), k(899), k(950), k(1001)].join(" ") === "1.000|kHz 0.999|kHz 0.000|kHz 0.900|kHz 899.0|Hz 950.0|Hz 1.001|kHz", "live: the prefix stays");
}
// DSOW
{
  const m = 3, buf = new ArrayBuffer(64 + 2 * m), dv = new DataView(buf), u8 = new Uint8Array(buf);
  u8.set([68, 83, 79, 87]); dv.setUint16(4, 1, true); dv.setUint16(6, 64, true); dv.setUint32(8, 3, true); dv.setUint32(16, 3, true); dv.setUint32(20, 3, true);
  dv.setFloat64(28, 1e6, true); dv.setFloat64(36, 1e-3, true); dv.setFloat32(44, 0.5, true); dv.setFloat32(48, 2, true);
  dv.setInt16(52, 25, true); dv.setInt16(54, -25, true); u8[56] = 3; u8.set([25, 50, 0], 64); u8.set([0, -25 & 255, 25], 67);
  const r = dsowParse(buf);
  ok(r.n === 3 && r.fs === 1e6 && r.ch[1].length === 3 && r.ch[2][1] === -25, "dsow parse");
  const v1 = toVolts(r, 1, r.ch[1]), v2 = toVolts(r, 2, r.ch[2]);
  ok(v1[0] === 0 && v1[1] === 0.5 && v1[2] === -0.5 && v2[0] === 2 && v2[1] === 0 && v2[2] === 4, "volts " + [...v1, ...v2]);
  let thrown = false; try { dsowParse(buf.slice(0, 69)); } catch (e) { thrown = true; } ok(thrown, "short answer refused");
}
// the Terminal tab's rows and keys
{
  ok(tmHtml(["a<b> & c", 0, "red", 1 << 9 | 128]) === 'a&lt;b&gt; &amp; c<span style="color:#e5534b">red</span>', "terminal row: " + tmHtml(["a<b> & c", 0, "red", 1 << 9 | 128]));
  ok(tmCss(16) === "color:#0b0f14;background:#d8dee9", "reverse " + tmCss(16));
  ok(tmCss(128 | 1 << 9 | 256 | 4 << 17 | 1) === "color:#ff938a;background:#539bf5", "bold red on blue " + tmCss(128 | 1 << 9 | 256 | 4 << 17 | 1));
  ok(tmCss(8 | 64).endsWith("text-decoration:underline line-through") && tmCss(64).endsWith("line-through"), "lines " + tmCss(72));
  ok(tmColor(196) === "#ff0000" && tmColor(232) === "#080808" && tmColor(255) === "#eeeeee" && tmColor(16) === "#000000", "palette");
  ok(tmText(["ab", 3, "c", 0]) === "abc" && tmHtml([]) === "", "row text");
  const K = (key, o, app) => JSON.stringify(tmKey(Object.assign({ key, shiftKey: false, altKey: false, ctrlKey: false, metaKey: false }, o), app));
  for (const [got, want, what] of [[K("ArrowUp"), '"\\u001b[A"', "Up"], [K("ArrowUp", {}, 1), '"\\u001bOA"', "Up, application keys"], [K("ArrowLeft", { ctrlKey: true }), '"\\u001b[1;5D"', "Ctrl+Left"],
    [K("c", { ctrlKey: true }), '"\\u0003"', "Ctrl+C"], [K("F5"), '"\\u001b[15~"', "F5"], [K("Enter"), '"\\r"', "Enter"], [K("Backspace"), '"\x7f"', "Backspace"], [K("a"), "null", "a letter: the browser's input event"],
    [K("@", { ctrlKey: true, altKey: true }), "null", "AltGr on Windows"], [K("b", { altKey: true }), '"\\u001bb"', "Alt+B"], [K("l", { metaKey: true }), "null", "Cmd+L"], [K("Dead"), "null", "a dead key"]])
    ok(got === want, "terminal key " + what + ": " + got);
}
// the browser's time zone as a POSIX rule, for zones of Node's own database
{
  const offIn = z => {
    const f = new Intl.DateTimeFormat("en-US", { timeZone: z, hourCycle: "h23", year: "numeric", month: "numeric", day: "numeric", hour: "numeric", minute: "numeric", second: "numeric" });
    return ms => { const p = {}; for (const q of f.formatToParts(ms)) p[q.type] = +q.value; return Math.round((Date.UTC(p.year, p.month - 1, p.day, p.hour, p.minute, p.second) - Math.floor(ms / 1000) * 1000) / 60000); };
  };
  const now = Date.UTC(2026, 11, 12);
  for (const [z, want, rule] of [["Europe/Istanbul", "+03:00", true], ["Asia/Kathmandu", "+05:45", true], ["America/St_Johns", "<-0330>3:30<-0230>,M3.2.0/2,M11.1.0/2", true],
    ["Europe/Berlin", "<+01>-1<+02>,M3.5.0/2,M10.5.0/3", true], ["America/New_York", "<-05>5<-04>,M3.2.0/2,M11.1.0/2", true],
    ["Australia/Lord_Howe", "<+1030>-10:30<+11>-11,M10.1.0/2,M4.1.0/2", true], ["Pacific/Auckland", "<+12>-12<+13>,M9.5.0/2,M4.1.0/3", true],
    ["Europe/London", "<+00>0<+01>,M3.5.0/1,M10.5.0/2", true], ["Africa/Casablanca", "+01:00", false]]) {
    const r = zoneOf(offIn(z), now);
    ok(r.tz === want && r.rule === rule, "zone " + z + ": " + r.tz + (r.rule ? "" : " (no rule)"));
  }
}
// FFT vs DFT
{
  const N = 64, re = new Float64Array(N), im = new Float64Array(N), x = [];
  for (let i = 0; i < N; i++) { x.push(Math.sin(i * 0.37) + 0.3 * Math.cos(i * 1.9) + (i % 5) * 0.1); re[i] = x[i]; }
  fft(re, im);
  let err = 0;
  for (let k = 0; k < N; k++) { let sr = 0, si = 0; for (let i = 0; i < N; i++) { sr += x[i] * Math.cos(2 * Math.PI * k * i / N); si -= x[i] * Math.sin(2 * Math.PI * k * i / N); } err = Math.max(err, Math.hypot(sr - re[k], si - im[k])); }
  ok(err < 1e-9, "fft = dft, max error " + err.toExponential(2));
}
// spectrum level: 1 V peak sine at 1 kHz, fs 100 kHz, 2.5 dB bins off-centre
for (const w of Object.keys(WINDOWS)) {
  const fs_ = 100000, N = 16384, x = new Float64Array(N);
  const f = 1000.37;
  for (let i = 0; i < N; i++) x[i] = Math.sin(2 * Math.PI * f * i / fs_) + 0.5;
  const s = spectrum(x, w, 65536), f0 = fs_ / s.N, p = peaks(s.v, f0, 3, true);
  const tol = w === "flattop" ? 0.02 : w === "rect" ? 4 : w === "hann" ? 1.5 : w === "hamming" ? 1.8 : 0.9;
  ok(s.N === 16384 && near(p[0].f, f, f0 * 0.1) && near(p[0].db, -3.0103, tol) && near(s.v[0], 0.5, 0.01),
     "spectrum " + w + ": peak " + p[0].f.toFixed(2) + " Hz " + p[0].db.toFixed(3) + " dBV, DC " + s.v[0].toFixed(4));
}
// stats
{
  const fs_ = 1e6, x = new Float64Array(10000);
  for (let i = 0; i < x.length; i++) x[i] = 2 * Math.sin(2 * Math.PI * 12345 * i / fs_) + 1;
  const s = stats(x, fs_);
  ok(near(s.freq, 12345, 1) && near(s.rms, Math.sqrt(1 + 2), 0.01) && near(s.pp, 4, 0.01) && near(s.mean, 1, 0.01), "stats " + JSON.stringify(s));
  const sq = new Float64Array(5000).map((_, i) => (i % 100) < 30 ? 3 : 0), t = stats(sq, 1e5);
  ok(near(t.freq, 1000, 0.01), "pulse 30 % duty freq " + t.freq);
}
// parser
{
  const L = 4, env = { L, fs: 10, vars: { CH1: new Float64Array([1, 2, 3, 4]), CH2: null, t: new Float64Array([0, .1, .2, .3]), dt: .1, fs: 10, pi: Math.PI, e: Math.E } };
  const ev = s => veval(vparse(s), env), arr = x => Array.from(x).map(v => +v.toFixed(6));
  ok(JSON.stringify(arr(ev("CH1*2-1"))) === "[1,3,5,7]", "arith");
  ok(JSON.stringify(arr(ev("-ch1^2"))) === "[-1,-4,-9,-16]", "unary minus binds weaker than ^ (and names ignore case)");
  ok(ev("2^3^2") === 512, "^ is right-associative");
  ok(ev("1e3/4") === 250 && ev("1E-3*2") === 0.002, "exponent numbers");
  ok(near(ev("mean(CH1)"), 2.5, 1e-12) && near(ev("rms(CH1)"), Math.sqrt(7.5), 1e-12) && ev("pp(CH1)") === 3, "scalar functions");
  ok(JSON.stringify(arr(ev("diff(CH1)"))) === "[10,10,10,10]", "diff");
  ok(JSON.stringify(arr(ev("integ(CH1)"))) === "[0,0.15,0.4,0.75]", "integ");
  ok(JSON.stringify(arr(ev("avg(CH1, 3)"))) === "[1.5,2,3,3.5]", "avg");
  ok(JSON.stringify(arr(ev("max(CH1, 2.5)"))) === "[2.5,2.5,3,4]", "max");
  for (const [s, m] of [["CH2+1", "CH2 is off"], ["foo(1)", "unknown function foo"], ["sin(1,2)", "sin() takes 1 argument"], ["(1+2", "')' expected"], ["1+", "the expression ends too early"], ["x", "unknown name x"], ["1 2", "unexpected 2"], ["lpf(CH1, 0)", "lpf()'s fc must be above 0"], ["avg(CH1, CH1)", "avg()'s n must be a number"]]) {
    let got = ""; try { ev(s); } catch (e) { got = e.message; } ok(got === m, "error '" + s + "': " + got);
  }
  // lpf on a step: after one time constant 63 %
  const L2 = 1001, env2 = { L: L2, fs: 1000, vars: { CH1: new Float64Array(L2).fill(1).map((v, i) => i ? 1 : 0) } };
  const y = veval(vparse("lpf(CH1, 1/(2*pi*0.1))"), env2);
  ok(near(y[101], 1 - Math.exp(-1), 0.01), "lpf step after tau: " + y[101].toFixed(4));
}
// Arb editor
{
  const v = new Float64Array(ARB_N);
  for (let i = 0; i < ARB_N; i++) v[i] = Math.sin(2 * Math.PI * i / ARB_N);
  v[5] = 1.5; v[6] = -2; v[7] = NaN;
  const { b, clipped } = arbToBytes(v);
  ok(b.length === 8192 && clipped === 2, "arb bytes, " + clipped + " cut");
  const u = i => b[2 * i] | b[2 * i + 1] << 8;
  ok(u(0) === 2048 && u(1024) === 4095 && u(3072) === 1 && u(5) === 4095 && u(6) === 1 && u(7) === 2048, "arb codes " + [u(0), u(1024), u(3072), u(5), u(6), u(7)]);
  const back = arbFromBytes(b);
  ok(back[1024] === 1 && back[3072] === -1 && near(back[512], Math.SQRT1_2, 1 / 2047), "arb from bytes");
  const off = new Uint8Array(8 + 8192); off.set(b, 8);
  ok(arbFromBytes(off, 8)[1024] === 1, "arb from bytes at an offset");
  const r2 = arbResample([0, 1]);
  ok(r2.length === ARB_N && r2[0] === 0 && r2[2048] === 1 && near(r2[1024], 0.5, 1e-12) && near(r2[3072], 0.5, 1e-12), "resample up (periodic)");
  const big = new Float64Array(8192).map((x, i) => i % 2);
  const r3 = arbResample(big);
  ok(r3.every(x => x === 0.5), "resample down (averages)");
  const n = arbNormalize(Float64Array.from([2, 4, 3]));
  ok(n[0] === -1 && n[1] === 1 && n[2] === 0 && arbNormalize(Float64Array.from([1, 1])) === null, "normalize");
  ok(JSON.stringify(csvValues("t,v\n0,1.5\n1;-2e-1\n\n2 3 .5\nfoo")) === "[1.5,-0.2,0.5]", "csv values");
  const h = harmonics(Float64Array.from({ length: ARB_N }, (x, i) => 0.25 + Math.sin(2 * Math.PI * i / ARB_N) + 0.1 * Math.sin(6 * Math.PI * i / ARB_N)), 8);
  ok(near(h[0], 0.25, 1e-9) && near(harmonics(new Float64Array(ARB_N).fill(-0.5), 1)[0], -0.5, 1e-12) && near(h[1], 1, 1e-9) && near(h[3], 0.1, 1e-9) && h[2] < 1e-9, "harmonics " + Array.from(h.slice(0, 4), x => x.toFixed(3)));
}
// Logic tab
{
  // DSOL: runs 0x01 x3, 0x00 x200 (LEB128 two bytes), 0x81 x1
  const body = [1, 3, 0, 200 & 127 | 128, 200 >> 7, 0x81, 1], buf = new ArrayBuffer(32 + body.length), dv = new DataView(buf);
  new Uint8Array(buf).set([68, 83, 79, 76]); dv.setUint16(4, 1, true); dv.setUint16(6, 32, true); dv.setUint32(8, 204, true);
  dv.setUint32(12, 1e6, true); dv.setUint32(16, 3, true); dv.setUint32(20, 5, true); dv.setUint32(24, 3, true); new Uint8Array(buf).set(body, 32);
  const r = dsolParse(buf);
  ok(r.n === 204 && r.rate === 1e6 && r.trig === 3 && r.triggered && !r.highSpeed && r.partial && r.raw[2] === 1 && r.raw[3] === 0 && r.raw[203] === 0x81, "dsol parse");
  let thrown = ""; try { dsolParse(buf.slice(0, buf.byteLength - 1)); } catch (e) { thrown = e.message; } ok(/ended early|holds/.test(thrown), "dsol short: " + thrown);
  const ed = laEdges(r.raw);
  ok(ed[0].l0 === 1 && JSON.stringify(Array.from(ed[0].edges)) === "[3,203]" && JSON.stringify(Array.from(ed[7].edges)) === "[203]" && ed[1].edges.length === 0, "edges");
  ok(lowerBound(Uint32Array.from([3, 203]), 3) === 0 && lowerBound(Uint32Array.from([3, 203]), 4) === 1 && lowerBound(Uint32Array.from([3, 203]), 999) === 2, "lower bound");
  // UART on D2, 10 samples a bit: idle, 'A' (0x41), idle, then a bad stop bit
  const bits = [], frame = (v, stop) => { bits.push(0); for (let j = 0; j < 8; j++) bits.push(v >> j & 1); bits.push(stop); };
  for (let k = 0; k < 12; k++) bits.push(1);
  frame(0x41, 1); bits.push(1, 1); frame(0x5a, 0); for (let k = 0; k < 12; k++) bits.push(1);
  const u = new Uint8Array(bits.length * 10); bits.forEach((b, i) => u.fill(b << 2, i * 10, i * 10 + 10));
  const ua = laUart(u, 1e6, 2, 1e5);
  ok(ua.length === 2 && ua[0].text === "41" && ua[0].kind === "data" && ua[0].row === 2 && ua[1].text === "5A!" && ua[1].kind === "error", "uart " + ua.map(a => a.text));
  thrown = ""; try { laUart(u, 1e6, 2, 5e5); } catch (e) { thrown = e.message; } ok(/too slow/.test(thrown), "uart rate check");
  // I2C: SCL D3, SDA D4: START, address 0x50 write (ACK), 0xA5 (NAK), STOP
  const seq = [], st = (c, d) => seq.push(c << 3 | d << 4);
  st(1, 1); st(1, 1); st(1, 0); st(0, 0);
  const byte = (v, ack) => { for (let j = 7; j >= -1; j--) { const d = j >= 0 ? v >> j & 1 : (ack ? 0 : 1); st(0, d); st(1, d); st(1, d); st(0, d); } };
  byte(0x50 << 1, true); byte(0xa5, false); st(0, 0); st(1, 0); st(1, 1); st(1, 1);
  const ia = laI2c(Uint8Array.from(seq), 3, 4);
  ok(ia.map(a => a.text).join(" ") === "S @50 W A5! P" && ia[1].kind === "addr" && ia[2].kind === "error", "i2c " + ia.map(a => a.text).join(" "));
  // SPI mode 0: CLK D5, MOSI D6, MISO D1, CS D7: 0x9F out, 0x3C in
  const sp = [], sv = (k, o, i, cs) => sp.push(k << 5 | o << 6 | i << 1 | cs << 7);
  sv(0, 0, 0, 1); sv(0, 0, 0, 0);
  for (let j = 7; j >= 0; j--) { const o = 0x9f >> j & 1, i = 0x3c >> j & 1; sv(0, o, i, 0); sv(1, o, i, 0); }
  sv(0, 0, 0, 0); sv(0, 0, 0, 1);
  const sa = laSpi(Uint8Array.from(sp), 5, 6, 1, 7, 0);
  ok(sa.length === 2 && sa[0].text === "9F" && sa[0].row === 6 && sa[1].text === "3C" && sa[1].row === 1, "spi " + sa.map(a => a.text));
  // VCD and .sr
  const v = laVcd(Uint8Array.from([0, 1, 1, 3]), 1e6, "x");
  ok(/\$timescale 1 ns/.test(v) && /#0\n0!\n0"/.test(v) && /#1000\n1!\n/.test(v) && /#3000\n1"\n/.test(v) && /#4000\n$/.test(v), "vcd");
  ok(crc32(new TextEncoder().encode("123456789")) === 0xcbf43926, "crc32");
  const parts = laSr(Uint8Array.from([1, 2, 3]), 24e6), z = Buffer.concat(parts.map(p => Buffer.from(p)));
  ok(z.readUInt32LE(0) === 0x04034b50 && z.indexOf("samplerate=24 MHz") > 0 && z.indexOf("logic-1-1") > 0 && z.readUInt32LE(z.length - 22) === 0x06054b50 && z.readUInt16LE(z.length - 12) === 3, ".sr zip, " + z.length + " bytes");
}
// audio analyzer: a 1 V peak sine at 1 kHz (fs 100 kHz), with H3 at 10 %, with noise, 8-bit
{
  const fs_ = 100000, n = 65536, sine = (amp, f, ph) => Float64Array.from({ length: n }, (_, i) => amp * Math.sin(2 * Math.PI * f * i / fs_ + (ph || 0)));
  let r = audioAnalyze(sine(1, 1000.3), fs_);
  ok(near(r.fund, Math.SQRT1_2, 0.002) && near(r.f0, 1000.3, 0.05) && r.thd < 1e-4 && r.snr > 80, "audio sine (window floor above 80 dB): " + r.fund.toFixed(4) + " V rms, " + r.f0.toFixed(3) + " Hz, SNR " + r.snr.toFixed(0) + " dB");
  const h3 = sine(1, 1000.3), x3 = sine(0.1, 3000.9); for (let i = 0; i < n; i++) h3[i] += x3[i];
  r = audioAnalyze(h3, fs_);
  const hh = r.harm.find(q => q.h === 3);
  ok(near(r.thd, 0.1, 0.002) && near(hh.dbc, -20, 0.1), "audio THD " + (r.thd * 100).toFixed(2) + " %, H3 " + hh.dbc.toFixed(2) + " dBc");
  const nz = sine(1, 1000.3); let seed = 12345;
  const rnd = () => (seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648 - 0.5;
  for (let i = 0; i < n; i++) nz[i] += 0.02 * rnd() * Math.sqrt(12);     /* 20 mV rms */
  r = audioAnalyze(nz, fs_);
  ok(near(r.snr, 20 * Math.log10(Math.SQRT1_2 / 0.02), 0.5), "audio SNR " + r.snr.toFixed(2) + " dB (expected " + (20 * Math.log10(Math.SQRT1_2 / 0.02)).toFixed(2) + ")");
  const q8 = sine(127, 1000.3).map(Math.round);
  r = audioAnalyze(q8, fs_);
  ok(r.enob > 7.7 && r.enob < 8.3, "audio ENOB of an 8-bit sine " + r.enob.toFixed(2) + " bits");
  ok(!!audioAnalyze(new Float64Array(100), fs_).err, "audio refuses too few samples");
  const s4 = Float64Array.from({ length: 4000 }, (_, i) => Math.sin(2 * Math.PI * 1000 * i / 250000) + 0.05 * Math.sin(2 * Math.PI * 2000 * i / 250000));
  r = audioAnalyze(s4, 250000);
  ok(r.N === 4096 && near(r.fund, Math.SQRT1_2, 0.004) && near(r.f0, 1000, 0.5) && near(r.thd, 0.05, 0.002), "audio, 4000 samples zero-padded: " + r.fund.toFixed(4) + " V rms, " + r.f0.toFixed(2) + " Hz, THD " + (r.thd * 100).toFixed(2) + " %");
  ok(/periods/.test(audioAnalyze(s4.subarray(0, 1000), 250000).err || ""), "audio asks for more periods");
  const st = stereoAnalyze(sine(1, 1000.3), sine(0.5, 1000.3, Math.PI / 6), fs_, 1000.3);
  ok(near(st.diff, -6.02, 0.01) && near(st.phase, 30, 0.5) && near(st.corr, Math.cos(Math.PI / 6), 0.01), "stereo " + st.diff.toFixed(2) + " dB, " + st.phase.toFixed(2) + "°, corr " + st.corr.toFixed(3));
  const w = wavBytes([Int16Array.from([1, -2, 300]), Int16Array.from([-32768, 32767, 0])], 250000, "dsomod test"), d = Buffer.from(w);
  const di = d.indexOf("data");
  ok(d.toString("latin1", 0, 4) === "RIFF" && d.readUInt32LE(4) === d.length - 8 && d.toString("latin1", 8, 16) === "WAVEfmt " && d.readUInt16LE(22) === 2 &&
     d.readUInt32LE(24) === 250000 && d.readUInt32LE(28) === 1000000 && d.readUInt16LE(34) === 16 && d.indexOf("dsomod test") > 0 &&
     d.readUInt32LE(di + 4) === 12 && d.readInt16LE(di + 8) === 1 && d.readInt16LE(di + 10) === -32768 && d.readInt16LE(di + 16) === 300 && di + 8 + 12 === d.length, "wav, " + d.length + " bytes");
}
// SDR: a 100 kHz carrier at 1 MS/s, 0.1 s: AM (depth 0.5), FM (deviation 5 kHz), two side band tones
{
  const fs = 1e6, n = 100000, tt = i => i / fs, fc = 100000, fm = 1000;
  const am = Float64Array.from({ length: n }, (_, i) => (1 + 0.5 * Math.cos(2 * Math.PI * fm * tt(i))) * Math.cos(2 * Math.PI * fc * tt(i)));
  let r = sdrRun(am, fs, fc, 10000, "AM"), au = audioAnalyze(r.y, r.fs);
  ok(r.b.D === 50 && near(r.fs, 20000, 1e-9) && near(r.depth, 0.5, 0.005) && near(r.carrier, 1, 0.01) && near(au.f0, 1000, 0.5) && near(au.fund, 0.5 * Math.SQRT1_2, 0.005) && au.thd < 0.01,
     "sdr AM: D " + r.b.D + ", depth " + r.depth.toFixed(4) + ", carrier " + r.carrier.toFixed(4) + " V, tone " + au.f0.toFixed(2) + " Hz " + au.fund.toFixed(4) + " V rms, THD " + (au.thd * 100).toFixed(3) + " %");
  const fmx = Float64Array.from({ length: n }, (_, i) => 0.8 * Math.cos(2 * Math.PI * fc * tt(i) + 5 * Math.sin(2 * Math.PI * fm * tt(i))));
  r = sdrRun(fmx, fs, fc, 30000, "FM"); au = audioAnalyze(r.y, r.fs);
  ok(near(r.dev, 5000, 20) && Math.abs(r.offset) < 2 && near(r.carrier, 0.8, 0.01) && near(au.f0, 1000, 0.5) && au.thd < 0.01,
     "sdr FM: deviation " + r.dev.toFixed(1) + " Hz, offset " + r.offset.toFixed(2) + " Hz, carrier " + r.carrier.toFixed(3) + " V, tone " + au.f0.toFixed(2) + " Hz, THD " + (au.thd * 100).toFixed(3) + " %");
  r = sdrRun(fmx, fs, fc + 2000, 30000, "FM");
  ok(near(r.offset, -2000, 5), "sdr FM tuned 2 kHz high: offset " + r.offset.toFixed(1) + " Hz");
  /* as the emulator records it: 250 kS/s, 4000 samples, 8 bits (0.04 V steps) */
  const q8 = Float64Array.from({ length: 4000 }, (_, i) => Math.round(0.76 * Math.cos(2 * Math.PI * 50000 * i / 250000 + 5 * Math.sin(2 * Math.PI * 1000 * i / 250000)) / 0.04) * 0.04);
  r = sdrRun(q8, 250000, 52000, 30000, "FM");
  ok(r.tone && near(r.offset, -2000, 5) && near(r.dev, 5000, 25), "sdr FM of an 8-bit record (one tone): offset " + r.offset.toFixed(1) + " Hz, deviation " + r.dev.toFixed(1) + " Hz");
  const ssb = Float64Array.from({ length: n }, (_, i) => Math.cos(2 * Math.PI * (fc + 1500) * tt(i)) + 0.5 * Math.cos(2 * Math.PI * (fc - 700) * tt(i)));
  r = sdrRun(ssb, fs, fc, 3000, "USB"); au = audioAnalyze(r.y, r.fs);
  const usbF = au.f0, usbV = au.fund;
  r = sdrRun(ssb, fs, fc, 3000, "LSB"); const al = audioAnalyze(r.y, r.fs);
  ok(near(usbF, 1500, 0.5) && near(usbV, Math.SQRT1_2, 0.01) && near(al.f0, 700, 0.5) && near(al.fund, 0.5 * Math.SQRT1_2, 0.01) && al.thd < 0.01,
     "sdr USB " + usbF.toFixed(2) + " Hz " + usbV.toFixed(4) + " V rms, LSB " + al.f0.toFixed(2) + " Hz " + al.fund.toFixed(4) + " V rms, THD " + (al.thd * 100).toFixed(3) + " %");
  /* the other side band is rejected: the USB output with only the LSB tone */
  const lo = Float64Array.from({ length: n }, (_, i) => Math.cos(2 * Math.PI * (fc - 700) * tt(i)));
  r = sdrRun(lo, fs, fc, 3000, "USB");
  const rmsU = Math.sqrt(r.y.reduce((s, v) => s + v * v, 0) / r.y.length);
  ok(20 * Math.log10(rmsU / Math.SQRT1_2) < -60, "sdr USB rejects a tone 700 Hz below: " + (20 * Math.log10(rmsU / Math.SQRT1_2)).toFixed(1) + " dB");
  ok(!!sdrRun(am.subarray(0, 300), fs, fc, 1000, "AM").err && !!sdrRun(am, fs, 600000, 10000, "AM").err, "sdr refuses too few samples and a frequency above fs/2");
  const g = sdrGram(sdrRun(am, fs, fc + 3000, 10000, "AM").b, 64);
  let kmax = 0;
  for (let k = 0; k < g.N; k++) if (g.db[k] > g.db[kmax]) kmax = k;
  ok(g.rows === 64 && near((kmax - g.N / 2) * 20000 / g.N, -3000, 20000 / g.N), "sdr spectrogram: " + g.N + " bins, carrier at " + ((kmax - g.N / 2) * 20000 / g.N).toFixed(0) + " Hz");
  const rs = sdrResample(Float64Array.from({ length: 2000 }, (_, i) => Math.sin(2 * Math.PI * 1000 * i / 200000)), 200000, 48000);
  ok(rs.length === 480 && near(rs[12], Math.sin(2 * Math.PI * 1000 * 12 / 48000), 0.01), "sdr resample 200k -> 48k: " + rs.length + " samples");
}
// Analog TV: synthetic composite video (brightness only), BT.470 / SMPTE 170M timing
{
  const BARS = [1, 0.886, 0.701, 0.587, 0.413, 0.299, 0.114, 0];
  /* the picture: frame row r of R, x 0..1: bars in the top half (row 101 all white),
   * a ramp in the bottom half */
  const pic = (x, r, R) => r === 101 ? 1 : r < R / 2 ? BARS[Math.min(7, Math.floor(x * 8))] : x;
  /* volts: blank 0, sync tip -sync; t0 in lines from line 1's start; vsync: false = no
   * field sync (lines only) */
  function tvSynth(key, fs, dur, o) {
    o = o || {};
    const st = TV_STD[key], H = st.H, N = st.lines, sync = key === "PAL" ? 0.3 : 0.2857, white = sync * st.white;
    const slot = new Array(2 * N).fill("");              /* half-line slots of a frame */
    const put = (t0, k, c) => { for (let i = 0; i < c; i++) slot[Math.round(2 * t0) + i] = k; };
    for (let L = 0; L < N; L++) slot[2 * L] = "h";
    if (o.vsync !== false) {
      if (key === "PAL") { put(-2.5 + N, "e", 5); put(0, "b", 5); put(2.5, "e", 5); put(310, "e", 5); put(312.5, "b", 5); put(315, "e", 5); }
      else { put(0, "e", 6); put(3, "b", 6); put(6, "e", 6); put(262.5, "e", 6); put(265.5, "b", 6); put(268.5, "e", 6); }
    }
    const R = 2 * st.rows, rowOf = L => {               /* frame row of line L (1-based), or -1 */
      const [a, b] = st.line1, f1 = L >= a && L < a + st.rows, f2 = L >= b && L < b + st.rows;
      if (!f1 && !f2) return -1;
      const ph = f1 ? 0 : 1, i = L - st.line1[ph];
      return 2 * i + (ph === st.top ? 0 : 1);
    };
    const n = Math.round(dur * fs), x = new Float64Array(n), t0 = o.t0 || 0;
    let seed = 12345;
    const rnd = () => { seed = (seed * 1103515245 + 12345) % 2147483648; return seed / 2147483648 - 0.5; };
    let y = 0;
    const a = 1 - Math.exp(-2 * Math.PI * 6e6 / fs);    /* 6 MHz, one pole */
    for (let i = 0; i < n; i++) {
      const tl = (t0 + i / fs / H) % N, L = Math.floor(tl), u = (tl - L) * H;
      const s0 = slot[2 * L], s1 = slot[2 * L + 1];
      let v = 0;
      if (u < H / 2) {
        if (s0 === "h" && u < 4.7e-6 || s0 === "e" && u < 2.35e-6 || s0 === "b" && u < H / 2 - 4.7e-6) v = -sync;
      } else {
        const w = u - H / 2;
        if (s1 === "e" && w < 2.35e-6 || s1 === "b" && w < H / 2 - 4.7e-6) v = -sync;
      }
      if (v === 0 && s0 === "h" && u >= st.act0 && u < st.act0 + st.actW && (o.vsync === false || rowOf(L + 1) >= 0)) {
        const r = o.vsync === false ? L % 4 * 50 : rowOf(L + 1), Y = pic((u - st.act0) / st.actW, r, R);
        v = white * (st.setup + (1 - st.setup) * Y);
        if (o.burst !== false) v += 0.1 * white * Math.sin(2 * Math.PI * st.fsc * (i / fs));   /* colour on everything */
      } else if (v === 0 && o.burst !== false && u > 5.6e-6 && u < 7.9e-6 && s0 === "h") v = 0.15 * Math.sin(2 * Math.PI * st.fsc * (i / fs));
      y += a * (v - y);
      x[i] = y;
    }
    const g = o.gain || 1, off = o.off || 0, vdiv = o.vdiv || 0.2, ns = o.noise === undefined ? 0.01 : o.noise;
    for (let i = 0; i < n; i++) {                       /* the scope: 8 bits, 25 codes a division */
      const c = Math.max(-128, Math.min(127, Math.round((x[i] * g + off + ns * rnd() * 3.46) / vdiv * 25)));
      x[i] = c * vdiv / 25;
    }
    return x;
  }
  const bar = (r, row, k) => { const W = r.W, j = Math.floor((k + 0.5) / 8 * W); return r.rows[row].y[j]; };
  for (const [key, fs, dur, o] of [["PAL", 10e6, 0.062, { t0: 137.3 }], ["NTSC", 10e6, 0.052, { t0: 400.7 }],
                                   ["PAL", 20e6, 0.062, { t0: 450.2, gain: 0.5, off: -0.1, vdiv: 0.1 }], ["NTSC", 5e6, 0.052, { t0: 10, burst: false }]]) {
    const x = tvSynth(key, fs, dur, o), r = tvDecode(x, fs, {}), st = TV_STD[key];
    if (r.err) { ok(false, "tv " + key + ": " + r.err); continue; }
    const g = r.sync / (o.gain || 1), lv = BARS.map((_, k) => bar(r, 40, k)), errB = Math.max(...lv.map((v, k) => Math.abs(v - BARS[k])));
    const ramp = [0.25, 0.75].map(p => r.rows[2 * st.rows - 40].y[Math.floor(p * r.W)]);
    const mk = [bar(r, 101, 6), bar(r, 100, 6), bar(r, 102, 6)];
    ok(r.std === key && r.mode === "frame" && r.Hh === 2 * st.rows && r.lines === 2 * st.rows && Math.abs(r.H - st.H) < 0.05e-6 &&
       Math.abs(g - (key === "PAL" ? 0.3 : 0.2857)) < 0.02 && errB < 0.06 && Math.abs(ramp[0] - 0.25) < 0.05 && Math.abs(ramp[1] - 0.75) < 0.05 &&
       mk[0] > 0.9 && mk[1] < 0.3 && mk[2] < 0.3,
       "tv " + key + " " + fs / 1e6 + " MSa/s" + (o.gain ? " (half size, offset)" : "") + ": " + r.mode + " " + r.W + " x " + r.Hh + ", line " + (r.H * 1e6).toFixed(2) + " µs, sync " +
       (g * 1000).toFixed(0) + " mV, bars ±" + errB.toFixed(3) + ", ramp " + ramp.map(v => v.toFixed(3)) + ", row 101 " + mk.map(v => v.toFixed(2)));
  }
  { /* one field only, and the lines only */
    const x = tvSynth("PAL", 10e6, 0.03, { t0: 310 }), r = tvDecode(x, 10e6, {});
    ok(!r.err && r.mode === "field" && r.Hh === 288 && r.lines === 288, "tv one field: " + (r.err || r.mode + ", " + r.lines + " lines"));
    const y = tvSynth("PAL", 10e6, 0.0008, { vsync: false, t0: 0.5 }), q = tvDecode(y, 10e6, {});
    ok(!q.err && q.mode === "lines" && q.lines >= 11 && q.lines <= 12 && Math.abs(q.rows[0].y[Math.floor(q.W / 16)] - 1) < 0.06,
       "tv lines only: " + (q.err || q.mode + ", " + q.lines + " lines, first bar " + q.rows[0].y[Math.floor(q.W / 16)].toFixed(3)));
  }
  { /* the colour filter: a 4.43 MHz pattern on grey */
    const x = tvSynth("PAL", 25e6, 0.062, { t0: 50, noise: 0.003 }), a = tvDecode(x, 25e6, {}), b = tvDecode(x, 25e6, { chroma: false });
    const ripple = r => { const y = r.rows[2 * 288 - 40].y; let m = 0; for (let j = 300; j < 320; j++) m = Math.max(m, Math.abs(y[j] - y[j - 1])); return m; };
    ok(!a.err && !b.err && ripple(a) < 0.02 && ripple(b) > 0.05, "tv colour filter: pixel steps " + (a.err || ripple(a).toFixed(3)) + " with, " + (b.err || ripple(b).toFixed(3)) + " without");
  }
  { /* inverted, and refusals */
    const x = tvSynth("NTSC", 10e6, 0.052, { t0: 99 }).map(v => -v), r = tvDecode(x, 10e6, { invert: true });
    ok(!r.err && r.mode === "frame" && r.std === "NTSC", "tv inverted: " + (r.err || r.mode));
    ok(/at least 2 MSa\/s/.test(tvDecode(new Float64Array(10000), 1e6, {}).err || ""), "tv refuses 1 MSa/s");
    const s = new Float64Array(200000).map((_, i) => Math.sin(i / 50));
    ok(/no line sync/.test(tvDecode(s, 10e6, {}).err || ""), "tv refuses a sine: " + tvDecode(s, 10e6, {}).err);
  }
}
// plugins: processors in expressions, measures, decoders, refusals
{
  const e1 = plugRegister("demo", {
    processors: [{ name: "Clip", args: 2, fn: (x, fs, lim) => x.map(v => Math.max(-lim, Math.min(lim, v))) },
                 { name: "count", fn: x => x.length }, { name: "abs", fn: x => x }, { name: "bad name!", fn: x => x },
                 { name: "short", fn: x => [1, 2] }, { name: "boom", fn: () => { throw new Error("no"); } }],
    measures: [{ name: "Max", unit: "V", fn: x => Math.max(...x) }, { name: "NaN", fn: () => NaN }, { name: "nofn" }],
    decoders: [{ name: "Edges", fn: x => { const o = []; for (let i = 1; i < x.length; i++) if (x[i - 1] < 0 && x[i] >= 0) o.push({ a: i, text: "rise" }); o.push({ a: -5, b: 1e9, text: "all" }, { a: "x" }); return o; } },
               { name: "Throws", fn: () => { throw new Error("broken"); } }, { name: "NotList", fn: () => 5 }],
    card: { title: "Demo", html: "<p>hi</p>" },
  });
  ok(e1.length === 3 && /abs: the name is taken/.test(e1.join()) && /bad name/.test(e1.join()) && /measure nofn/.test(e1.join()),
     "plugin register: 3 refusals (" + e1.join("; ") + ")");
  ok(plugRegister("other", { processors: [{ name: "clip", fn: x => x }] }).length === 1, "plugin register: a taken processor name is refused");
  const L = 8, ch1 = Float64Array.from([-2, -1, 0, 1, 2, 1, 0, -1]), env = { L, fs: 1000, vars: { CH1: ch1, CH2: null, t: null, dt: 1e-3, fs: 1000 } };
  const y = veval(vparse("clip(CH1, 1) * 2"), env);
  ok(Array.from(y).join() === "-2,-2,0,2,2,2,0,-2" && ch1[0] === -2, "plugin processor in an expression: " + Array.from(y).join());
  ok(veval(vparse("count(CH1) + 1"), env) === 9, "plugin processor giving a number");
  let m1 = ""; try { vparse("clip(CH1)"); } catch (e) { m1 = e.message; }
  ok(/takes 2 arguments/.test(m1), "plugin processor argument count: " + m1);
  let m2 = ""; try { veval(vparse("short(CH1)"), env); } catch (e) { m2 = e.message; }
  let m3 = ""; try { veval(vparse("boom(CH1)"), env); } catch (e) { m3 = e.message; }
  ok(/must give a number or 8 values/.test(m2) && /boom\(\): no/.test(m3), "plugin processor errors: " + m2 + "; " + m3);
  ok(plugMeasure(PLUG.meas[0], ch1, 1000) === 2 && plugMeasure(PLUG.meas[1], ch1, 1000) === null, "plugin measures (a NaN gives none)");
  const d = plugDecode(PLUG.decs[0], ch1, 1000);
  ok(!d.err && d.anns.length === 2 && d.anns[0].a === 0 && d.anns[0].b === 7 && d.anns[1].a === 2 && d.anns[1].text === "rise",
     "plugin decoder: marks clamped and sorted " + JSON.stringify(d.anns));
  ok(/broken/.test(plugDecode(PLUG.decs[1], ch1, 1000).err) && /did not give a list/.test(plugDecode(PLUG.decs[2], ch1, 1000).err), "plugin decoder errors");
  ok(PLUG.cards.length === 1 && PLUG.cards[0].title === "Demo", "plugin card");
}
// measurement logger: statistics, CSV, plot decimation, ticks
{
  const L = logNew(["CH1 Frequency (Hz)", 'odd "name", here']);
  const base = 1e12;
  for (let i = 0; i < 1000; i++) logAdd(L, base + i * 1000, [1000 + (i % 10), i === 4 ? null : i % 2 ? NaN : 2.5]);
  const s0 = logStat(L, 0), s1 = logStat(L, 1);
  let m = 0, v = 0; for (let i = 0; i < 1000; i++) m += 1000 + (i % 10); m /= 1000; for (let i = 0; i < 1000; i++) v += (1000 + (i % 10) - m) ** 2; v = Math.sqrt(v / 999);
  ok(L.n === 1000 && s0.n === 1000 && s0.min === 1000 && s0.max === 1009 && near(s0.avg, 1004.5, 1e-9) && near(s0.sd, v, 1e-9) && s0.last === 1009,
     "logger stats " + JSON.stringify(s0));
  ok(s1.n === 499 && s1.min === 2.5 && s1.max === 2.5 && s1.sd === 0 && s1.last !== s1.last, "logger: no value (null, NaN) is not counted, last row has none");
  const big = logNew(["x"]); for (let i = 0; i < 5; i++) logAdd(big, i, [1e9 + i * 1e-3]);
  ok(near(logStat(big, 0).sd, Math.sqrt(2.5) * 1e-3, 1e-6), "logger std dev of small changes on a large value " + logStat(big, 0).sd);
  const csv = logCsv(L, base), lines = csv.split("\r\n");
  ok(lines[0] === 'time,seconds,CH1 Frequency (Hz),"odd ""name"", here"' && lines.length === 1002 && lines[1001] === "" &&
     /^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.000,0\.000,1000,2\.5$/.test(lines[1]) && /,5\.000,1005,$/.test(lines[6]) && /,1\.000,1001,$/.test(lines[2]) && /,4\.000,1004,$/.test(lines[5]),
     "logger CSV: " + lines[0] + " | " + lines[1] + " | " + lines[6]);
  const d = new Date(base), z = x => String(x).padStart(2, "0");
  ok(logTime(base + 7) === d.getFullYear() + "-" + z(d.getMonth() + 1) + "-" + z(d.getDate()) + " " + z(d.getHours()) + ":" + z(d.getMinutes()) + ":" + z(d.getSeconds()) + ".007",
     "logger time " + logTime(base + 7));
  ok(logCsv(logNew(["a"]), 0) === "time,seconds,a\r\n", "logger CSV without rows");
  // plot: few rows -> all of them; many -> at most 4 per pixel, keeping min and max; gaps break the line
  const all = logPlot(L, 0, base, base + 99000, 200, 3000);
  ok(all.length === 100 && all.every(p => p) && all[0][1] === 1000, "logger plot: 100 rows on 200 px, all kept (" + all.length + ")");
  const dec = logPlot(L, 0, base, base + 999000, 50, 3000), vals = dec.filter(p => p).map(p => p[1]);
  ok(dec.length <= 4 * 51 && Math.min(...vals) === 1000 && Math.max(...vals) === 1009 && dec.every((p, i) => !i || !p || !dec[i - 1] || p[0] >= dec[i - 1][0]),
     "logger plot: 1000 rows on 50 px -> " + dec.length + " points, min and max kept, in time order");
  const G = logNew(["g"]);
  [0, 1000, 2000, 30000, 31000, 32000].forEach(t => logAdd(G, t, [t / 1000]));
  logAdd(G, 33000, [null]); logAdd(G, 34000, [5]);
  const gp = logPlot(G, 0, 0, 40000, 400, 3000);
  ok(JSON.stringify(gp) === "[[0,0],[1000,1],[2000,2],null,[30000,30],[31000,31],[32000,32],null,[34000,5]]", "logger plot gaps " + JSON.stringify(gp));
  const win = logPlot(G, 0, 30500, 31500, 400, 3000);
  ok(win.length === 3 && win[0][0] === 30000 && win[2][0] === 32000, "logger plot window takes one row either side " + JSON.stringify(win));
  const tk = niceTicks(0.013, 0.0871, 5), tk2 = niceTicks(-3, 7, 5);
  ok(near(tk[0], 0.02, 1e-12) && near(tk[tk.length - 1], 0.08, 1e-12) && tk.length === 4 && JSON.stringify(tk2) === "[-2,0,2,4,6]",
     "nice ticks " + JSON.stringify(tk.map(x => +x.toFixed(6))) + " " + JSON.stringify(tk2));
}
// Logic tab live view: rate and dead time from the cycles
{
  const h = [{ cycle: 500, stream: 100, scope: 250, net: 150, browser: 80, wait: 20 }, { cycle: 300, stream: 100, scope: 150, net: 100, browser: 40, wait: 10 }];
  const st = laLiveStats(h);
  ok(st.rate === 2.5 && st.cycle === 400 && st.stream === 100 && st.dead === 300 && st.scope === 100 && st.net === 125 && st.browser === 75 &&
     near(st.scope + st.net + st.browser, st.dead, 1e-9), "live stats " + JSON.stringify(st));
  const o = laLiveStats([{ cycle: 300, win: 40, stream: NaN, scope: 120, net: 100, browser: 70, wait: 10 }]);
  ok(o.stream === 40 && o.dead === 260 && laLiveStats([]) === null, "live stats without X-LA-Stream-Ms: the window counts as sampled");
  const q = laLiveStats([{ cycle: 300, win: 100, stream: 52, scope: 150, net: 100, browser: 40, wait: 10 }]);
  ok(q.stream === 100 && q.dead === 200, "live stats: a stream shorter than the window (emulator) counts as the window");
}
// decoders from the protocols' specifications: CAN, LIN, DMX512, 1-Wire, I2S/TDM, Manchester, PWM
{
  /* a capture from runs [[level, samples], ...] on channel ch (the other channels 0) */
  const render = (runs, ch) => { const n = Math.round(runs.reduce((a, r) => a + r[1], 0)), raw = new Uint8Array(n + 2); let t = 0;
    for (const [lv, d] of runs) { const a = Math.round(t), b = Math.round(t + d); if (lv) for (let i = a; i < b; i++) raw[i] |= 1 << ch; t += d; }
    raw[n] = raw[n + 1] = raw[n - 1]; return raw; };
  const bitsOf = (v, w) => Array.from({ length: w }, (_, k) => v / 2 ** (w - 1 - k) & 1);
  const ascii = "123456789".split("").map(c => c.charCodeAt(0));
  ok(canCrc(ascii.flatMap(c => bitsOf(c, 8))) === 0x059e, "CRC-15/CAN check value 059E");
  ok(owCrc(ascii) === 0xa1 && owCrc([0x02, 0x1c, 0xb8, 0x01, 0, 0, 0]) === 0xa2, "CRC-8/MAXIM check value A1, AN27's ROM code CRC A2");
  ok([0x00, 0x01, 0x02, 0x03, 0x3c, 0x3d].map(linPid).join() === [0x80, 0xc1, 0x42, 0x03, 0x3c, 0x7d].join() && linSum([0x4a, 0x55, 0x93, 0xe5]) === 0xe6,
     "LIN protected IDs and the enhanced checksum example");
  // CAN
  let lastStuffAfterCrc = false;
  const canBits = (id, ext, rtr, data, opt) => {
    opt = opt || {};
    let b = [0];
    if (!ext) b.push(...bitsOf(id, 11), rtr, 0, 0); else b.push(...bitsOf(Math.floor(id / 262144), 11), 1, 1, ...bitsOf(id % 262144, 18), rtr, 0, 0);
    b.push(...bitsOf(data.length, 4)); if (!rtr) for (const x of data) b.push(...bitsOf(x, 8));
    b.push(...bitsOf(opt.crc === undefined ? canCrc(b) : opt.crc, 15));
    const st = []; let prev = -1, run = 0;
    b.forEach(x => { st.push(x); run = x === prev ? run + 1 : 1; prev = x; if (run === 5) { st.push(1 - x); prev = 1 - x; run = 1; } });
    lastStuffAfterCrc = st[st.length - 1] !== b[b.length - 1] || st.length > b.length && run === 1 && b.slice(-5).every(y => y === b[b.length - 1]);
    if (opt.noStuff) { const i = st.findIndex((x, k) => k >= 5 && st.slice(k - 5, k).every(y => y === st[k - 5]) && x !== st[k - 5]); st.splice(i, 1, st[i - 1]); }
    return st.concat([1, opt.nak ? 1 : 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1]);
  };
  const canRaw = (frames, bit) => render([[1, 12 * bit], ...frames.flatMap(f => f.map(x => [x, bit])), [1, 12 * bit]], 0);
  const txt = a => a.map(x => x.text).join(" ");
  const f1 = canBits(0x123, 0, 0, [0x11, 0x22, 0x33, 0x44]), d1 = laCan(canRaw([f1], 8), 4e6, 0, 500000);
  const crc1 = canCrc([0, ...bitsOf(0x123, 11), 0, 0, 0, ...bitsOf(4, 4), ...[0x11, 0x22, 0x33, 0x44].flatMap(x => bitsOf(x, 8))]);
  ok(txt(d1) === "SOF ID 123 DLC 4 11 22 33 44 CRC " + crc1.toString(16).toUpperCase().padStart(4, "0") + " ACK EOF" && d1.every(x => x.kind !== "error"),
     "CAN 11-bit frame: " + txt(d1));
  const f2 = canBits(0x000, 0, 0, [0x00, 0xff, 0x00]), d2 = laCan(canRaw([f2], 8), 4e6, 0, 500000);
  ok(/^SOF ID 000 DLC 3 00 FF 00 CRC \w{4} ACK EOF$/.test(txt(d2)) && !d2.some(x => x.kind === "error") && f2.length > 15 + 34 + 13, "CAN with stuff bits: " + txt(d2));
  const f3 = canBits(0x12345678, 1, 0, [0xde, 0xad]), f4 = canBits(0x7ff, 0, 1, [0, 0]), d3 = laCan(canRaw([f3, f4], 10), 5e6, 0, 500000);
  ok(/^SOF ID 12345678 EXT DLC 2 DE AD CRC \w{4} ACK EOF SOF ID 7FF RTR DLC 2 CRC \w{4} ACK EOF$/.test(txt(d3)) && !d3.some(x => x.kind === "error"),
     "CAN 29-bit frame, then a remote frame: " + txt(d3));
  const d4 = laCan(canRaw([canBits(0x55, 0, 0, [1], { crc: 0x1234 }), canBits(0x56, 0, 0, [2], { nak: 1 })], 8), 4e6, 0, 500000);
  ok(d4.filter(x => x.kind === "error").map(x => x.text.split(" ")[0]).join() === "CRC,NAK", "CAN: a wrong CRC and a NAK are errors: " + txt(d4));
  const d5 = laCan(canRaw([f1], 8 * 1.02), 4e6, 0, 500000), d6 = laCan(canRaw([f1], 8 * 0.98), 4e6, 0, 500000);
  ok(txt(d5) === txt(d1) && txt(d6) === txt(d1), "CAN: a sender 2 % slow or fast still decodes (resynchronisation)");
  const d7 = laCan(canRaw([canBits(0x000, 0, 0, [0x00], { noStuff: 1 })], 8), 4e6, 0, 500000);
  ok(d7.some(x => x.text === "stuff error"), "CAN: six equal bits are a stuff error: " + txt(d7));
  let fx = null;
  for (let id = 0; id < 2048 && !fx; id++) { const f = canBits(id, 0, 0, [id & 255]); if (lastStuffAfterCrc) fx = [id, f]; }
  const d8 = fx && laCan(canRaw([fx[1]], 8), 4e6, 0, 500000);
  ok(fx && !d8.some(x => x.kind === "error") && /ACK EOF$/.test(txt(d8)), "CAN: a stuff bit right after the CRC (ID " + (fx && fx[0].toString(16)) + "): " + (d8 && txt(d8)));
  let thr = ""; try { laCan(new Uint8Array(100), 1e6, 0, 500000); } catch (e) { thr = e.message; }
  ok(/too slow/.test(thr), "CAN: too few samples a bit refused");
  // LIN, 19200 baud at 1 MHz
  const lb = 1e6 / 19200, byteRuns = (v, stops, gap) => [[0, lb], ...bitsOf(v, 8).reverse().map(x => [x, lb]), [1, lb * stops + (gap || 0)]];
  const linFrame = (id, data, sum) => [[1, 20 * lb], [0, 13 * lb], [1, lb], ...byteRuns(0x55, 1), ...byteRuns(linPid(id), 1, 2 * lb),
    ...data.flatMap(x => byteRuns(x, 1)), ...(sum === null ? [] : byteRuns(sum, 1)), [1, 20 * lb]];
  const lr = render([...linFrame(0x0a, [0x55, 0x93, 0xe5], linSum([linPid(0x0a), 0x55, 0x93, 0xe5])), ...linFrame(0x3c, [1, 2], linSum([1, 2])),
                     ...linFrame(0x10, [7], 0x00), ...linFrame(0x11, [], null)], 0), ld = laLin(lr, 1e6, 0, 19200);
  ok(txt(ld) === "BREAK SYNC ID 0A 55 93 E5 CHK " + hex2(linSum([0xca, 0x55, 0x93, 0xe5])) + " BREAK SYNC ID 3C 01 02 CHK " + hex2(linSum([1, 2])) +
     " classic BREAK SYNC ID 10 07 CHK 00! BREAK SYNC ID 11", "LIN: enhanced, classic, wrong checksum, header only: " + txt(ld));
  // DMX512 at 2 MHz: break 100 µs, mark after break 12 µs, start code 0, three slots
  const dr = render([[1, 200], [0, 200], [1, 24], ...[0, 255, 128, 0].flatMap(v => byteRuns(v, 2).map(([l, d]) => [l, d / lb * 8])), [1, 100]], 0);
  ok(txt(laDmx(dr, 2e6, 0)) === "BREAK SC 00 1: 255 2: 128 3: 0", "DMX512: " + txt(laDmx(dr, 2e6, 0)));
  // 1-Wire at 1 MHz: reset, presence, Read ROM, the ROM code of Maxim's AN27
  const owBit = b => b ? [[0, 6], [1, 64]] : [[0, 60], [1, 10]];
  const owByte = v => bitsOf(v, 8).reverse().flatMap(owBit);
  const or = render([[1, 100], [0, 500], [1, 30], [0, 120], [1, 350], ...[0x33, 0x02, 0x1c, 0xb8, 0x01, 0, 0, 0, 0xa2].flatMap(owByte), [1, 100],
                     [0, 500], [1, 30], [0, 120], [1, 350], ...[0x55, 0x02, 0x1c, 0xb8, 0x01, 0, 0, 0, 0xa3].flatMap(owByte), [1, 100]], 0);
  const od = laOneWire(or, 1e6, 0, false);
  ok(txt(od) === "RESET PRESENCE 33 Read ROM family 02 1C B8 01 00 00 00 ROM CRC A2 RESET PRESENCE 55 Match ROM family 02 1C B8 01 00 00 00 ROM CRC A3!" &&
     od[od.length - 1].kind === "error", "1-Wire: " + txt(od));
  // I2S, left justified, TDM: 8 samples a bit clock, 16-bit values
  const words = [[1000, -1000], [32767, -32768], [-1, 0x1234]];
  const i2sRaw = (fmt) => {
    const D = [], CH = [];
    const list = fmt.startsWith("tdm") ? [[0, 0, 0, 0], [5, -5, 300, -300], [1, 2, 3, 4]] : [[0, 0], ...words];
    list.forEach((fr, f) => fr.forEach((x, c) => { D.push(...bitsOf(x & 0xffff, 16)); CH.push(...Array(16).fill(c)); }));
    const N = D.length, raw = new Uint8Array(8 * (N + 2));
    for (let c = 0; c < N + 1; c++) {
      let sd, ws;
      if (fmt === "i2s") { sd = c ? D[c - 1] : 0; ws = CH[Math.min(c, N - 1)]; }
      else if (fmt === "lj") { sd = D[c] || 0; ws = 1 - CH[Math.min(c, N - 1)]; }
      else { const d = fmt === "tdm" ? 1 : 0; sd = c >= d ? D[c - d] || 0 : 0; ws = c % 64 === 0 ? 1 : 0; }   /* frame sync: one clock */
      for (let k = 0; k < 8; k++) raw[8 * c + k] = (k >= 4 ? 1 : 0) | ws << 1 | sd << 2;
    }
    return raw;
  };
  const vals = a => a.map(x => x.text).join(" ");
  ok(vals(laI2s(i2sRaw("i2s"), 0, 1, 2, "i2s", 16)) === "R 0 L 1000 R -1000 L 32767 R -32768 L -1 R 4660", "I2S: " + vals(laI2s(i2sRaw("i2s"), 0, 1, 2, "i2s", 16)));
  ok(vals(laI2s(i2sRaw("lj"), 0, 1, 2, "lj", 16)).endsWith("L 1000 R -1000 L 32767 R -32768 L -1 R 4660"), "left justified: " + vals(laI2s(i2sRaw("lj"), 0, 1, 2, "lj", 16)));
  ok(vals(laI2s(i2sRaw("tdm"), 0, 1, 2, "tdm", 16, 16, 4)) === "S0 5 S1 -5 S2 300 S3 -300 S0 1 S1 2 S2 3 S3 4", "TDM 4 slots: " + vals(laI2s(i2sRaw("tdm"), 0, 1, 2, "tdm", 16, 16, 4)));
  ok(vals(laI2s(i2sRaw("tdm0"), 0, 1, 2, "tdm0", 16, 16, 4)) === "S0 5 S1 -5 S2 300 S3 -300 S0 1 S1 2 S2 3 S3 4", "TDM without the delay (the first frame has no sync before it): " + vals(laI2s(i2sRaw("tdm0"), 0, 1, 2, "tdm0", 16, 16, 4)));
  // Manchester at 100 kbit/s, 1 MHz: two groups, IEEE MSB first / G. E. Thomas LSB first
  const man = (bytes, ieee, lsb) => bytes.flatMap(v => (lsb ? bitsOf(v, 8).reverse() : bitsOf(v, 8)).flatMap(b => (b ^ !ieee) ? [[0, 5], [1, 5]] : [[1, 5], [0, 5]]));
  const mr = render([[0, 50], ...man([0xa5, 0x3c], 1, 0), [0, 60], ...man([0xff], 1, 0), [0, 60]], 0);
  ok(txt(laManchester(mr, 1e6, 0, 100000, true, false)) === "A5 3C FF", "Manchester IEEE: " + txt(laManchester(mr, 1e6, 0, 100000, true, false)));
  const mt = render([[1, 50], ...man([0xa5, 0x3c, 0x81], 0, 1), [1, 60]], 0);
  ok(txt(laManchester(mt, 1e6, 0, 100000, false, true)) === "A5 3C 81", "Manchester G. E. Thomas, LSB first: " + txt(laManchester(mt, 1e6, 0, 100000, false, true)));
  const mb = render([[0, 50], ...man([0xa5], 1, 0), [0, 10], ...man([0x3c], 1, 0), [0, 40]], 0), mbd = laManchester(mb, 1e6, 0, 100000, true, false);
  ok(txt(mbd) === "A5 no mid-bit edge 3C" && mbd[1].kind === "error", "Manchester: a bit without its mid-bit edge is an error, the next byte reads: " + txt(mbd));
  // PWM: 1 kHz, 25 % at 1 MHz
  const pw = laPwm(render([[0, 100], ...Array(5).fill([[1, 250], [0, 750]]).flat(), [1, 10]], 0), 1e6, 0);
  ok(pw.length === 5 && pw.every(x => Math.abs(x.v - 25) < 1e-9 && Math.abs(x.f - 1000) < 1e-6) && pw[0].text === "25.0 % 1 kHz", "PWM: " + txt(pw));
}
{ // the spectrum analyzer's trace file (spec_io.c, "DSPT"): trace 1 and the upper limit, 4 points, 1..5 MHz
  const mk = (unit, rows, flags) => {
    const n = rows[0].length, b = new ArrayBuffer(64 + 4 * n * rows.length), d = new DataView(b);
    "DSPT".split("").forEach((c, i) => d.setUint8(i, c.charCodeAt(0)));
    d.setUint32(4, 1, true); d.setUint32(8, n, true); d.setUint32(12, flags, true);
    d.setFloat64(16, 1e6, true); d.setFloat64(24, 5e6, true); d.setFloat64(32, 150e6, true);
    d.setFloat32(40, unit < 5 ? 10 : 0.5, true); d.setFloat32(44, 10, true); d.setInt32(48, unit, true); d.setUint32(56, 1700000000, true);
    rows.forEach((r, k) => r.forEach((v, i) => d.setFloat32(64 + 4 * (k * n + i), v, true)));
    return b;
  };
  const r = dsptParse(mk(0, [[10, -40, NaN, -90], [0, 0, 0, 0]], 1 | 1 << 5));
  ok(Object.keys(r.rows).join() === "t1,hi" && r.n === 4 && r.lo === 1e6 && r.hi === 5e6 && r.fmax === 150e6 && r.t === 1700000000, "spectrum trace: header and rows " + Object.keys(r.rows));
  ok(r.f(0) === 1.5e6 && r.f(3) === 4.5e6, "spectrum trace: a point is the middle of its slice, " + r.f(0));
  ok(r.y(10) === 0 && r.y(-40) === 0.5 && r.y(-90) === 1, "spectrum trace: 10 divisions down from the reference");
  ok(dsptCsv(r).split("\r\n").slice(0, 4).join("|") === "frequency_hz,trace1_dBm,upper_limit_dBm|1500000.000,10.000,0.000|2500000.000,-40.000,0.000|3500000.000,,0.000", "spectrum CSV: " + dsptCsv(r).split("\r\n").slice(0, 4).join("|"));
  const v = dsptParse(mk(5, [[0.5, 0.25, 0.00274967, 0]], 1));
  ok(!v.log && v.y(0.5) === 0 && v.y(0.25) === 0.5 && v.y(0) === 1 && /,0\.00274967\r\n/.test(dsptCsv(v)), "spectrum trace in volts: 0 to the reference, small levels keep their digits");
  let bad = 0; for (const b of [new ArrayBuffer(10), mk(0, [[1, 2]], 3)]) try { dsptParse(b); } catch (e) { bad++; }
  ok(bad === 2, "spectrum trace: a short file is refused");
}
{ // the receiver's Gapless with parts left out: the page tells them from the rest (dFiller). Made-up speech: hums with formants, and breath
  const i = src.indexOf("function dFiller("), dFiller = require("vm").runInThisContext("(" + src.slice(i, src.indexOf("\n}\n", i) + 2) + ")");
  let seed = 7; const rnd = () => (seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648;
  const R = 31250, n = 3 * R, x = new Float64Array(n), ph = new Float64Array(40);
  for (let t = 0; t < n; t++) {
    const f0 = 130 + 30 * Math.sin(t / R * 5), f1 = 600 + 250 * Math.sin(t / R * 7), f2 = 1500 + 500 * Math.sin(t / R * 4);
    let v = 0; for (let k = 1; k < 40; k++) { const f = k * f0; ph[k] += f / R; v += Math.sin(2 * Math.PI * ph[k]) / (1 + ((f - f1) / 150) ** 2) + .5 * Math.sin(2 * Math.PI * ph[k]) / (1 + ((f - f2) / 200) ** 2); }
    x[t] = .15 * v * (.6 + .4 * Math.sin(t / R * 9)) + .002 * (rnd() - .5);
  }
  for (const [share, run, out, least, more] of [[74, 23, 8, 18, 5], [56, 23, 18, 12, 5]]) {
    const m = new Uint8Array(n), y = new Float64Array(n);
    for (let t = 0; t < n;) { for (let k = 0; k < run && t < n; k++, t++) { m[t] = 1; y[t] = x[t]; } const g = out - 3 + Math.floor(7 * rnd()); for (let k = 0; k < g && t < n; k++, t++) y[t] = 0; }
    const f = dFiller(true), o = []; for (let at = 0; at < n; at += 9000) o.push(...f.push(y.slice(at, at + 9000), m.slice(at, at + 9000)));
    let s = 0, e = 0, l = 0, last = 0, keep = 0;
    for (let t = 0; t < o.length; t++) {
      if (m[t]) { last = t; if (t > 2000) keep = Math.max(keep, Math.abs(o[t] - x[t])); }
      if (t < 2000 || t > o.length - 2000) continue;
      let b = t; while (!m[b]) b++;
      const li = b === last ? x[t] : x[last] + (x[b] - x[last]) * (t - last) / (b - last); s += x[t] ** 2; e += (o[t] - x[t]) ** 2; l += (li - x[t]) ** 2;
    }
    const q = 10 * Math.log10(s / e), ql = 10 * Math.log10(s / l);
    ok(o.length > n - 2048 && q > least && q > ql + more && keep < .03, "radio, " + share + " % of the sound received: filled in " + q.toFixed(1) + " dB clean, by straight lines " + ql.toFixed(1) + "; the received part stays (" + keep.toFixed(3) + ")");
  }
}
console.log(fails ? fails + " FAILED" : "all passed");
process.exit(fails ? 1 : 0);
