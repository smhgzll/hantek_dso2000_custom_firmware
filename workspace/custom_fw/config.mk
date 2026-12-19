# ---------------------------------------------------------------------------
# dsomod custom firmware - build configuration
# ---------------------------------------------------------------------------
FW_NAME    := dsomod
FW_VERSION := 0.12.4

# Official Hantek package bundled in the installer (folder name under
# workspace/extracted/official). Empty = mods-only package.
#   20250418 = latest official (resources/firmware/OficialFirmware/), FPGA bitstream from 20240326 (FW 3209)
BASE_FW    := 20250418

# Mods installed by the package (folders under mods/). Order = install order.
MODS := \
	10-usb-console \
	20-bmp2png \
	30-date-daemon \
	60-dsomod \
	70-network

# Available but off by default:
#   35-factory-reset-daemon   (power-cycle 3x -> reset UI settings)
#   40-small-english-font     (font from an older FW, check on your unit first)
# 70-network does nothing useful until the dsomod network kernel is
# installed (stock kernel has no TCP/IP); it only stores WiFi settings.
