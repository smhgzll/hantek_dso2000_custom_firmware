# dsomod custom firmware for Hantek DSO2C10/2C15/2D10/2D15 (dso3kb)
#
#   make            build dsomod + all three UPKs into out/
#   make dsomod     only the on-device tool (static armv5te)
#   make net-modules  stage network kernel modules + firmware for 70-network
#   make upk        dso3kb_dsomod_<ver>.upk   (official base + mods)
#   make adapters   dso3kb_dsomod_adapters.upk (more WiFi and Ethernet drivers, iPhone)
#   make backup     dso3kb_dsomod_backup.upk  (standalone USB system dump)
#   make restore    dso3kb_dsomod_restore.upk (guided restore from that dump)
#   make gencal     dso3kb_dsomod_gencal.upk  (signal generator calibration)
#   make usbfix     dso3kb_dsomod_usbfix.upk  (removes only Square_cusp.tmp, saved first)
#   make uninstall  dso3kb_dsomod_uninstall.upk
#   make kernel-upk dso3kb_dsomod_kernel_net.upk + _kernel_stock.upk (writes the kernel partition!)
#   make kernel-fw  dso3kb_dsomod_kernel_fw.upk: the firewall kernel (netfilter, RTL8188EU),
#                   built, staged and packed (writes the kernel partition!)
#   make release    out/SHA256SUMS + out/compatibility.json for the packages in out/
#   make test-native  emulator test of dsomod's items in phoenix menus (emulator running)
#   make test-spectrum  the spectrum analyzer's engine on the host (gcc, NumPy, SciPy)
#   make test-harm      Math > Harmonics' arithmetic on made-up records (cc)
#   make test-brand     the boot splash in every theme, drawn on the host (gcc)
#   make test-meter  the LCR meter's, impedance graph's, part tester's and voltmeter's arithmetic on made-up
#                   circuits and parts, and their screens in every theme, drawn on the host (cc)
#   make test-sdr    the receiver: made-up stations to sound, RDS, the choice of the sample rate;
#                   its screens in every theme, drawn on the host (cc)
#   make test-cam    the camera: its pictures' decoder, its screen in every theme (cc, python3 with Pillow)
#   make test-net    the network program: WiFi guard, drivers for adapters, phones (sh)
#   make test-saver  the screen savers as pictures, and reading the weather (cc)
#   make test-dab    the DAB list: made-up blocks through noise, echoes and the scope's converter, and its screens (cc)
#   make test-tv     the TV screen's decoders on a made-up station and on made-up composite video, with pictures (cc)
#   make test-pbulk  how the fast reader of the FPGA's memory decides between its ways (cc)
#   make test-mouse  the mouse pointer: pixels, clicks and keys, on a framebuffer that is a file (cc)
#   make test-la    the logic analyzer's decoders against test vectors, the Kingst and SLogic
#                   protocols and KingstVIS's files (cc, node, python3; rcc and g++ if there)
#   make test-safety  a damaged setup file changes nothing (cc)
#   make test-gfx   the rounded boxes' and the traces' fast paths against the plain ones (cc)
#   make test-clock  the RTC modules' registers and the time zones, on fake chips (cc)
#   make test-keys  the front panel's event queue against libanolis's rule (cc)
#   make test-trig  the edge trigger's sensitivity and Auto Level; the trigger in software (cc)
#   make test-align  the trigger's place between two samples (cc)
#   make test-meas  time measurements between the samples (cc)
#   make test-text  changing values that stay in their place (cc)
#   make test-menu  the count of the items in phoenix's menu files (cc, python3)
#   make test-smooth  the channels' smoothing on made-up traces (cc)
#   make test-save    pictures (BMP, PNG) and CSV lines as the scope saves them (cc, zlib, python3)
#   make test-math    Math and the FFT in integers against phoenix's own (cc; phoenix's file and qemu-arm)
#   make test-cal   `dsomod cal` on made-up calibration files (cc)
#   make test-jitter  `dsomod segments jitter` on made-up records (cc)
#   make test-resp  `dsomod cal resp`'s arithmetic on made-up points (cc)
#   make test-rate  ../tools/dsomod_rate.py on made-up records (python3)
#   make plugins    out/plugins/<name>.tar of the example plugins (../plugins);
#                   PLUGIN_KEY=FILE.key signs them (docs/PLUGINS.md#signatures)
#   make plugin-sign  out/plugin-sign: the PC's tool that signs plugins
#   make emu        build + boot the QEMU emulator (see emu/README.md)
#   make shell      shell inside the build container
#
# Everything that needs the ARM toolchain runs in the podman image
# "dsomod-env" (workspace/toolchain/Containerfile); it is built on first use.
include config.mk
export FW_NAME FW_VERSION BASE_FW MODS

