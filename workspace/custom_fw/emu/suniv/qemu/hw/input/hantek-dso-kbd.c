/*
 * Hantek DSO2x1x front panel controller (MSP430 on I2C, address 0x37)
 *
 * Modelled on what the scope's driver (fpga_i2c_kb.ko, input device
 * "afg3050_kbd", GPL source drive/fpga_iic_drive) expects:
 *
 *   - every key and each of the two contacts of every rotary encoder is a
 *     "point" with a 6-bit address; a code byte is (point << 1) | released
 *   - when codes are waiting the controller pulses its interrupt line
 *     (PE4, rising edge); the driver then reads 128 bytes:
 *     [count, code0, code1, ...]
 *   - an encoder detent is four codes: clockwise A down, B down, A up,
 *     B up; anticlockwise B down, A down, B up, A up
 *   - a one byte write sets the panel LEDs; write {0x00, 0x80} followed by
 *     a read is a status read (/dev/msp430; contents unknown, zeros here)
 *
 * The driver reports keys as EV_KEY 1..36 (1 = press, 0 = release) and an
 * encoder detent as a single EV_KEY 37..52 with value 0.
 *
 * Input: the QEMU keyboard (VNC, QMP send-key), see kbd_keymap, and the
 * "key" property for scripts, e.g.
 *   qom-set /machine/keypad key "utility multi+*3 multi.push wait500 f1"
 * keys are pressed for 100 ms, 250 ms apart; encoder detents are 250 ms
 * apart (phoenix drops a detent that follows another within ~100 ms);
 * waitN adds N ms. Names: kbd_key_name[] and kbd_knob_name[]
 * (encoders take a + (clockwise) or - suffix), *N repeats a token,
 * name:MS holds a key MS ms (e.g. "menu:3500").
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/cutils.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/core/irq.h"
#include "hw/core/qdev.h"
#include "hw/input/hantek-dso-kbd.h"
#include "migration/vmstate.h"
#include "ui/input.h"

#define KEY_HOLD_MS     100
#define KEY_GAP_MS      250
#define KNOB_GAP_MS     250
#define KNOB_STEP_MS    10

/* driver tables: key_point_addr_buf / keys_value, knob_point_addr_buf */
static const uint8_t kbd_key_point[DSO_KBD_KEYS] = {
    0x11, 0x13, 0x1b, 0x2b, 0x03, 0x28, 0x29,
    0x30, 0x08, 0x09, 0x02, 0x20, 0x23, 0x12,
    0x19, 0x22, 0x2a, 0x0b, 0x01, 0x00, 0x18, 0x31, 0x33, 0x0a, 0x3b, 0x21,
    0x1a, 0x10,
    0x15, 0x3d, 0x35, 0x25, 0x1d, 0x2d, 0x05, 0x0d,
};

/*
 * Names are what phoenix does with each key (found with its Help key; the
 * driver's DSO_KEY_* names come from another product and do not match).
 * evdev code = index + 1. "menu" hides the side menu, f1..f5 are the side
 * menu buttons top to bottom, "page" the next-page button below them;
 * "wavegen" says "Signal source not supported" on a DSO2C10 (AFG on the
 * 2D10); "key25" and the volts/div knob pushes do nothing in phoenix.
 */
static const char *const kbd_key_name[DSO_KBD_KEYS] = {
    "menu", "f1", "f2", "f3", "f4", "f5", "page",
    "trigger", "save", "acquire", "display", "horizontal", "decode",
    "utility", "ch1", "ch2", "math", "measure", "auto", "single", "run",
    "force", "wavegen", "cursor", "key25", "help", "usb", "default",
    "ch1pos.push", "ch2pos.push", "hpos.push", "level.push", "multi.push",
    "ch1scale.push", "ch2scale.push", "tbase.push",
};

#define DSO_KBD_KNOBS 8
static const uint8_t kbd_knob_point[DSO_KBD_KNOBS * 2] = {
    0x14, 0x16, 0x3c, 0x3e, 0x34, 0x36, 0x24, 0x26,
    0x1c, 0x1e, 0x2c, 0x2e, 0x04, 0x06, 0x0c, 0x0e,
};

