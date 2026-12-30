/*
 * Allwinner suniv display: display engine backend (DEBE) + LCD timing
 * controller (TCON)
 *
 * Enough of both blocks for Linux' sun4i-drm (backend + tcon, panel on
 * TCON0) and its fbdev emulation:
 *   TCON: GINT0 vblank interrupt at 60 Hz while TCON and TCON0 are enabled.
 *         Status flags (bits 15..8) are cleared by writing 0, enables are
 *         bits 31..24 (enable bit n+16 <-> flag bit n).
 *   DEBE: layers 0..3 go through two pipes, as in the hardware: where layers
 *         of one pipe overlap, the one with the highest priority gives the
 *         pixel, whatever its alpha is; then pipe 1 is blended onto pipe 0 by
 *         that pixel's alpha, and the result shown on the QEMU console. A
 *         layer of 8 bits a pixel takes its colours (A8R8G8B8) from the
 *         palette at 0x1000 when its palette bit is set. Layer address and
 *         line width are given in bits. The backend reads DRAM over
 *         its own bus, where DRAM starts at 0 ("dram-base" maps it back to
 *         the CPU view). Register writes take effect immediately;
 *         REGBUFFCTL.LOADCTL clears at once.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/irq.h"
#include "hw/core/sysbus.h"
#include "hw/display/allwinner-suniv-lcd.h"
#include "migration/vmstate.h"
#include "system/address-spaces.h"
#include "ui/console.h"
#include "qemu/bswap.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/core/qdev-properties.h"

/* TCON */
#define TCON_GCTL           0x000
#define TCON_GCTL_EN        BIT(31)
#define TCON_GINT0          0x004
#define TCON_GINT0_FLAGS    0x0000ff00
#define TCON_GINT0_VB0      BIT(15)
#define TCON0_CTL           0x040
#define TCON0_CTL_EN        BIT(31)
#define TCON0_BASIC0        0x048

/* DEBE */
#define DEBE_MODCTL         0x800
#define DEBE_MODCTL_EN      BIT(0)
#define DEBE_MODCTL_LAY_EN(l) BIT(8 + (l))
#define DEBE_BACKCOLOR      0x804
#define DEBE_DISSIZE        0x808
#define DEBE_LAYSIZE(l)     (0x810 + 4 * (l))
#define DEBE_LAYCOOR(l)     (0x820 + 4 * (l))
#define DEBE_LAYLINEWIDTH(l) (0x840 + 4 * (l))
#define DEBE_LAYFB_L32ADD(l) (0x850 + 4 * (l))
#define DEBE_LAYFB_H4ADD    0x860
#define DEBE_REGBUFFCTL     0x870
#define DEBE_REGBUFFCTL_LOAD BIT(0)
#define DEBE_ATTCTL0(l)     (0x890 + 4 * (l))
#define DEBE_ATTCTL1(l)     (0x8a0 + 4 * (l))
#define DEBE_ATTCTL0_ALPHA_EN BIT(0)    /* bits 31..24 count for the layer */
#define DEBE_ATTCTL0_PIPE   BIT(15)
#define DEBE_ATTCTL0_PAL_EN BIT(22)
#define DEBE_PALETTE        0x1000

#define FMT_8BPP            3

#define FMT_RGB565          5
#define FMT_ARGB1555        7
#define FMT_XRGB8888        9
#define FMT_ARGB8888        10
#define FMT_RGB888          11
#define FMT_ARGB4444        12

#define VBLANK_NS           (NANOSECONDS_PER_SECOND / 60)
#define MAX_W               2048

#define TCON(s, off)        ((s)->tcon[(off) / 4])
#define DEBE(s, off)        ((s)->debe[(off) / 4])

static void suniv_lcd_update_irq(AwSunivLcdState *s)
{
    uint32_t g = TCON(s, TCON_GINT0);

    qemu_set_irq(s->irq, !!(g & (g >> 16) & TCON_GINT0_FLAGS));
}