WS       := $(abspath ..)
IMAGE    := dsomod-env
ENGINE   ?= podman
# inside the container already? then run directly
ifeq ($(wildcard /.dockerenv /run/.containerenv),)
RUN      := $(ENGINE) run --rm -i -v $(WS):/work:Z -w /work/custom_fw $(IMAGE)
else
RUN      :=
endif

all: dsomod upk adapters backup restore gencal usbfix uninstall
	@ls -la out/

image:
	@$(ENGINE) image exists $(IMAGE) 2>/dev/null || $(ENGINE) build -t $(IMAGE) -f $(WS)/toolchain/Containerfile $(WS)/toolchain

dsomod: image
	$(RUN) make -C src/dsomod OUT=/work/custom_fw/build/dsomod VERSION=$(FW_VERSION)
	mkdir -p build/generated/60-dsomod/usr/bin build/generated/60-dsomod/usr/lib/dsomod
	cp build/dsomod/dsomod build/generated/60-dsomod/usr/bin/dsomod
	cp build/dsomod/nograb.so build/generated/60-dsomod/usr/lib/dsomod/nograb.so
	mkdir -p build/generated/60-dsomod/usr/share/dsomod/fx2lafw
	cp firmware/fx2lafw/*.fw firmware/fx2lafw/COPYING build/generated/60-dsomod/usr/share/dsomod/fx2lafw/
	# third-party licence texts (BearSSL, the fonts): docs/licenses
	mkdir -p build/generated/60-dsomod/usr/share/dsomod/licenses
	cp ../../docs/licenses/*.txt build/generated/60-dsomod/usr/share/dsomod/licenses/

# Network kernel (kernel/build.sh net) from Hantek's GPL source
# (../extracted/sources/SourceCode/linux_220412.tar.gz); ~1.3GB build tree.
# JOBS = parallel compile jobs (default 4).
kernel: image
	$(RUN) env JOBS=$(or $(JOBS),4) LOGO=$(or $(LOGO),stock) ./kernel/build.sh net

# 70-network ships the network kernel's modules + AR9271 firmware
# (needs "make kernel" once); the adapters package more of them
net-modules: image iphone
	$(RUN) ./kernel/stage_modules.sh

# the program that pairs an iPhone (src/iphone), for the adapters package
iphone: image
	$(RUN) make -s -C src/iphone -j$(or $(JOBS),4) CC=arm-linux-gnueabi-gcc CROSS=arm-linux-gnueabi-

upk: dsomod $(if $(filter 70-network,$(MODS)),net-modules)
	scripts/mkpkg.sh install

adapters: dsomod $(if $(wildcard build/generated/adapters),,net-modules)
	scripts/mkpkg.sh adapters

backup: dsomod
	scripts/mkpkg.sh backup

restore: dsomod
	scripts/mkpkg.sh restore

gencal: dsomod
	scripts/mkpkg.sh gencal

usbfix: dsomod
	scripts/mkpkg.sh usbfix

uninstall: dsomod
	scripts/mkpkg.sh uninstall

# Kernel partition packages - NOT part of "make all": they rewrite the
# scope's kernel (see docs/NETWORK.md, "Kernel package").
kernel-upk: dsomod
	scripts/mkpkg.sh kernel
	scripts/mkpkg.sh kernel-stock

# The firewall kernel (kernel/build.sh fw: net.config + fw.config) with its own
# module set (kernel/stage_modules.sh fw) in one package. Only on request:
# not part of "make all" or "make kernel-upk".
kernel-fw: dsomod image
	$(RUN) env JOBS=$(or $(JOBS),4) LOGO=$(or $(LOGO),stock) ./kernel/build.sh fw
	$(RUN) ./kernel/stage_modules.sh fw
	scripts/mkpkg.sh kernel-fw

release:
	scripts/release_files.sh

# needs the suniv emulator running with dsomod installed (emu/README.md)
test-native:
	$(ENGINE) exec -e SUNIV_B=build/suniv$(INSTANCE) dsomod-suniv$(INSTANCE) python3 -u suniv/tests/native_menu.py
	$(ENGINE) exec -e SUNIV_B=build/suniv$(INSTANCE) dsomod-suniv$(INSTANCE) python3 -u suniv/tests/all_menus.py

# the web page's pure functions (needs node on the host)
test-web:
	node tests/web_page_test.js src/dsomod/web_index.html

test-sdk:
	python3 -I ../sdk/python/test_multi.py
	python3 -I ../sdk/python/test_web.py

# the logic analyzer's decoders, the scope's (la_decode.c, cc) and the web
# page's (node), against the same generated test vectors (tests/la)
test-la:
	python3 -I tests/la/check_vectors.py
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/kingst_test tests/la/kingst_test.c
	build/kingst_test
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/slogic_test tests/la/slogic_test.c -lm
	build/slogic_test
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/read_test tests/la/read_test.c
	build/read_test
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/kvis_host tests/la/kvis_host.c src/dsomod/kvis.c
	python3 -I tests/la/kvis_test.py build/kvis_host
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/la_view_test tests/la/view_test.c src/dsomod/la_view.c src/dsomod/la_decode.c
	build/la_view_test

# pdraw.c's rounded boxes against the plain per-pixel versions: the same
# pixels for random boxes, clips and backgrounds, and the time of both
test-safety:
	mkdir -p build/safety
	cc -O2 -Wall -Wextra -Wno-int-to-pointer-cast -o build/psetup_test tests/safety/psetup_test.c
	cd build/safety && ../psetup_test

test-gfx:
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/pdraw_test tests/gfx/pdraw_test.c
	build/pdraw_test
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/pwave_test tests/gfx/pwave_test.c
	build/pwave_test traces & a=$$!; build/pwave_test layer && wait $$a
	cc -O2 -Wall -Wextra -D_GNU_SOURCE -Isrc/dsomod -o build/pkeep_test tests/gfx/pkeep_test.c -lm
	build/pkeep_test
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/pdirt_test tests/gfx/pdirt_test.c
	build/pdirt_test
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/pcopy_test tests/gfx/pcopy_test.c
	build/pcopy_test

# the RTC modules' registers (rtc.c) and the time zones (clock.c)
test-clock:
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/clock_test tests/clock/clock_test.c
	build/clock_test

test-keys:
	mkdir -p build
	cc -O2 -Wall -Wextra -o build/keys_test tests/keys/keys_test.c
	build/keys_test
	mkdir -p build/test-dark
	cc -O2 -Wall -Wextra -D_GNU_SOURCE -DDARK_DIR='"$(CURDIR)/build/test-dark"' -DDARK_BLANK='"$(CURDIR)/build/test-dark/blank"' -Isrc/dsomod -o build/dark_test tests/keys/dark_test.c
	build/dark_test

# the mouse pointer (docs/USB_INPUT.md): pixels, clicks, keys, on a framebuffer that is a file
test-mouse:
	mkdir -p build/test-mouse
	cc -O2 -Wall -Wextra -DPTR_DIR='"$(CURDIR)/build/test-mouse"' -DPTR_FB='"$(CURDIR)/build/test-mouse/fb"' -Isrc/dsomod -o build/test-mouse/mouse_test tests/mouse/mouse_test.c src/dsomod/mouse.c src/dsomod/input.c
	build/test-mouse/mouse_test

# the Terminal (docs/TERMINAL.md): the engine, the keyboard layouts, a real shell and
# a web session; the same random output in tmux (if it is installed); the scope's
# whole Terminal screen; the keyboard hand-over of usbkeys; dsomod top
test-term:
	mkdir -p build/test-term
	cc -O2 -Wall -Wextra -DTERM_IDLE_MS=2000 -Isrc/dsomod -o build/test-term/term_test tests/term/term_test.c src/dsomod/pty.c src/dsomod/term_web.c
	build/test-term/term_test
	python3 -I tests/term/vt_compare.py build/test-term/term_test
	cc -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -DDSOMOD_VERSION='"test"' -DTEST_DIR='"$(CURDIR)/build/test-term/screen"' -DUI_THEME_ROOT='"$(CURDIR)/build/test-term/screen"' -Isrc/dsomod -o build/test-term/screen_test tests/term/screen_test.c $(addprefix src/dsomod/,vt.c kbmap.c pty.c fb.c mouse.c uitheme.c conf.c splash.c brand.c)
	build/test-term/screen_test
	cc -O2 -Wall -Wextra -Wno-unused-parameter -DTEST_DIR='"$(CURDIR)/build/test-term"' -Isrc/dsomod -o build/test-term/usbkeys_test tests/term/usbkeys_test.c src/dsomod/ptrd.c
	build/test-term/usbkeys_test
	cc -O2 -Wall -Wextra -Wno-unused-parameter -DTEST_DIR='"$(CURDIR)/build/test-term/top"' -Isrc/dsomod -o build/test-term/top_test tests/term/top_test.c src/dsomod/vt.c
	build/test-term/top_test

test-trig:
	mkdir -p build
	cc -O2 -Wall -Wextra -o build/tlevel_test tests/trig/tlevel_test.c -lm
	build/tlevel_test
	cc -O2 -Wall -Wextra -Wno-unused-function -o build/strig_test tests/trig/strig_test.c -lm
	build/strig_test

# the trigger's place between two samples, records moved by a part of a sample
test-align:
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/palign_test tests/align/palign_test.c -lm
	build/palign_test

# the channels' smoothing: noise left, bandwidth, spikes, edges
# the pictures and CSV lines a scope saves (src/dsomod/savefmt.h)
test-save:
	sh tests/save/run.sh

# Math and the FFT in integers against phoenix's own function (docs/PHOENIX_HOOKS.md)
test-math:
	sh tests/math/run.sh

test-smooth:
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/smooth_test tests/smooth/smooth_test.c -lm
	build/smooth_test
	cc -O2 -Wall -Wextra -D_GNU_SOURCE -Isrc/dsomod -o build/psmooth_test tests/smooth/psmooth_test.c -lm
	build/psmooth_test

test-text:
	mkdir -p build
	cc -O2 -Wall -Wextra -o build/tfield_test tests/text/tfield_test.c
	build/tfield_test

# phoenix's menus as dsomod adds items to them; with a firmware unpacked in
# ../extracted its menu files are counted as well
test-menu:
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/menuxml_test tests/menu/menuxml_test.c
	python3 -I tests/menu/menuxml_test.py build/menuxml_test $(sort $(dir $(wildcard ../extracted/official/*/*/dso/app/res/menu/acquire_menu.xml ../extracted/official/*/package/root/dso/app/res/menu/acquire_menu.xml)))

test-meas:
	mkdir -p build
	cc -O2 -Wall -Wextra -o build/mexact_test tests/meas/mexact_test.c -lm
	build/mexact_test

test-cal:
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/cal_test tests/cal/cal_test.c
	build/cal_test

test-jitter:
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/jitter_test tests/seg/jitter_test.c -lm
	build/jitter_test

test-resp:
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/resp_test tests/cal/resp_test.c -lm
	build/resp_test

# is a record's 1 GSa/s measured, copied or computed (../tools/dsomod_rate.py)
test-rate:
	python3 -I tests/rate/test_rate.py

# the spectrum analyzer's engine on the host (gcc, NumPy, SciPy): FFT,
# windows, measurements, EMI detectors, VSA (tests/spectrum)
test-spectrum:
	python3 -I tests/spectrum/test_engine.py
	python3 -I tests/spectrum/test_emi.py
	python3 -I tests/spectrum/test_vsa.py

# Math > Harmonics: f0, harmonics and THD+N of made-up 8-bit records
test-harm:
	mkdir -p build
	cc -O2 -Wall -Wextra -Isrc/dsomod -o build/harm_test tests/harm/harm_test.c src/dsomod/dsp.c -lm
	build/harm_test

# the boot splash and the mark in every theme, rendered on the host to
# build/brand/*.png (tests/brand); look at them, don't commit them
test-brand:
	sh tests/brand/run.sh build/brand

# the meters and the part tester: arithmetic, calibration and the estimated
# error on made-up circuits, the naming of made-up parts; the screens go to build/meter/THEME/*.png
test-meter:
	sh tests/meter/run.sh build/meter

# the USB camera: the picture decoder against Pillow, the screen in every theme
test-cam:
	sh tests/cam/run.sh build/cam

# the PAL TV: a made-up station (colour bars, grey steps, gratings, sound
# carrier) sampled in runs as the roll ring gives them; pictures to build/tv
test-tv:
	sh tests/tv/run.sh build/tv

# the composite video decoder's ARM loops against the same in C (needs qemu-arm-static)
test-tv-arm:
	sh tests/tv/arm.sh build/tv

# how the fast reader of the FPGA's memory decides between its ways
test-pbulk:
	sh tests/pbulk/run.sh build/pbulk

# the screen savers as pictures (build/saver/pictures/*.png), and the weather's answer, whole and broken
test-saver:
	sh tests/saver/run.sh build/saver

# the network program: the guard for a WiFi adapter that stops to send; which
# driver an adapter or a phone gets (needs "make net-modules" once)
test-net:
	sh tests/net/run.sh
	sh tests/net/drivers.sh

# DAB: made-up blocks of Band III to their stations; the screens go to build/dab/THEME/*.png
test-dab:
	sh tests/dab/run.sh build/dab

# the receiver: FM, NFM, AM, USB, LSB and CW stations made up, sampled as the
# scope does it and turned into sound; RDS; the screens go to build/sdr/THEME/*.png
test-sdr:
	sh tests/sdr/run.sh build/sdr

# the external module's protocol (../ext): the reference firmware's core on
# the host (g++), the sketch type-checked against stand-in Arduino headers
# for both boards, and the simulator against the same vectors
EXT_FW := ../ext/firmware
test-ext:
	mkdir -p build/ext
	g++ -std=c++11 -Wall -Wextra -Werror -I$(EXT_FW)/dsomod_ext -o build/ext/test_proto $(EXT_FW)/test/test_proto.cpp $(EXT_FW)/dsomod_ext/ext_proto.cpp
	build/ext/test_proto ../ext/protocol_v1.txt
	g++ -std=gnu++17 -fsyntax-only -Wall -I$(EXT_FW)/test/arduino_stub -I$(EXT_FW)/dsomod_ext -DARDUINO_ARCH_RP2040 -x c++ $(EXT_FW)/dsomod_ext/dsomod_ext.ino
	g++ -std=gnu++17 -fsyntax-only -Wall -I$(EXT_FW)/test/arduino_stub -I$(EXT_FW)/dsomod_ext -DARDUINO_ARCH_ESP32 -DESP_ARDUINO_VERSION_MAJOR=3 -x c++ $(EXT_FW)/dsomod_ext/dsomod_ext.ino
	g++ -std=gnu++17 -fsyntax-only -Wall -I$(EXT_FW)/test/arduino_stub -I$(EXT_FW)/dsomod_ext -DARDUINO_ARCH_ESP32 -DESP_ARDUINO_VERSION_MAJOR=2 -x c++ $(EXT_FW)/dsomod_ext/dsomod_ext.ino
	python3 -I ../ext/sim/dsomod_ext_sim.py --test

# the example plugins (../plugins, docs/PLUGINS.md) as tar files for the web
# page's Install (ustar, the format dsomod reads). PLUGIN_KEY=FILE.key signs
# the copies in build/plugins first (out/plugin-sign keygen NAME makes a key)
PLUGIN_KEY ?=
plugins: $(if $(PLUGIN_KEY),out/plugin-sign)
	rm -rf build/plugins
	mkdir -p out/plugins build/plugins
	for d in ../plugins/*/; do cp -r $$d build/plugins/ || exit 1; done
	if [ -n "$(PLUGIN_KEY)" ]; then for d in build/plugins/*/; do \
	  out/plugin-sign sign $(PLUGIN_KEY) $$d || exit 1; done; fi
	for d in build/plugins/*/; do n=$$(basename $$d); \
	  tar --format=ustar --owner=0 --group=0 --numeric-owner --sort=name --mtime=@0 \
	      -C build/plugins -cf out/plugins/$$n.tar $$n || exit 1; done
	ls -l out/plugins

