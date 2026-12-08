/* ext_proto.h - the dsomod external module protocol, version 1, on the
 * module's side (docs/EXT_MODULE.md). Plain C++, no Arduino calls: the
 * sketch hands in the hardware as an ExtHal, and a PC test uses a fake one.
 *
 * One command per line, one answer line per command (the sketch adds the
 * line end). Commands are upper case; numbers are decimal.
 *
 *   HELLO?            DSOMOD-EXT 1 <board> <firmware version>
 *   CAPS?             READ,GPIO,PWM,FREQ,PULSE (what this board does)
 *   READ?             name=value unit;name=value unit;... (at most 8)
 *   GPIO n,v          OK         pin n (0..npins-1) to output, low (0) or high (1)
 *   GPIO? n           0 or 1     pin n as an input (pull-up off)
 *   PWM n,hz,duty     OK         a square wave on pin n; hz 0 stops it; duty 0..100 %
 *   FREQ? n           the rising edges on pin n in one second (Hz)
 *   PULSE n,us        OK         pin n high for us microseconds (1..1000000), then low
 *   anything else     ERR unknown command
 *   bad numbers       ERR <why>
 */
#ifndef EXT_PROTO_H
#define EXT_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define EXT_PROTO_VERSION 1
#define EXT_LINE_MAX 200        /* a command or an answer, without the line end */

struct ExtReading {
    const char *name;           /* [A-Za-z0-9_], at most 12 characters */
    float value;
    const char *unit;           /* may be "" */
    int decimals;
};

struct ExtHal {
    const char *board;          /* one word, e.g. "rp2040-pico" */
    const char *version;        /* the firmware's, e.g. "0.9.0" */
    int npins;                  /* pins 0..npins-1 for GPIO, PWM, FREQ, PULSE */
    /* fills at most max readings, returns how many */
    int (*read)(ExtReading *out, int max);
    void (*gpio_out)(int pin, int v);
    int (*gpio_in)(int pin);
    bool (*pwm)(int pin, uint32_t hz, float duty);   /* false: this pin cannot */
    uint32_t (*freq)(int pin);                       /* blocks for one second */
    void (*pulse)(int pin, uint32_t us);
};

/* the answer to one command line (without its line end) into out */
void ext_handle(const char *line, char *out, size_t n, const ExtHal *hal);

#endif