/* CH1/CH2 position, horizontal position, trigger level, multipurpose,
 * CH1/CH2 volts/div, time/div; evdev code 37 + 2 * index (+1 when -) */
static const char *const kbd_knob_name[DSO_KBD_KNOBS] = {
    "ch1pos", "ch2pos", "hpos", "level", "multi", "ch1scale", "ch2scale",
    "tbase",
};

/* ---------------------------------------------------------------- codes */

static void kbd_pulse(HantekDsoKbdState *s)
{
    qemu_irq_raise(s->irq);
    qemu_irq_lower(s->irq);
}

static void kbd_push(HantekDsoKbdState *s, uint8_t code)
{
    if (s->fifo_count == DSO_KBD_FIFO) {
        qemu_log_mask(LOG_GUEST_ERROR, "hantek-dso-kbd: fifo full\n");
        return;
    }
    s->fifo[(s->fifo_head + s->fifo_count++) % DSO_KBD_FIFO] = code;
    kbd_pulse(s);
}

static void kbd_knob_codes(int knob, bool ccw, uint8_t c[4])
{
    uint8_t a = kbd_knob_point[knob * 2] << 1;
    uint8_t b = kbd_knob_point[knob * 2 + 1] << 1;

    if (!ccw) {
        c[0] = a; c[1] = b; c[2] = a | 1; c[3] = b | 1;
    } else {
        c[0] = b; c[1] = a; c[2] = b | 1; c[3] = a | 1;
    }
}

/* ------------------------------------------------------ scripted input */

static void kbd_queue(HantekDsoKbdState *s, int64_t when, uint8_t code)
{
    uint32_t i = (s->q_head + s->q_count++) % DSO_KBD_QUEUE;

    s->q_code[i] = code;
    s->q_when[i] = when;
}

static void kbd_timer(void *opaque)
{
    HantekDsoKbdState *s = opaque;
    int64_t now = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);

    while (s->q_count && s->q_when[s->q_head] <= now) {
        kbd_push(s, s->q_code[s->q_head]);
        s->q_head = (s->q_head + 1) % DSO_KBD_QUEUE;
        s->q_count--;
    }
    if (s->q_count) {
        timer_mod(s->timer, s->q_when[s->q_head]);
    }
}

typedef struct {
    int key;            /* index into kbd_key_name, or -1 */
    int knob;           /* index into kbd_knob_name, or -1 */
    bool ccw;
    int64_t wait;
    int64_t hold;       /* key held this long (name:MS), 0 = KEY_HOLD_MS */
    uint64_t rep;
} KbdToken;

static bool kbd_parse(const char *tok, KbdToken *t, Error **errp)
{
    g_autofree char *name = g_strdup(tok);
    char *star = strchr(name, '*');
    char *colon;
    size_t len;

    *t = (KbdToken){ .key = -1, .knob = -1, .rep = 1 };
    if (star) {
        *star = 0;
        if (qemu_strtou64(star + 1, NULL, 10, &t->rep) || !t->rep ||
            t->rep > DSO_KBD_QUEUE) {
            error_setg(errp, "hantek-dso-kbd: bad repeat count in '%s'", tok);
            return false;
        }
    }
    colon = strchr(name, ':');
    if (colon) {
        uint64_t ms;
        *colon = 0;
        if (qemu_strtou64(colon + 1, NULL, 10, &ms) || !ms || ms > 60000) {
            error_setg(errp, "hantek-dso-kbd: bad hold time in '%s'", tok);
            return false;
        }
        t->hold = ms;
    }
    if (g_str_has_prefix(name, "wait")) {
        uint64_t ms;
        if (qemu_strtou64(name + 4, NULL, 10, &ms) || ms > 60000) {
            error_setg(errp, "hantek-dso-kbd: bad '%s' (waitMS)", tok);
            return false;
        }
        t->wait = ms;
        return true;
    }
    len = strlen(name);
    if (len > 1 && (name[len - 1] == '+' || name[len - 1] == '-')) {
        t->ccw = name[len - 1] == '-';
        name[len - 1] = 0;
        for (int i = 0; i < DSO_KBD_KNOBS; i++) {
            if (!strcmp(name, kbd_knob_name[i])) {
                t->knob = i;
                return true;
            }
        }
    } else {
        for (int i = 0; i < DSO_KBD_KEYS; i++) {
            if (!strcmp(name, kbd_key_name[i])) {
                t->key = i;
                return true;
            }
        }
    }
    error_setg(errp, "hantek-dso-kbd: unknown key '%s'", tok);
    return false;
}

