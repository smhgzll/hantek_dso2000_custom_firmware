/* WiFi.h - a stand-in for arduino-esp32's, for the type check (Arduino.h) */
#ifndef WIFI_STUB_H
#define WIFI_STUB_H
#include "Arduino.h"

#define WIFI_STA 1
class WiFiClass {
public:
    bool mode(int) { return true; }
    int begin(const char *, const char *) { return 0; }
};
extern WiFiClass WiFi;
class WiFiClient : public Stream {
public:
    uint8_t connected() { return 0; }
    explicit operator bool() { return false; }
};
class WiFiServer {
public:
    explicit WiFiServer(uint16_t) {}
    void begin() {}
    WiFiClient available() { return WiFiClient(); }
};
#endif
