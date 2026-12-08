/* Arduino.h - a stand-in with only the calls dsomod_ext.ino makes, to type-check
 * the sketch on a PC (make test-ext). Not the real cores: their own headers
 * decide in the end. Signatures as in arduino-pico and arduino-esp32 2.x / 3.x. */
#ifndef ARDUINO_STUB_H
#define ARDUINO_STUB_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define RISING 3
#define IRAM_ATTR

class Stream {
public:
    int available() { return 0; }
    int read() { return -1; }
    size_t print(const char *) { return 0; }
};
class HardwareSerial : public Stream {
public:
    void begin(unsigned long) {}
};
extern HardwareSerial Serial;

void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t v);
int digitalRead(uint8_t pin);
int analogRead(uint8_t pin);
void analogWrite(uint8_t pin, int v);
int digitalPinToInterrupt(int pin);
void attachInterrupt(uint8_t irq, void (*fn)(void), int mode);
void detachInterrupt(uint8_t irq);
unsigned long millis(void);
void delay(unsigned long ms);
void delayMicroseconds(unsigned int us);

#if defined(ARDUINO_ARCH_RP2040)
float analogReadTemp(float vref = 3.3f);
void analogWriteFreq(uint32_t hz);
void analogWriteRange(uint32_t range);
void analogReadResolution(int bits);
#endif
#if defined(ARDUINO_ARCH_ESP32)
float temperatureRead(void);
uint32_t analogReadMilliVolts(uint8_t pin);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
bool ledcAttach(uint8_t pin, uint32_t freq, uint8_t resolution);
bool ledcWrite(uint8_t pin, uint32_t duty);
bool ledcDetach(uint8_t pin);
#else
uint32_t ledcSetup(uint8_t chan, uint32_t freq, uint8_t bits);
void ledcAttachPin(uint8_t pin, uint8_t chan);
void ledcWrite(uint8_t chan, uint32_t duty);
void ledcDetachPin(uint8_t pin);
#endif
#endif
#endif