static void suniv_lcd_vblank(void *opaque)
{
    AwSunivLcdState *s = opaque;

    if ((TCON(s, TCON_GCTL) & TCON_GCTL_EN) &&
        (TCON(s, TCON0_CTL) & TCON0_CTL_EN)) {
        TCON(s, TCON_GINT0) |= TCON_GINT0_VB0;
        suniv_lcd_update_irq(s);
    }
    timer_mod(s->vblank_timer,
              qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + VBLANK_NS);
}

/* ---------------------------------------------------------------- TCON */

static uint64_t suniv_tcon_read(void *opaque, hwaddr offset, unsigned size)
{
    AwSunivLcdState *s = opaque;

    return TCON(s, offset);
}

static void suniv_tcon_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    AwSunivLcdState *s = opaque;

    if (offset == TCON_GINT0) {
        uint32_t old = TCON(s, TCON_GINT0);
        /* flags: writing 0 clears, writing 1 keeps */
        value = (value & ~TCON_GINT0_FLAGS) |
                (old & value & TCON_GINT0_FLAGS);
    }
    TCON(s, offset) = value;
    suniv_lcd_update_irq(s);
}

static const MemoryRegionOps suniv_tcon_ops = {
    .read = suniv_tcon_read,
    .write = suniv_tcon_write,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ---------------------------------------------------------------- DEBE */

static uint64_t suniv_debe_read(void *opaque, hwaddr offset, unsigned size)
{
    AwSunivLcdState *s = opaque;

    return DEBE(s, offset);
}

static void suniv_debe_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    AwSunivLcdState *s = opaque;

    if (offset == DEBE_REGBUFFCTL) {
        value &= ~DEBE_REGBUFFCTL_LOAD;
    }
    DEBE(s, offset) = value;
}