static char *kbd_get_key(Object *obj, Error **errp)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(obj);

    return g_strdup(s->last ? s->last : "");
}

static void kbd_set_key(Object *obj, const char *value, Error **errp)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(obj);
    g_auto(GStrv) toks = g_strsplit_set(value, " ,\t\n", -1);
    int64_t now = qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
    int64_t t = MAX(now, s->q_free);
    uint64_t need = 0;
    KbdToken k;

    for (int pass = 0; pass < 2; pass++) {
        for (char **p = toks; *p; p++) {
            if (!**p) {
                continue;
            }
            if (!kbd_parse(*p, &k, errp)) {
                return;
            }
            for (uint64_t r = 0; r < k.rep; r++) {
                if (k.key >= 0) {
                    uint8_t c = kbd_key_point[k.key] << 1;
                    if (pass) {
                        int64_t hold = k.hold ? k.hold : KEY_HOLD_MS;
                        kbd_queue(s, t, c);
                        kbd_queue(s, t + hold, c | 1);
                        t += MAX(KEY_GAP_MS, hold + KEY_GAP_MS - KEY_HOLD_MS);
                    }
                    need += 2;
                } else if (k.knob >= 0) {
                    uint8_t c[4];
                    kbd_knob_codes(k.knob, k.ccw, c);
                    if (pass) {
                        for (int i = 0; i < 4; i++) {
                            kbd_queue(s, t + i * KNOB_STEP_MS, c[i]);
                        }
                        t += KNOB_GAP_MS;
                    }
                    need += 4;
                } else if (pass) {
                    t += k.wait;
                }
            }
        }
        if (!pass && s->q_count + need > DSO_KBD_QUEUE) {
            error_setg(errp, "hantek-dso-kbd: too many keys queued");
            return;
        }
    }
    s->q_free = t;
    g_free(s->last);
    s->last = g_strdup(value);
    if (s->q_count) {
        timer_mod(s->timer, s->q_when[s->q_head]);
    }
}

static bool kbd_get_busy(Object *obj, Error **errp)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(obj);

    /* also until a trailing waitN has passed */
    return s->q_count || s->fifo_count ||
           s->q_free > qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
}

/* ------------------------------------------------------- QEMU keyboard */

#define KNOB(n, ccw)    (0x100 | ((n) << 1) | (ccw))

static const struct {
    int qcode;
    int act;            /* key index, or KNOB() */
} kbd_keymap[] = {
    { Q_KEY_CODE_ESC, 0 },
    { Q_KEY_CODE_F1, 1 }, { Q_KEY_CODE_F2, 2 }, { Q_KEY_CODE_F3, 3 },
    { Q_KEY_CODE_F4, 4 }, { Q_KEY_CODE_F5, 5 }, { Q_KEY_CODE_F6, 6 },
    { Q_KEY_CODE_T, 7 },  { Q_KEY_CODE_V, 8 },  { Q_KEY_CODE_Q, 9 },
    { Q_KEY_CODE_D, 10 }, { Q_KEY_CODE_H, 11 }, { Q_KEY_CODE_O, 12 },
    { Q_KEY_CODE_U, 13 }, { Q_KEY_CODE_1, 14 }, { Q_KEY_CODE_2, 15 },
    { Q_KEY_CODE_M, 16 }, { Q_KEY_CODE_E, 17 }, { Q_KEY_CODE_A, 18 },
    { Q_KEY_CODE_S, 19 }, { Q_KEY_CODE_R, 20 }, { Q_KEY_CODE_SPC, 20 },
    { Q_KEY_CODE_F, 21 }, { Q_KEY_CODE_W, 22 }, { Q_KEY_CODE_C, 23 },
    { Q_KEY_CODE_SLASH, 25 }, { Q_KEY_CODE_P, 26 }, { Q_KEY_CODE_X, 27 },
    { Q_KEY_CODE_5, 31 },                               /* level.push */
    { Q_KEY_CODE_RET, 32 },                             /* multi.push */
    { Q_KEY_CODE_UP, KNOB(4, 1) },   { Q_KEY_CODE_DOWN, KNOB(4, 0) },
    { Q_KEY_CODE_LEFT, KNOB(4, 1) }, { Q_KEY_CODE_RIGHT, KNOB(4, 0) },
    { Q_KEY_CODE_BRACKET_LEFT, KNOB(0, 1) },
    { Q_KEY_CODE_BRACKET_RIGHT, KNOB(0, 0) },
    { Q_KEY_CODE_COMMA, KNOB(1, 1) },  { Q_KEY_CODE_DOT, KNOB(1, 0) },
    { Q_KEY_CODE_HOME, KNOB(2, 1) },   { Q_KEY_CODE_END, KNOB(2, 0) },
    { Q_KEY_CODE_DELETE, KNOB(3, 1) }, { Q_KEY_CODE_INSERT, KNOB(3, 0) },
    { Q_KEY_CODE_MINUS, KNOB(5, 1) },  { Q_KEY_CODE_EQUAL, KNOB(5, 0) },
    { Q_KEY_CODE_SEMICOLON, KNOB(6, 1) },
    { Q_KEY_CODE_APOSTROPHE, KNOB(6, 0) },
    { Q_KEY_CODE_PGUP, KNOB(7, 1) },   { Q_KEY_CODE_PGDN, KNOB(7, 0) },
};

