# dsomod: static ARMv5TE (armel soft-float) binary for the DSO2x1x
# Normally invoked via ../../Makefile inside the dsomod-env container.
CROSS_COMPILE ?= arm-linux-gnueabi-
CC      := $(CROSS_COMPILE)gcc
STRIP   := $(CROSS_COMPILE)strip
VERSION ?= dev
CFLAGS  ?= -Os -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft
CFLAGS  += -DDSOMOD_VERSION=\"$(VERSION)\"
LDFLAGS ?= -static
OUT     ?= build

SRCS := main.c conf.c fb.c input.c oc.c hw.c ui.c kflash.c colors.c web.c passwd.c scpi.c native.c watchdog.c wave.c gencal.c cal.c calcheck.c ntp.c usbcd.c usbkeys.c ptrd.c mouse.c usbport.c la.c kvis.c la_decode.c la_view.c la_ui.c ovl.c logger.c bode.c dsp.c harm.c arb.c features.c curve.c seg.c ext.c plugin.c theme.c netacl.c
SRCS += rfs.c
SRCS += views.c
SRCS += bootkey.c hang.c
SRCS += splash.c uitheme.c brand.c
# the spectrum analyzer (docs/SPECTRUM_ARCHITECTURE.md; engine tests: make test-spectrum)
SPEC_SRCS := spec.c spec_job.c spec_ui.c spec_io.c spec_tg.c spec_scpi.c sfft.c spec_dsp.c spec_meas.c spec_emi.c spec_vsa.c
SRCS += $(SPEC_SRCS)
SRCS += la_lanes.c
# the LCR meter, the impedance graph, the part tester and the voltmeter (docs/METER.md; make test-meter)
SRCS += mcalc.c mpart.c meter.c meter_sweep.c meter_part.c meter_ui.c
# the receiver (docs/SDR.md; make test-sdr)
SRCS += sdr.c fmh.c rds.c sdr_job.c sdr_band.c sdr_ui.c
# an RTL-SDR stick as its source (docs/RTLSDR.md); the tuner's driver is rtl-sdr's
SRCS += rtl.c rtlrx.c rtl_test.c tuner_r82xx.c
vpath tuner_r82xx.c ../rtlsdr
# the USB camera (docs/CAMERA.md; make test-cam)
SRCS += cam.c mjpeg.c cam_job.c cam_ui.c
# the analog TV (docs/TV.md; make test-tv)
SRCS += tv.c cvbs.c tv_job.c
# the DAB list (docs/DAB.md; make test-dab)
SRCS += dab.c dabsnd.c dab_job.c dab_ui.c
# the screen savers (docs/SCREENSAVER.md; make test-saver)
SRCS += saver.c saver_draw.c vg.c weather.c
# instruments (docs/TRIGGER.md)
SRCS += instr.c trig.c jitter.c
SRCS += smooth.c fftset.c saveset.c
# cal resp's arithmetic (docs/CALIBRATION.md)
SRCS += resp.c
SRCS += plugsig.c tweetnacl.c
SRCS += report.c
SRCS += pkgguard.c
SRCS += mqtt.c
SRCS += bench.c
SRCS += clock.c rtc.c
# the terminal (docs/TERMINAL.md)
SRCS += vt.c kbmap.c pty.c term_ui.c term_web.c fetch.c top.c
OBJS := $(SRCS:%.c=$(OUT)/%.o)

all: $(OUT)/dsomod $(OUT)/nograb.so
$(SPEC_SRCS:%.c=$(OUT)/%.o) $(OUT)/bench.o: ddc.h spec.h sfft.h spec_dsp.h spec_meas.h spec_emi.h spec_vsa.h spec_shm.h

# rewritten only when VERSION changes (it is compiled in as DSOMOD_VERSION)
$(OUT)/version.stamp: FORCE | $(OUT)
	@[ "$$(cat $@ 2>/dev/null)" = "$(VERSION)" ] || echo "$(VERSION)" > $@

