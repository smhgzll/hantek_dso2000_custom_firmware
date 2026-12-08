/* config.h - settings of the dsomod external module sketch. Change them here.
 * Do not commit Wi-Fi passwords: copy this file, or set them only on your PC. */
#ifndef DSOMOD_EXT_CONFIG_H
#define DSOMOD_EXT_CONFIG_H

/* ESP32 only: join this Wi-Fi network and answer on TCP port EXT_TCP_PORT too
 * (dsomod's EXT_LINK=tcp:ADDRESS:PORT). Empty: USB only. */
#define WIFI_SSID     ""
#define WIFI_PASSWORD ""
#define EXT_TCP_PORT  5555

/* USB serial speed (CDC ignores it; boards with a USB-UART chip use it) */
#define EXT_BAUD      115200

#endif
