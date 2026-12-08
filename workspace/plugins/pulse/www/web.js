/* pulse: the web page's parts (docs/PLUGINS.md#the-web-page)
 *   Analyzer > Plugins: measures of the samples in view and a pulse decoder
 *   virtual channels: median(x, n), a running median of n samples */
(function () {
  /* the levels of a pulse train: the middle of min and max, 10 % hysteresis */
  function levels(x) {
    let lo = Infinity, hi = -Infinity;
    for (const v of x) { if (v < lo) lo = v; if (v > hi) hi = v; }
    return { lo, hi, mid: (lo + hi) / 2, hy: (hi - lo) / 10 };
  }
  /* -> [[rise, fall], ...] in samples; fall is -1 for a pulse that is still high */
  function pulses(x) {
    const L = levels(x), out = [];
    if (!(L.hi - L.lo > 1e-3)) return out;
    let st = x[0] > L.mid, rise = -1;
    for (let i = 1; i < x.length; i++) {
      if (!st && x[i] > L.mid + L.hy) { st = true; rise = i; }
      else if (st && x[i] < L.mid - L.hy) { st = false; if (rise >= 0) out.push([rise, i]); rise = -1; }
    }
    if (st && rise >= 0) out.push([rise, -1]);
    return out;
  }
  function widths(x) { return pulses(x).filter(p => p[1] >= 0).map(p => p[1] - p[0]); }
  function mean(a) { return a.length ? a.reduce((s, v) => s + v, 0) / a.length : NaN; }
  function period(x) {
    const r = pulses(x).map(p => p[0]);
    return r.length > 1 ? (r[r.length - 1] - r[0]) / (r.length - 1) : NaN;
  }

  dsomod.register({
    measures: [
      { name: "Pulses", fn: x => pulses(x).length },
      { name: "Pulse width", unit: "s", fn: (x, fs) => mean(widths(x)) / fs },
      { name: "Duty", unit: "%", fn: x => 100 * mean(widths(x)) / period(x) },
      { name: "Pulse freq", unit: "Hz", fn: (x, fs) => fs / period(x) },
    ],
    decoders: [{
      name: "Pulses",
      fn(x, fs) {
        const fmt = s => s >= 1e-3 ? (s * 1e3).toPrecision(3) + " ms" : s >= 1e-6 ? (s * 1e6).toPrecision(3) + " us" : (s * 1e9).toPrecision(3) + " ns";
        return pulses(x).map((p, i) => ({ a: p[0], b: p[1] < 0 ? x.length - 1 : p[1], text: "#" + (i + 1) + (p[1] < 0 ? " (open)" : " " + fmt((p[1] - p[0]) / fs)) }));
      },
    }],
    processors: [{
      name: "median", args: 2,                   /* median(CH1, 5) */
      fn(x, fs, n) {
        const k = Math.max(1, Math.min(101, Math.round(n) | 0)), h = k >> 1, y = new Float64Array(x.length), w = [];
        for (let i = 0; i < x.length; i++) {
          w.length = 0;
          for (let j = Math.max(0, i - h); j <= Math.min(x.length - 1, i + h); j++) w.push(x[j]);
          w.sort((a, b) => a - b);
          y[i] = w[w.length >> 1];
        }
        return y;
      },
    }],
  });
})();