static const MemoryRegionOps suniv_debe_ops = {
    .read = suniv_debe_read,
    .write = suniv_debe_write,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ------------------------------------------------------------- display */

static unsigned suniv_fmt_bpp(unsigned fmt)
{
    switch (fmt) {
    case FMT_8BPP:
        return 1;
    case FMT_RGB565:
    case FMT_ARGB1555:
    case FMT_ARGB4444:
        return 2;
    case FMT_RGB888:
        return 3;
    case FMT_XRGB8888:
    case FMT_ARGB8888:
        return 4;
    default:
        return 0;
    }
}

static uint32_t suniv_pixel(unsigned fmt, const uint8_t *p)
{
    uint32_t v, r, g, b;

    switch (fmt) {
    case FMT_ARGB8888:
        return ldl_le_p(p);
    case FMT_XRGB8888:
        return ldl_le_p(p) | 0xff000000u;
    case FMT_RGB888:
        return p[0] | (p[1] << 8) | (p[2] << 16) | 0xff000000u;
    case FMT_RGB565:
        v = lduw_le_p(p);
        r = (v >> 11) & 0x1f;
        g = (v >> 5) & 0x3f;
        b = v & 0x1f;
        return 0xff000000u | ((r << 3 | r >> 2) << 16) |
               ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
    case FMT_ARGB1555:
        v = lduw_le_p(p);
        r = (v >> 10) & 0x1f;
        g = (v >> 5) & 0x1f;
        b = v & 0x1f;
        return (v & 0x8000 ? 0xff000000u : 0) | ((r << 3 | r >> 2) << 16) |
               ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
    case FMT_ARGB4444:
        v = lduw_le_p(p);
        r = (v >> 8) & 0xf;
        g = (v >> 4) & 0xf;
        b = v & 0xf;
        return ((v >> 12) * 0x11) << 24 | (r * 0x11) << 16 | (g * 0x11) << 8 |
               (b * 0x11);
    default:
        return 0;
    }
}

/* one layer's pixels, with their alpha, into its pipe's picture */
static void suniv_draw_layer(AwSunivLcdState *s, int l, uint32_t *fb,
                             int stride, int dw, int dh)
{
    uint32_t att = DEBE(s, DEBE_ATTCTL0(l));
    bool pal = att & DEBE_ATTCTL0_PAL_EN;
    unsigned fmt = (DEBE(s, DEBE_ATTCTL1(l)) >> 8) & 0xf;
    unsigned bpp = suniv_fmt_bpp(fmt);
    uint32_t size = DEBE(s, DEBE_LAYSIZE(l));
    uint32_t coor = DEBE(s, DEBE_LAYCOOR(l));
    int lw = (size & 0x1fff) + 1, lh = ((size >> 16) & 0x1fff) + 1;
    int x0 = (int16_t)(coor & 0xffff), y0 = (int16_t)(coor >> 16);
    uint64_t pitch = DEBE(s, DEBE_LAYLINEWIDTH(l)) / 8;
    uint64_t bitaddr = ((uint64_t)((DEBE(s, DEBE_LAYFB_H4ADD) >> (8 * l)) &
                                   0xf) << 32) | DEBE(s, DEBE_LAYFB_L32ADD(l));
    hwaddr base = s->dram_base + (bitaddr >> 3);
    uint8_t line[MAX_W * 4];
    int xs, xe;

    if (!bpp || !pitch || (fmt == FMT_8BPP && !pal)) {
        return;
    }
    xs = MAX(x0, 0);
    xe = MIN(x0 + lw, dw);
    if (xs >= xe || xe - xs > MAX_W) {
        return;
    }
    for (int y = MAX(y0, 0); y < MIN(y0 + lh, dh); y++) {
        hwaddr a = base + (y - y0) * pitch + (xs - x0) * bpp;
        uint32_t *dst = fb + y * stride + xs;

        if (address_space_read(&address_space_memory, a,
                               MEMTXATTRS_UNSPECIFIED, line,
                               (xe - xs) * bpp) != MEMTX_OK) {
            return;
        }
        for (int x = 0; x < xe - xs; x++) {
            uint32_t c = fmt == FMT_8BPP ? DEBE(s, DEBE_PALETTE + 4 * line[x])
                                         : suniv_pixel(fmt, line + x * bpp);

            if (att & DEBE_ATTCTL0_ALPHA_EN) {
                c = (c & 0xffffff) | ((c >> 24) * (att >> 24) / 255) << 24;
            }
            dst[x] = c;
        }
    }
}

static bool suniv_lcd_update(void *opaque)
{
    AwSunivLcdState *s = opaque;
    uint32_t dis = DEBE(s, DEBE_DISSIZE);
    uint32_t mod = DEBE(s, DEBE_MODCTL);
    int w = s->width, h = s->height;
    DisplaySurface *surface;
    uint32_t *fb;
    int stride;

    if (dis) {
        w = MIN((dis & 0xffff) + 1, MAX_W);
        h = MIN(((dis >> 16) & 0xffff) + 1, MAX_W);
    }
    surface = qemu_console_surface(s->con);
    if (surface_width(surface) != w || surface_height(surface) != h) {
        qemu_console_resize(s->con, w, h);
        surface = qemu_console_surface(s->con);
    }
    if (surface_bits_per_pixel(surface) != 32) {
        return true;
    }
    fb = surface_data(surface);
    stride = surface_stride(surface) / 4;

    if (!(mod & DEBE_MODCTL_EN) || !(TCON(s, TCON_GCTL) & TCON_GCTL_EN)) {
        for (int y = 0; y < h; y++) {
            memset(fb + y * stride, 0, w * 4);
        }
    } else {
        uint32_t bg = DEBE(s, DEBE_BACKCOLOR) & 0xffffff;

        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                fb[y * stride + x] = bg;
            }
        }
        for (int pipe = 0; pipe < 2; pipe++) {
            g_autofree uint32_t *pic = NULL;

            /* lower priority (PRISEL) first, then layer number */
            for (int pri = 0; pri < 4; pri++) {
                for (int l = 0; l < 4; l++) {
                    uint32_t att = DEBE(s, DEBE_ATTCTL0(l));

                    if ((mod & DEBE_MODCTL_LAY_EN(l)) &&
                        ((att >> 10) & 3) == pri &&
                        !!(att & DEBE_ATTCTL0_PIPE) == pipe) {
                        if (!pic) {
                            pic = g_new0(uint32_t, (size_t)w * h);
                        }
                        suniv_draw_layer(s, l, pic, w, w, h);
                    }
                }
            }
            for (int i = 0; pic && i < w * h; i++) {
                uint32_t c = pic[i], a = c >> 24;
                uint32_t *d = fb + i / w * stride + i % w;

                if (!a) {
                    continue;
                }
                if (s->rb_swap) {
                    c = (c & 0x00ff00) | (c >> 16 & 0xff) | (c & 0xff) << 16;
                }
                if (a < 255) {
                    uint32_t o = *d, rb, g;

                    rb = ((c & 0xff00ff) * a + (o & 0xff00ff) * (255 - a)) >> 8;
                    g = ((c & 0x00ff00) * a + (o & 0x00ff00) * (255 - a)) >> 8;
                    c = (rb & 0xff00ff) | (g & 0x00ff00);
                }
                *d = c & 0xffffff;
            }
        }
    }
    qemu_console_update(s->con, 0, 0, w, h);
    return true;
}

