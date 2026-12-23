# The web page's decoder for DAB+ sound

`aac.wasm.gz` is [FAAD2](https://github.com/knik0/faad2) 2.11.2, compiled to WebAssembly. The scope's web server hands it to the page (`/aac.wasm`), and the page turns the AAC packets of a DAB+ station into sound ([docs/DAB.md](../../../../docs/DAB.md#the-sound)). Nothing of it runs on the scope.

| File | What it is |
|---|---|
| `faad2-2.11.2.tar.gz` | FAAD2's source, unchanged. SHA-256 `3fcbd305e4abd34768c62050e18ca0986f7d9c5eca343fb98275418013065c0e` |
| `COPYING` | its licence |
| `aacweb.c` | the few functions the page calls: start, a packet in, samples out |
| `libc.c`, `inc/` | the little of a C library that FAAD2 needs; the mathematics comes from the browser |
| `build.sh` | makes `aac.wasm.gz` (podman, clang) |
| `aac.wasm.gz` | the result |

## Licence

FAAD2 is GPL-2.0-or-later. Its authors ask that this stands with every copy, and it does here and on the page's DAB tab:

> Code from FAAD2 is copyright (c) Nero AG, www.nero.com

`aacweb.c`, `libc.c` and `inc/` were written for this project and have its licence, GPL-2.0-or-later. In some countries patents on AAC may apply to who distributes or uses a decoder.
