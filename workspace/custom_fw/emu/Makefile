# QEMU emulator for the dsomod firmware (see README.md)
#   make            kernel + disk images
#   make run        interactive boot (serial here, screen on VNC :5900)
#   make headless   background boot, drive it with ./emuctl.py
#   make usb        refresh the virtual USB stick with ../out/*.upk
#   make fresh      rebuild rootfs from the flash dump (drops installed mods)
#   make stop       stop the background emulator container
WS    := $(abspath ../..)
IMAGE := dsomod-env
RUN   := podman run --rm -v $(WS):/work:Z -w /work/custom_fw/emu $(IMAGE)

all: kernel images

kernel: build/zImage
build/zImage: kernel.config build-kernel.sh
	$(RUN) ./build-kernel.sh

images:
	$(RUN) ./mkimages.sh rootfs usb

usb:
	$(RUN) ./mkimages.sh usb

fresh:
	$(RUN) env FRESH=1 ./mkimages.sh rootfs

run: all
	./run.sh

headless: all
	./run.sh --headless

stop:
	-podman rm -f dsomod-emu

# --- hantek-dso2c10: Allwinner F1C200s machine model (suniv/README.md) ---
#   make suniv-qemu      build qemu-system-arm with the machine (JOBS=3)
#   make suniv-run       boot the stock firmware from the NAND dump (LCD: VNC :5901)
#                        env: FRESH=1, KERNEL=<uImage>, EEPROM=<256 B dump>, APPEND=..., VNC=<port>|0,
#                        USB=1 (build/usb.img stick, see "make usb"), USB_DEBUG=1|2
#   make suniv-headless  same, in the background (build/suniv/*.sock)
JOBS ?= 3
suniv-qemu:
	podman run --rm --memory=5g --memory-swap=5g -e JOBS=$(JOBS) \
	  -v $(WS):/work:Z -w /work/custom_fw/emu $(IMAGE) suniv/build-qemu.sh

suniv-run:
	suniv/run.sh

suniv-headless:
	suniv/run.sh --headless

suniv-stop:
	-podman rm -f dsomod-suniv

clean:
	rm -rf build/rootfs.ext4 build/usb.img build/*.sock

distclean:
	rm -rf build dl

.PHONY: all kernel images usb fresh run headless stop clean distclean \
        suniv-qemu suniv-run suniv-headless suniv-stop