static void suniv_lcd_invalidate(void *opaque)
{
}

static const GraphicHwOps suniv_lcd_gfx_ops = {
    .invalidate = suniv_lcd_invalidate,
    .gfx_update = suniv_lcd_update,
};

static void suniv_lcd_reset_hold(Object *obj, ResetType type)
{
    AwSunivLcdState *s = AW_SUNIV_LCD(obj);

    memset(s->tcon, 0, sizeof(s->tcon));
    memset(s->debe, 0, sizeof(s->debe));
}

static void suniv_lcd_reset_exit(Object *obj, ResetType type)
{
    AwSunivLcdState *s = AW_SUNIV_LCD(obj);

    suniv_lcd_update_irq(s);
    timer_mod(s->vblank_timer,
              qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + VBLANK_NS);
}

static void suniv_lcd_realize(DeviceState *dev, Error **errp)
{
    AwSunivLcdState *s = AW_SUNIV_LCD(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    memory_region_init_io(&s->tcon_iomem, OBJECT(s), &suniv_tcon_ops, s,
                          "suniv-tcon", AW_SUNIV_TCON_IOSIZE);
    memory_region_init_io(&s->debe_iomem, OBJECT(s), &suniv_debe_ops, s,
                          "suniv-debe", AW_SUNIV_DEBE_IOSIZE);
    sysbus_init_mmio(sbd, &s->tcon_iomem);
    sysbus_init_mmio(sbd, &s->debe_iomem);
    sysbus_init_irq(sbd, &s->irq);
    s->vblank_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, suniv_lcd_vblank, s);
    s->width = 800;
    s->height = 480;
    s->con = qemu_graphic_console_create(dev, 0, &suniv_lcd_gfx_ops, s);
    qemu_console_resize(s->con, s->width, s->height);
}

static const VMStateDescription vmstate_suniv_lcd = {
    .name = TYPE_AW_SUNIV_LCD,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(tcon, AwSunivLcdState, AW_SUNIV_TCON_IOSIZE / 4),
        VMSTATE_UINT32_ARRAY(debe, AwSunivLcdState, AW_SUNIV_DEBE_IOSIZE / 4),
        VMSTATE_TIMER_PTR(vblank_timer, AwSunivLcdState),
        VMSTATE_END_OF_LIST()
    }
};

static const Property suniv_lcd_props[] = {
    DEFINE_PROP_UINT64("dram-base", AwSunivLcdState, dram_base, 0x80000000),
    /* what the panel shows, not what the framebuffer holds: see hantek-dso.c */
    DEFINE_PROP_BOOL("rb-swap", AwSunivLcdState, rb_swap, false),
};

static void suniv_lcd_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = suniv_lcd_reset_hold;
    rc->phases.exit = suniv_lcd_reset_exit;
    dc->realize = suniv_lcd_realize;
    dc->vmsd = &vmstate_suniv_lcd;
    dc->desc = "Allwinner suniv display backend + TCON";
    device_class_set_props(dc, suniv_lcd_props);
}

static const TypeInfo suniv_lcd_info = {
    .name = TYPE_AW_SUNIV_LCD,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AwSunivLcdState),
    .class_init = suniv_lcd_class_init,
};

static void suniv_lcd_register_types(void)
{
    type_register_static(&suniv_lcd_info);
}

type_init(suniv_lcd_register_types)