$(OUT)/%.o: %.c dsomod.h ui.h overlay.h font8x16.h theme.h dfonts.h $(OUT)/version.stamp | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/mcalc.o $(OUT)/mpart.o $(OUT)/meter.o $(OUT)/meter_sweep.o $(OUT)/meter_part.o $(OUT)/meter_ui.o: mcalc.h mpart.h meter.h meter_int.h mfonts.h spec_shm.h mui.h mouse.h ptr.h
$(OUT)/sdr.o $(OUT)/fmh.o $(OUT)/rds.o $(OUT)/sdr_job.o $(OUT)/sdr_band.o $(OUT)/sdr_ui.o: gensnd.h sdr.h fmh.h ddch.h rds.h sdr_app.h mui.h mouse.h ptr.h spec_shm.h spec_dsp.h sfft.h ddc.h ddcw.h pairs16.h mcalc.h instr.h
$(OUT)/cam.o $(OUT)/cam_job.o $(OUT)/cam_ui.o $(OUT)/mjpeg.o $(OUT)/main.o $(OUT)/views.o $(OUT)/web.o: cam.h cam_app.h mjpeg.h mui.h mouse.h ptr.h
# the pictures' loops run per pixel
$(OUT)/mjpeg.o: CFLAGS += -O2
# the sound's loops run per sample
$(OUT)/sdr.o $(OUT)/fmh.o $(OUT)/rds.o: CFLAGS += -O2
$(OUT)/rtl.o $(OUT)/rtlrx.o $(OUT)/rtl_test.o $(OUT)/sdr_job.o: rtl.h rtlrx.h rdec.h
$(OUT)/rtl.o $(OUT)/tuner_r82xx.o: $(wildcard ../rtlsdr/*.h)
$(OUT)/rtlrx.o $(OUT)/rtl_test.o: CFLAGS += -O2
# (as it came: its warnings are not ours)
$(OUT)/tuner_r82xx.o: CFLAGS += -w
$(OUT)/cvbs.o: cvbs.h tv.h tvmath.h
# its loops run for every sample
$(OUT)/cvbs.o: CFLAGS += -O2
$(OUT)/tv_job.o: cvbs.h
$(OUT)/tv.o $(OUT)/tv_job.o: tv.h mui.h mouse.h ptr.h spec_shm.h mcalc.h instr.h
$(OUT)/dab.o $(OUT)/dab_job.o $(OUT)/dab_ui.o: dab.h dabtab.h dab_app.h rds.h sdr.h sfft.h spec_dsp.h ddc.h fir16.h mui.h mouse.h ptr.h spec_shm.h mcalc.h instr.h
# its loops run for every pair of a record
$(OUT)/dab.o: CFLAGS += -O2
$(OUT)/dabsnd.o: dab.h dabsnd.h
$(OUT)/dabsnd.o: CFLAGS += -O3
$(OUT)/dab_job.o $(OUT)/nograb.so: ddcb.h
$(OUT)/dab_job.o: dabsnd.h
$(OUT)/saver.o $(OUT)/saver_draw.o $(OUT)/weather.o: saver.h vg.h spec_shm.h mui.h mouse.h ptr.h instr.h
# these paint
$(OUT)/saver_draw.o $(OUT)/vg.o: CFLAGS += -O2
$(OUT)/vg.o: vg.h vfonts.h
$(OUT)/weather.o: CFLAGS += -I$(BEARSSL)/inc
$(OUT)/weather.o: wx_ca.h
# the TV's run for every sample
$(OUT)/tv.o: CFLAGS += -O2
$(OUT)/la_lanes.o: lanes.h
$(OUT)/la.o $(OUT)/la_ui.o $(OUT)/la_view.o $(OUT)/la_decode.o: la_view.h
# the mouse pointer
$(OUT)/mouse.o $(OUT)/ptrd.o $(OUT)/usbkeys.o $(OUT)/fb.o $(OUT)/input.o $(OUT)/ui.o $(OUT)/term_ui.o $(OUT)/la_ui.o: ptr.h mouse.h ptrd.h
$(OUT)/meter.o $(OUT)/meter_ui.o $(OUT)/meter_sweep.o $(OUT)/meter_part.o $(OUT)/spec_job.o $(OUT)/spec_ui.o: ptr.h mouse.h
$(OUT)/la.o: la_kingst.h la_read.h la_slogic.h kvis.h
$(OUT)/kvis.o: kvis.h
$(OUT)/vt.o $(OUT)/kbmap.o $(OUT)/pty.o $(OUT)/term_ui.o $(OUT)/term_web.o $(OUT)/ui.o $(OUT)/web.o: vt.h kbmap.h term.h
$(OUT)/term_ui.o: dtermfont.h

# TweetNaCl (public domain, docs/licenses/TweetNaCl.txt): unmodified; its own warnings off
$(OUT)/tweetnacl.o: CFLAGS += -O2 -w
$(OUT)/plugsig.o $(OUT)/plugin.o: plugsig.h tweetnacl.h

# the web page, as the C string WEB_HTML
# (the line @SCPI_LIST@ becomes scpi_cmds.txt: the SCPI tab's Tab completion;
# @TERM_FONT@ web_font.css: the Terminal tab's font)
$(OUT)/web_html.h: web_index.html scpi_cmds.txt web_font.css | $(OUT)
	{ echo 'static const char WEB_HTML[] ='; \
	  sed -e '/^@SCPI_LIST@$$/{r scpi_cmds.txt' -e 'd;}' -e '/^@TERM_FONT@$$/{r web_font.css' -e 'd;}' $< | \
	  sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/'; echo ';'; } > $@

# FAAD2 for the browser (GPL-2.0-or-later; ../faad2 has its source and build.sh): the DAB tab's sound
FAAD2 ?= $(firstword $(wildcard ../faad2 /work/custom_fw/src/faad2) ../faad2)
$(OUT)/web_aac.h: $(FAAD2)/aac.wasm.gz | $(OUT)
	{ echo 'static const unsigned char WEB_AAC[] = {'; od -An -v -tu1 $< | sed -e 's/[0-9][0-9]*/&,/g'; echo '};'; } > $@

