/* dsomod_ext.ino - an ESP32 or RP2040 board as dsomod's external module
 * (docs/EXT_MODULE.md). Arduino IDE or arduino-cli, with the board's core:
 *   RP2040:  "Raspberry Pi Pico/RP2040" (earlephilhower arduino-pico)
 *   ESP32:   "esp32" by Espressif, 2.x or 3.x (ESP32, -S2, -S3, -C3)
 * It answers the protocol of ext_proto.h on the USB serial port, and on an
 * ESP32 with WIFI_SSID set (config.h) also on TCP.
 *
 * Pins 0..7 of the protocol are the board's pins in PINS below: change them
 * for your board. Keep away from pins the board uses itself (flash, boot
 * straps, the USB pins). Inputs and outputs are 3.3 V: never connect them
 * to the scope's probe tips or to anything above 3.3 V.
 *
 * Readings (READ?): the chip's temperature and three ADC pins in mV.
 */
#include <Arduino.h>
#include "config.h"
#include "ext_proto.h"

#if defined(ARDUINO_ARCH_RP2040)
static const char BOARD[] = "rp2040";
static const int PINS[8] = { 2, 3, 4, 5, 6, 7, 8, 9 };          /* GP2..GP9 */
static const int ADCS[3] = { 26, 27, 28 };                       /* GP26..GP28 = A0..A2 */
#elif defined(ARDUINO_ARCH_ESP32)
#include <WiFi.h>
static const char BOARD[] = "esp32";
#if defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32S2)
static const int PINS[8] = { 4, 5, 6, 7, 15, 16, 17, 18 };
static const int ADCS[3] = { 1, 2, 3 };
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
static const int PINS[8] = { 4, 5, 6, 7, 10, 1, 0, 3 };
static const int ADCS[3] = { 0, 1, 2 };
#else
static const int PINS[8] = { 25, 26, 27, 32, 33, 13, 14, 4 };
static const int ADCS[3] = { 34, 35, 36 };
#endif
#else
#error "an RP2040 or ESP32 board"
#endif

static const char VERSION[] = "0.9.0";

static int hal_read(ExtReading *r, int max)
{
    int k = 0;
#if defined(ARDUINO_ARCH_RP2040)
    if (k < max) r[k++] = { "temp", analogReadTemp(), "C", 1 };
    for (int i = 0; i < 3 && k < max; i++) {
        static const char *const N[3] = { "adc0", "adc1", "adc2" };
        r[k++] = { N[i], analogRead(ADCS[i]) * 3300.0f / 4095.0f, "mV", 0 };
    }
#else
    if (k < max) r[k++] = { "temp", temperatureRead(), "C", 1 };
    for (int i = 0; i < 3 && k < max; i++) {
        static const char *const N[3] = { "adc0", "adc1", "adc2" };
        r[k++] = { N[i], (float)analogReadMilliVolts(ADCS[i]), "mV", 0 };
    }
#endif
    return k;
}

static void hal_out(int p, int v) { pinMode(PINS[p], OUTPUT); digitalWrite(PINS[p], v ? HIGH : LOW); }
static int hal_in(int p) { pinMode(PINS[p], INPUT); return digitalRead(PINS[p]) == HIGH; }

#ifndef F_CPU
#define F_CPU 125000000UL
#endif

/* RP2040 (arduino-pico): one frequency and range for every PWM pin, the last
 * set; 100 Hz to 1 MHz, up to 1000 steps of duty (fewer above 125 kHz).
 * ESP32 (LEDC, 80 MHz): as many bits of duty as the frequency leaves, at most
 * 10; a channel per pin (ESP32-C3: pins 0..5 only). */
