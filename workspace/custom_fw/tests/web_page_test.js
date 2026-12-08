/* Unit tests of the web page's pure functions: the DSOW parser, FFT, spectrum,
 * peaks, statistics, the virtual channel expressions and the Arb editor's helpers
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
console.log(fails ? fails + " FAILED" : "all passed");
process.exit(fails ? 1 : 0);
