# Example plugins

Plugins for dsomod's experimental feature `PLUGINS`. How plugins work, what each part
gets and the limits: [docs/PLUGINS.md](../../docs/PLUGINS.md).

| Plugin | Parts | What it does |
|---|---|---|
| [hello](hello) | menu, event, scpi, web | Utility → Hello (page 4) says how many events it has seen; `event` logs every event to `/tmp/dsomod-plugin/hello.events`; `:PLUGin:HELLO:GREET? NAME`, `:PLUG:HELLO:EVENTS?`, `:PLUG:HELLO:LAST?`; a card on the web page's Info tab that asks them |
| [pulse](pulse) | measure, web | the first channel's Vpp, pulse count, width, period, frequency and duty in Measure → Plugin Meas (busybox awk); on the web page the same as measures, a decoder that marks each pulse, and `median(x, n)` for the virtual channels |

Pack them as `.tar` files and check them on a PC:

```sh
cd ../custom_fw
make plugins          # out/plugins/hello.tar, out/plugins/pulse.tar
make test-plugins     # manifests, sh -n, node --check, pulse's measure and web.js on a known pulse train
```

Then install one: copy the `.tar` to a USB stick's top folder and use dsomod menu →
Tools → Plugins → Install from USB; or the web page's Info → Plugins; or
`dsomod plugin install hello.tar --enable` on the scope. The feature `PLUGINS` must be
on (Tools → Experimental).

The scripts are for the scope's busybox `sh` and `awk`: no bash. Keep the executable bit
of `event`, `scpi`, `measure` and `bin/*` in git (`git update-index --chmod=+x`).