static void kbd_input_event(DeviceState *dev, QemuConsole *src,
                            QemuInputEvent *evt)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(dev);
    int qcode = qemu_input_linux_to_qcode(evt->key.key);
    bool down = evt->key.down;

    for (size_t i = 0; i < ARRAY_SIZE(kbd_keymap); i++) {
        int act = kbd_keymap[i].act;

        if (kbd_keymap[i].qcode != qcode) {
            continue;
        }
        if (act & 0x100) {
            if (down) {             /* host autorepeat = more detents */
                uint8_t c[4];
                kbd_knob_codes((act >> 1) & 0x7f, act & 1, c);
                for (int j = 0; j < 4; j++) {
                    kbd_push(s, c[j]);
                }
            }
        } else if (down != s->held[act]) {
            s->held[act] = down;
            kbd_push(s, (kbd_key_point[act] << 1) | !down);
        }
        return;
    }
}

static const QemuInputHandler kbd_input_handler = {
    .name = "Hantek DSO front panel",
    .mask = INPUT_EVENT_MASK_KEY,
    .event = kbd_input_event,
};

/* ------------------------------------------------------------------ I2C */

static int kbd_event(I2CSlave *i2c, enum i2c_event event)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(i2c);

    switch (event) {
    case I2C_START_SEND:
        s->sending = true;
        s->wr_len = 0;
        break;
    case I2C_START_RECV:
        memset(s->rd, 0, sizeof(s->rd));
        s->rd_pos = 0;
        if (s->sending && s->wr_len == 2 && s->wr[0] == 0x00 &&
            s->wr[1] == 0x80) {
            /* status block read through /dev/msp430: left as zeros */
        } else {
            uint32_t n = MIN(s->fifo_count, DSO_KBD_READ - 1);
            s->rd[0] = n;
            for (uint32_t i = 0; i < n; i++) {
                s->rd[1 + i] = s->fifo[s->fifo_head];
                s->fifo_head = (s->fifo_head + 1) % DSO_KBD_FIFO;
                s->fifo_count--;
            }
        }
        s->sending = false;
        s->did_recv = true;
        break;
    case I2C_FINISH:
        if (s->sending && s->wr_len == 1) {
            s->leds = s->wr[0];
        } else if (s->sending && s->wr_len) {
            qemu_log_mask(LOG_UNIMP, "hantek-dso-kbd: %u byte command "
                          "0x%02x... ignored\n", s->wr_len, s->wr[0]);
        }
        s->sending = false;
        if (s->did_recv && s->fifo_count) {
            kbd_pulse(s);           /* more arrived during the read */
        }
        s->did_recv = false;
        break;
    default:
        break;
    }
    return 0;
}