static bool hal_pwm(int p, uint32_t hz, float duty)
{
    int pin = PINS[p];
#if defined(ARDUINO_ARCH_RP2040)
    if (!hz) { analogWrite(pin, 0); pinMode(pin, OUTPUT); digitalWrite(pin, LOW); return true; }
    if (hz < 100 || hz > 1000000) return false;
    uint32_t range = (uint32_t)(F_CPU / hz);
    if (range > 1000) range = 1000;
    analogWriteFreq(hz);
    analogWriteRange(range);
    analogWrite(pin, (int)(duty * range / 100.0f + 0.5f));
    return true;
#else
    uint8_t bits = 10;
    while (bits > 1 && (80000000UL >> bits) < hz) bits--;
    uint32_t top = (1UL << bits) - 1, v = (uint32_t)(duty * top / 100.0f + 0.5f);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcDetach(pin);
    if (!hz) { pinMode(pin, OUTPUT); digitalWrite(pin, LOW); return true; }
    if (!ledcAttach(pin, hz, bits)) return false;
    return ledcWrite(pin, v);
#else
    if (!hz) { ledcDetachPin(pin); pinMode(pin, OUTPUT); digitalWrite(pin, LOW); return true; }
    if (!ledcSetup(p, hz, bits)) return false;
    ledcAttachPin(pin, p);
    ledcWrite(p, v);
    return true;
#endif
#endif
}

static volatile uint32_t g_edges;
#if defined(ARDUINO_ARCH_ESP32)
static void IRAM_ATTR on_edge() { g_edges++; }
#else
static void on_edge() { g_edges++; }
#endif

static uint32_t hal_freq(int p)
{
    int pin = PINS[p];
    pinMode(pin, INPUT);
    g_edges = 0;
    attachInterrupt(digitalPinToInterrupt(pin), on_edge, RISING);
    uint32_t t0 = millis();
    while (millis() - t0 < 1000) delay(1);
    detachInterrupt(digitalPinToInterrupt(pin));
    return g_edges;
}

static void hal_pulse(int p, uint32_t us)
{
    int pin = PINS[p];
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
    if (us < 10000) delayMicroseconds(us);
    else { delay(us / 1000); delayMicroseconds(us % 1000); }
    digitalWrite(pin, LOW);
}

static const ExtHal HAL = { BOARD, VERSION, 8, hal_read, hal_out, hal_in, hal_pwm, hal_freq, hal_pulse };

/* a line from a stream; the answer back on it */
struct LineIn {
    char buf[EXT_LINE_MAX + 2];
    size_t n = 0;
    bool over = false;
    void feed(Stream &s)
    {
        while (s.available()) {
            int c = s.read();
            if (c < 0) break;
            if (c == '\n') {
                buf[n] = 0;
                char out[EXT_LINE_MAX + 1];
                if (over) snprintf(out, sizeof out, "ERR line too long");
                else ext_handle(buf, out, sizeof out, &HAL);
                s.print(out);
                s.print("\r\n");
                n = 0;
                over = false;
            } else if (n < EXT_LINE_MAX + 1) {
                buf[n++] = (char)c;
            } else {
                over = true;
            }
        }
    }
};

static LineIn g_usb;

#if defined(ARDUINO_ARCH_ESP32)
static WiFiServer g_server(EXT_TCP_PORT);
static WiFiClient g_client;
static LineIn g_tcp;
static bool g_wifi;
#endif

void setup()
{
    Serial.begin(EXT_BAUD);
#if defined(ARDUINO_ARCH_RP2040)
    analogReadResolution(12);
#endif
#if defined(ARDUINO_ARCH_ESP32)
    if (WIFI_SSID[0]) {
        WiFi.mode(WIFI_STA);
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
        g_server.begin();
        g_wifi = true;
    }
#endif
}

void loop()
{
    g_usb.feed(Serial);
#if defined(ARDUINO_ARCH_ESP32)
    if (g_wifi) {
        if (!g_client || !g_client.connected()) {
            WiFiClient c = g_server.available();
            if (c) { g_client = c; g_tcp.n = 0; g_tcp.over = false; }
        }
        if (g_client && g_client.connected()) g_tcp.feed(g_client);
    }
#endif
    delay(1);
}