# the PC's plugin signing tool: keygen, sign, verify (src/dsomod/plugsig.c)
HOSTCC ?= cc
plugin-sign: out/plugin-sign
out/plugin-sign: src/dsomod/plugsig.c src/dsomod/plugsig.h src/dsomod/tweetnacl.c src/dsomod/tweetnacl.h
	mkdir -p out build
	$(HOSTCC) -O2 -w -c -o build/tweetnacl-host.o src/dsomod/tweetnacl.c
	$(HOSTCC) -O2 -Wall -Wextra -DPLUGSIG_MAIN -o $@ src/dsomod/plugsig.c build/tweetnacl-host.o

# the example plugins' scripts and web.js on the host (sh, awk, node)
test-plugins:
	python3 -I tests/plugin_test.py ../plugins

emu: dsomod
	$(MAKE) -C emu

shell: image
	$(ENGINE) run --rm -it -v $(WS):/work:Z -w /work/custom_fw $(IMAGE) bash

clean:
	rm -rf build out

.PHONY: all image dsomod kernel iphone net-modules adapters kernel-upk kernel-fw upk backup restore gencal usbfix uninstall release test-native test-web test-sdk test-la test-safety test-math test-save test-gfx test-clock test-keys test-term test-trig test-align test-meas test-smooth test-text test-menu test-cal test-jitter test-resp test-rate test-ext test-spectrum test-harm test-brand test-meter test-sdr test-cam test-tv test-tv-arm test-pbulk test-dab test-saver test-net test-mouse plugins plugin-sign test-plugins emu shell clean
