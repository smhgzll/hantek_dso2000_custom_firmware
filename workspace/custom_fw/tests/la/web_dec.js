/* web_dec.js - runs the web page's logic analyzer decoders (the code between
 * "ana:pure begin" and "ana:pure end" in web_index.html) on test vectors, for
 * tests/la/check_vectors.py.
 *
 *   node tests/la/web_dec.js src/dsomod/web_index.html VECDIR
 *
 * Prints one JSON object: vector name -> the decoder's annotations
 * ({ s, e, kind, text, v, ch }), or { error } when it refused the capture.
 * Vectors without a decoder in the page are left out.
 */
const fs = require("fs"), path = require("path");
const src = fs.readFileSync(process.argv[2], "utf8");
const a = src.indexOf("/* ana:pure begin"), b = src.indexOf("/* ana:pure end */");
if (a < 0 || b < 0) throw new Error("markers");
require("vm").runInThisContext(src.slice(a, b));
const dir = process.argv[3];
const run = (dec, raw, rate) => {
  const f = dec.split(":"), p = f.slice(1).map(x => (x === "-" ? -1 : Number(x)));
  switch (f[0]) {
    case "uart": return laUart(raw, rate, p[0], p[1]);
    case "i2c": return laI2c(raw, p[0], p[1]);
    case "spi": return laSpi(raw, p[0], p[1], -1, p[2], p[3]);
    case "can": return laCan(raw, rate, p[0], p[1], 0.75);
    case "lin": return laLin(raw, rate, p[0], p[1]);
    case "dmx": return laDmx(raw, rate, p[0]);
    case "1wire": return laOneWire(raw, rate, p[0], false);
    case "i2s": return laI2s(raw, p[0], p[1], p[2], f[5], p[3]);
    case "tdm": return laI2s(raw, p[0], p[1], p[2], "tdm", p[3], p[3], p[4]);
    case "manchester": return laManchester(raw, rate, p[0], p[1], f[3] === "ieee", false);
    case "pwm": return laPwm(raw, rate, p[0]);
  }
  return null;
};
const out = {};
for (const name of JSON.parse(fs.readFileSync(path.join(dir, "index.json"), "utf8"))) {
  const m = JSON.parse(fs.readFileSync(path.join(dir, name + ".json"), "utf8"));
  const raw = new Uint8Array(fs.readFileSync(path.join(dir, m.file)));
  try {
    const r = run(m.decoder, raw, m.rate);
    if (r) out[name] = r.map(x => ({ s: x.s, e: x.e, kind: x.kind, text: x.text, v: x.v, ch: x.ch }));
  } catch (e) {
    out[name] = { error: String(e.message || e) };
  }
}
process.stdout.write(JSON.stringify(out) + "\n");