$(OUT)/web.o: web.c web_tls.h spec_shm.h $(OUT)/web_html.h $(OUT)/web_aac.h dsomod.h $(OUT)/version.stamp | $(OUT)
	$(CC) $(CFLAGS) -I$(OUT) -c $< -o $@

# HTTPS for dsomod web (web_tls.c): BearSSL (MIT; ../bearssl, docs/licenses/BearSSL.txt),
# as a static library, so only the parts in use are linked in
# (../bearssl from src/dsomod; the container's path for builds elsewhere, such as mkagent's)
BEARSSL ?= $(firstword $(wildcard ../bearssl /work/custom_fw/src/bearssl) ../bearssl)
OBJS += $(OUT)/web_tls.o
BR_SRCS := $(sort $(wildcard $(BEARSSL)/src/*.c $(BEARSSL)/src/*/*.c))
BR_OBJS := $(BR_SRCS:$(BEARSSL)/src/%.c=$(OUT)/bearssl/%.o)
$(OUT)/bearssl/%.o: $(BEARSSL)/src/%.c
	@mkdir -p $(@D)
	$(CC) -Os -W -Wall -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -I$(BEARSSL)/inc -I$(BEARSSL)/src -c $< -o $@
$(OUT)/libbearssl.a: $(BR_OBJS)
	rm -f $@
	$(CROSS_COMPILE)ar rcs $@ $^
$(OUT)/web_tls.o: web_tls.c web_tls.h dsomod.h | $(OUT)
	$(CC) $(CFLAGS) -I$(BEARSSL)/inc -c $< -o $@
# the MQTT client (mqtt.c): TLS with BearSSL as well
$(OUT)/mqtt.o: mqtt.c meas.h web_tls.h dsomod.h $(OUT)/version.stamp | $(OUT)
	$(CC) $(CFLAGS) -I$(BEARSSL)/inc -c $< -o $@
$(OUT)/logger.o: meas.h

$(OUT)/dsomod: $(OBJS) $(OUT)/libbearssl.a
	$(CC) $(LDFLAGS) $(OBJS) $(OUT)/libbearssl.a -lm -o $@
	$(STRIP) $@

