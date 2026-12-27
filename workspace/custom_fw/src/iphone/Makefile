# dsomod-usbmuxd: the program that makes an iPhone trust the scope, so that its
# Personal Hotspot works over USB (ipheth in the kernel does the network).
# usbmuxd and what it needs, one static binary (README.md: where they are from).
CC      ?= arm-linux-gnueabi-gcc
OUT     ?= ../../build/iphone
CFLAGS  ?= -Os -march=armv5te -mthumb-interwork
W       := $(abspath $(OUT))
B       := $(W)/s
FLAGS   := $(CFLAGS) -ffunction-sections -fdata-sections -fno-strict-aliasing -w -include $(CURDIR)/config.h \
           -I$(CURDIR) \
           -I$(B)/libplist/include -I$(B)/libplist/libcnary/include -I$(B)/libplist/src -I$(B)/glue/include -I$(B)/libusbmuxd/include \
           -I$(B)/libimobiledevice/include -I$(B)/libimobiledevice -I$(B)/mbedtls/include -I$(B)/libusb/libusb
TARS    := $(wildcard src/*.tar.xz)
# only what the pairing uses of each package; the linker drops the rest
SRC      = $(wildcard $(B)/libplist/src/*.c $(B)/libplist/libcnary/node*.c $(B)/glue/src/*.c $(B)/libusbmuxd/src/*.c $(B)/libimobiledevice/src/*.c \
             $(B)/libimobiledevice/common/*.c $(B)/usbmuxd/src/*.c $(B)/mbedtls/library/*.c $(B)/libusb/libusb/*.c $(B)/libusb/libusb/os/*.c)
all: $(W)/unpacked
	$(MAKE) $(W)/dsomod-usbmuxd
$(W)/unpacked: $(TARS) $(wildcard patches/*.patch) config.h Makefile
	rm -rf $(B); mkdir -p $(B)
	for t in $(TARS); do tar -xJf $$t -C $(B) || exit 1; done
	for p in $(abspath $(wildcard patches/*.patch)); do patch -s -d $(B) -p1 < $$p || exit 1; done
	touch $@
$(B)/%.o: $(B)/%.c
	$(CC) $(FLAGS) -c $< -o $@
# the keys are long numbers: that part for speed, the rest for size
$(B)/mbedtls/library/bignum.o: CFLAGS += -O2
$(W)/dsomod-usbmuxd: $(SRC:.c=.o)
	$(CC) -static -Wl,--gc-sections $^ -lpthread -lm -o $@
	$(CROSS)strip $@
	ls -la $@
clean:
	rm -rf $(W)
.PHONY: all clean