static uint8_t kbd_recv(I2CSlave *i2c)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(i2c);

    return s->rd_pos < sizeof(s->rd) ? s->rd[s->rd_pos++] : 0;
}

static int kbd_send(I2CSlave *i2c, uint8_t data)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(i2c);

    if (s->wr_len < sizeof(s->wr)) {
        s->wr[s->wr_len] = data;
    }
    s->wr_len++;
    return 0;
}

/* -------------------------------------------------------------- device */

static void kbd_reset_hold(Object *obj, ResetType type)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(obj);

    s->fifo_head = s->fifo_count = 0;
    s->q_head = s->q_count = 0;
    s->q_free = 0;
    s->rd_pos = s->wr_len = 0;
    s->sending = s->did_recv = false;
    s->leds = 0;
    memset(s->held, 0, sizeof(s->held));
    if (s->timer) {
        timer_del(s->timer);
    }
}

static void kbd_realize(DeviceState *dev, Error **errp)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(dev);

    s->timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, kbd_timer, s);
    s->hs = qemu_input_handler_register(dev, &kbd_input_handler);
}

static void kbd_init(Object *obj)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(obj);

    qdev_init_gpio_out_named(DEVICE(obj), &s->irq, "irq", 1);
    object_property_add_str(obj, "key", kbd_get_key, kbd_set_key);
    object_property_add_bool(obj, "busy", kbd_get_busy, NULL);
    object_property_add_uint8_ptr(obj, "leds", &s->leds, OBJ_PROP_FLAG_READ);
}

static void kbd_finalize(Object *obj)
{
    HantekDsoKbdState *s = HANTEK_DSO_KBD(obj);

    g_free(s->last);
}

static const VMStateDescription vmstate_kbd = {
    .name = TYPE_HANTEK_DSO_KBD,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_I2C_SLAVE(parent_obj, HantekDsoKbdState),
        VMSTATE_UINT8_ARRAY(fifo, HantekDsoKbdState, DSO_KBD_FIFO),
        VMSTATE_UINT32(fifo_head, HantekDsoKbdState),
        VMSTATE_UINT32(fifo_count, HantekDsoKbdState),
        VMSTATE_UINT8_ARRAY(q_code, HantekDsoKbdState, DSO_KBD_QUEUE),
        VMSTATE_INT64_ARRAY(q_when, HantekDsoKbdState, DSO_KBD_QUEUE),
        VMSTATE_UINT32(q_head, HantekDsoKbdState),
        VMSTATE_UINT32(q_count, HantekDsoKbdState),
        VMSTATE_INT64(q_free, HantekDsoKbdState),
        VMSTATE_UINT8_ARRAY(rd, HantekDsoKbdState, DSO_KBD_READ),
        VMSTATE_UINT32(rd_pos, HantekDsoKbdState),
        VMSTATE_UINT8_ARRAY(wr, HantekDsoKbdState, 8),
        VMSTATE_UINT32(wr_len, HantekDsoKbdState),
        VMSTATE_BOOL(sending, HantekDsoKbdState),
        VMSTATE_BOOL(did_recv, HantekDsoKbdState),
        VMSTATE_UINT8(leds, HantekDsoKbdState),
        VMSTATE_BOOL_ARRAY(held, HantekDsoKbdState, DSO_KBD_KEYS),
        VMSTATE_TIMER_PTR(timer, HantekDsoKbdState),
        VMSTATE_END_OF_LIST()
    }
};

static void kbd_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->desc = "Hantek DSO front panel controller (MSP430)";
    dc->realize = kbd_realize;
    dc->vmsd = &vmstate_kbd;
    rc->phases.hold = kbd_reset_hold;
    k->event = kbd_event;
    k->recv = kbd_recv;
    k->send = kbd_send;
}

static const TypeInfo kbd_types[] = {
    {
        .name = TYPE_HANTEK_DSO_KBD,
        .parent = TYPE_I2C_SLAVE,
        .instance_size = sizeof(HantekDsoKbdState),
        .instance_init = kbd_init,
        .instance_finalize = kbd_finalize,
        .class_init = kbd_class_init,
    },
};

DEFINE_TYPES(kbd_types)
