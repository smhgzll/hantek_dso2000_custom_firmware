/* config.h - what the packages' configure scripts would find for the scope
 * (glibc, arm-linux-gnueabi), one file for all of them (Makefile: -include) */
#ifndef DSOMOD_IPHONE_CONFIG_H
#define DSOMOD_IPHONE_CONFIG_H
#define _GNU_SOURCE 1
#define HAVE_CONFIG_H 1
#define PACKAGE "dsomod-iphone"
#define PACKAGE_NAME "usbmuxd"
#define PACKAGE_VERSION "1.1.1"
#define PACKAGE_STRING "usbmuxd 1.1.1 (dsomod)"
#define PACKAGE_URL "https://libimobiledevice.org"
#define PACKAGE_BUGREPORT ""
#define HAVE_MBEDTLS 1
#define HAVE_LIBIMOBILEDEVICE 1
#define HAVE_FVISIBILITY 1
#define HAVE_ATTRIBUTE_CONSTRUCTOR 1
#define HAVE_THREAD_CLEANUP 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_STRNDUP 1
#define HAVE_STRNCASECMP 1
#define HAVE_STPCPY 1
#define HAVE_STPNCPY 1
#define HAVE_ASPRINTF 1
#define HAVE_VASPRINTF 1
#define HAVE_GETIFADDRS 1
#define HAVE_GMTIME_R 1
#define HAVE_LOCALTIME_R 1
#define HAVE_TIMEGM 1
#define HAVE_STRPTIME 1
#define HAVE_PSELECT 1
#define HAVE_PPOLL 1
#define HAVE_CLOCK_GETTIME 1
#define HAVE_MEMMEM 1
#define HAVE_POLL 1
#define HAVE_NETPACKET_PACKET_H 1
#define HAVE_ENUM_IDEVICE_CONNECTION_TYPE 1
#define HAVE_TM_TM_GMTOFF 1
#define HAVE_TM_TM_ZONE 1
/* libusb: its own way to the kernel, no udev */
#define PLATFORM_POSIX 1
#define DEFAULT_VISIBILITY __attribute__((visibility("default")))
#define PRINTF_FORMAT(a, b) __attribute__((format(printf, a, b)))
#define HAVE_NFDS_T 1
#define HAVE_SYS_TIME_H 1
#define HAVE_PIPE2 1
#define HAVE_EVENTFD 1
#define HAVE_TIMERFD 1
#define HAVE_ASM_TYPES_H 1
#define HAVE_DECL_EFD_CLOEXEC 1
#define HAVE_DECL_EFD_NONBLOCK 1
#define HAVE_DECL_TFD_CLOEXEC 1
#define HAVE_DECL_TFD_NONBLOCK 1
#define USE_SYSTEM_LOGGING_FACILITY 0
#endif