# LD_PRELOAD shim for phoenix (dynamic, glibc 2.23 on the scope): no stack
# protector / fortify, so it only needs old symbols (syscall, dl_iterate_phdr
# @GLIBC_2.4) from libc. -marm: phook.c patches a jump into ARM code.
SHIM_SRCS := nograb.c phook.c pscpi.c menuext.c povl.c ptheme.c pwave.c ptext.c pdraw.c pui.c pnet.c
SHIM_SRCS += pspec.c
# the analyzer's records from the FPGA's memory
SHIM_SRCS += pdeep.c pbulk.c proll.c pgen.c pstop.c pkeep.c pzoom.c psafe.c pcrash.c
$(OUT)/input.o $(OUT)/usbkeys.o $(OUT)/web.o $(OUT)/dab_job.o $(OUT)/nograb.so: dark.h
$(OUT)/nograb.so: gensnd.h spec_shm.h ddc.h ddcw.h ddch.h fmh.h ../../kernel/ring/dsomod_ring.h pbulk.h
SHIM_SRCS += pla.c
SHIM_SRCS += povlui.c
SHIM_SRCS += ptrig.c
SHIM_SRCS += pkey.c pbeep.c pinput.c
# a list to choose from for menu items with 3 values or more
SHIM_SRCS += plist.c
SHIM_SRCS += pmeas.c
$(OUT)/nograb.so: mexact.h tlevel.h
# no drawing and no measurements under a screen that covers them
SHIM_SRCS += pcover.c
# Math and the FFT in integers (make test-math)
SHIM_SRCS += pmath.c
$(OUT)/nograb.so: imath.h sfft.c sfft.h
# the Save to USB key and Save CSV without the wait (make test-save)
SHIM_SRCS += psave.c
$(OUT)/nograb.so: savefmt.h
# frames at even intervals, and time left for the menus
SHIM_SRCS += ppace.c
$(OUT)/nograb.so: pcover.h
# Auto: the slowest of two signals for the trigger
SHIM_SRCS += pauto.c
# the channels' smoothing
SHIM_SRCS += psmooth.c
# the trace still at the trigger, between the samples
SHIM_SRCS += palign.c
$(OUT)/nograb.so: palign.h
# the FPGA's chip select without sysfs detours (docs/PERFORMANCE.md)
SHIM_SRCS += pgpio.c
# only the changed places of the screen are painted
SHIM_SRCS += pdirt.c
# pictures filled in one go
SHIM_SRCS += pfast.c
# the traces' pixels without floating point
SHIM_SRCS += pcol.c
# only the changed parts of the wave area are copied
SHIM_SRCS += pcopy.c
$(OUT)/nograb.so: pcopy.h
# the traces in a layer of the display engine
SHIM_SRCS += phwl.c
$(OUT)/nograb.so $(OUT)/dsomod: phwl.h
# the mouse pointer over phoenix
SHIM_SRCS += pptr.c
$(OUT)/nograb.so: ptr.h phook_ui.h
$(OUT)/nograb.so: smooth.h menuxml.h
$(OUT)/nograb.so: $(SHIM_SRCS) overlay.h font8x16.h theme.h dfonts.h tfield.h mexact.h pdraw.h lanes.h | $(OUT)
	$(CC) -O2 -Wall -Wextra -march=armv5te -marm -mfloat-abi=soft -fPIC -shared \
	  -fno-stack-protector -U_FORTIFY_SOURCE -nostartfiles -o $@ $(SHIM_SRCS)
	$(STRIP) $@
	@! $(CROSS_COMPILE)objdump -T $@ | grep -E 'GLIBC_2\.(2[4-9]|[3-9][0-9])' || \
	  { echo "nograb.so needs a glibc newer than the scope's 2.23" >&2; rm -f $@; exit 1; }

# the libanolis functions nograb.so looks up by name, for "dsomod report"
# (report.c): every "anolis_..." / "util_..." string in the shim's sources
$(OUT)/shim_exports.h: $(SHIM_SRCS) | $(OUT)
	grep -oh '"\(get_\)\?anolis_[a-z0-9_]*"\|"util_[a-z0-9_]*"' $(SHIM_SRCS) | sort -u | sed 's/$$/,/' > $@
$(OUT)/report.o: report.c $(OUT)/shim_exports.h dsomod.h $(OUT)/version.stamp | $(OUT)
	$(CC) $(CFLAGS) -I$(OUT) -c $< -o $@

$(OUT):
	mkdir -p $@

clean:
	rm -rf $(OUT)

FORCE:
.PHONY: all clean FORCE
