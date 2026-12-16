/*
 * Virtual PL LCD Controller & PL Ring DMA (0x88800000 .. 0x8880FFFF)
 * for xilinx-zynq-gds1000b.
 *
 * Implements:
 *   - 3-layer RGB565 VRAM registers (+0x00 enable, +0x04 L0, +0x08 L1, +0x40 L2)
 *   - 12-entry chroma-key / alpha LUT (+0x10 .. +0x3c)
 *   - Hardware channel display enable bitmask (+0x84: bit0=CH1..bit3=CH4; +0x88: REF1..REF4)
 *   - Self-clearing wait/status registers (+0xa0, +0xa4, +0x2000)
 *   - gwfb_ioctl DMA blit (+0x100 .. +0x10c)
 *   - PL Ring DMA (+0x8000 .. +0x8020) delivering injected or DDR waveforms
 *   - Zero-copy shared-memory RGB888 compositor (800x480x3)
 */
#include "qemu/osdep.h"
#include "hw/sysbus.h"
#include "hw/qdev-properties.h"
#include "exec/address-spaces.h"
#include "exec/memory.h"
#include "qom/object.h"
#include "gds1000b_vm.h"
#include <math.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define GDS_LCDC_SIZE      0x10000
#define GDS_LAYER_PIXELS   (GDS_FB_WIDTH * GDS_FB_HEIGHT)
#define GDS_LAYER_BYTES    (GDS_LAYER_PIXELS * 2)
#define GDS_DDR_BASE       0x08000000ULL
#define GDS_DDR_CH_STRIDE  0x02000000ULL

typedef struct GdsLcdcState {
    SysBusDevice parent_obj;
    MemoryRegion iomem;

    uint32_t regs[GDS_LCDC_SIZE / 4];
    uint32_t layer_enable;
    uint32_t layer0_addr;
    uint32_t layer1_addr;
    uint32_t layer2_addr;
    uint32_t lut[12];
    uint32_t ch_disp_mask;  /* LCDC +0x84: bit0=CH1, bit1=CH2, bit2=CH3, bit3=CH4 */
    uint32_t ref_disp_mask; /* LCDC +0x88: bit0=REF1..bit3=REF4 */
    uint32_t ch_disp[GDS_MAX_CH];

    /* PL Ring DMA registers (+0x8000..+0x8020) */
    uint32_t dma_dst_phys;
    uint32_t dma_count;
    uint32_t dma_ch;
    uint32_t dma_seg_off_kb;
    uint32_t dma_seg_size_kb_m1;
    uint32_t dma_start_off;
    uint32_t dma_stride;
    uint64_t dma_exec_count;

    /* Framebuffer composition & host shared memory */
    char *shm_name_prop;
    char shm_name[128];
    uint8_t *shm_ptr;
#ifdef _WIN32
    HANDLE shm_handle;
#endif
    uint64_t frame_seq;
    bool waveform_overlay;

    uint16_t l0_buf[GDS_LAYER_PIXELS];
    uint16_t l1_buf[GDS_LAYER_PIXELS];
    uint16_t l2_buf[GDS_LAYER_PIXELS];
    uint8_t  rgb_scratch[GDS_FB_RGB_BYTES];

    /* O(1) chroma-key / alpha LUT cache indexed by RGB565 pixel */
    uint8_t  lut_alpha_table[65536];

    /* Per-channel resampled DMA cache to avoid per-DMA float resampling */
    uint8_t *dma_cache_buf[GDS_MAX_CH];
    uint32_t dma_cache_cap[GDS_MAX_CH];
    uint32_t dma_cache_count[GDS_MAX_CH];
    uint32_t dma_cache_seq[GDS_MAX_CH];
    bool     dma_cache_signed[GDS_MAX_CH];
} GdsLcdcState;

OBJECT_DECLARE_SIMPLE_TYPE(GdsLcdcState, GDS1000B_LCDC)

static GdsLcdcState *g_lcdc;

static void close_shm(GdsLcdcState *s)
{
#ifdef _WIN32
    if (s->shm_ptr) {
        UnmapViewOfFile(s->shm_ptr);
        s->shm_ptr = NULL;
    }
    if (s->shm_handle) {
        CloseHandle(s->shm_handle);
        s->shm_handle = NULL;
    }
#else
    s->shm_ptr = NULL;
#endif
}

static bool ensure_shm(GdsLcdcState *s)
{
    if (s->shm_ptr) {
        return true;
    }
    if (!s->shm_name[0]) {
        return false;
    }
#ifdef _WIN32
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                  0, (DWORD)GDS_FB_RGB_BYTES, s->shm_name);
    if (!h) {
        return false;
    }
    void *p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, GDS_FB_RGB_BYTES);
    if (!p) {
        CloseHandle(h);
        return false;
    }
    s->shm_handle = h;
    s->shm_ptr = (uint8_t *)p;
    return true;
#else
    return false;
#endif
}

void gds1000b_lcdc_set_shm_name(const char *name)
{
    GdsLcdcState *s = g_lcdc;
    if (!s || !name || !name[0]) {
        return;
    }
    if (strcmp(s->shm_name, name) == 0 && s->shm_ptr) {
        return;
    }
    close_shm(s);
    g_strlcpy(s->shm_name, name, sizeof(s->shm_name));
    ensure_shm(s);
}

void gds1000b_lcdc_set_waveform_overlay(bool enabled)
{
    if (g_lcdc) {
        g_lcdc->waveform_overlay = enabled;
    }
}

bool gds1000b_lcdc_channel_visible(int ch)
{
    if (!g_lcdc || ch < 0 || ch >= GDS_MAX_CH) {
        return false;
    }
    return ((g_lcdc->ch_disp_mask >> ch) & 1U) != 0;
}

uint32_t gds1000b_lcdc_ch_disp_mask(void)
{
    return g_lcdc ? g_lcdc->ch_disp_mask : 0U;
}

static inline void rgb565_to_rgb888(uint16_t p, uint8_t *r, uint8_t *g, uint8_t *b)
{
    uint8_t r5 = (uint8_t)((p >> 11) & 0x1f);
    uint8_t g6 = (uint8_t)((p >> 5) & 0x3f);
    uint8_t b5 = (uint8_t)(p & 0x1f);
    *r = (uint8_t)((r5 << 3) | (r5 >> 2));
    *g = (uint8_t)((g6 << 2) | (g6 >> 4));
    *b = (uint8_t)((b5 << 3) | (b5 >> 2));
}

static void rebuild_lut_table(GdsLcdcState *s)
{
    memset(s->lut_alpha_table, 0, sizeof(s->lut_alpha_table));
    for (int i = 11; i >= 0; --i) {
        uint32_t entry = s->lut[i];
        if (entry != 0) {
            s->lut_alpha_table[(uint16_t)(entry & 0xffffU)] = (uint8_t)((entry >> 16) & 0xffU);
        }
    }
}

static inline uint8_t lut_alpha_for_pixel(const GdsLcdcState *s, uint16_t p)
{
    return s->lut_alpha_table[p];
}

static void blend_layer(const GdsLcdcState *s, uint8_t *dst, const uint16_t *src,
                        bool treat_zero_transparent)
{
    for (int i = 0; i < GDS_LAYER_PIXELS; ++i) {
        uint16_t p = src[i];
        if (treat_zero_transparent && p == 0) {
            continue;
        }
        uint8_t alpha = lut_alpha_for_pixel(s, p);
        if (alpha == 0xff) {
            continue;
        }
        uint8_t r, g, b;
        rgb565_to_rgb888(p, &r, &g, &b);
        uint8_t *d = dst + (i * 3);
        if (alpha == 0) {
            d[0] = r;
            d[1] = g;
            d[2] = b;
        } else {
            uint32_t keep = alpha;
            uint32_t put = 255U - alpha;
            d[0] = (uint8_t)((d[0] * keep + r * put) / 255U);
            d[1] = (uint8_t)((d[1] * keep + g * put) / 255U);
            d[2] = (uint8_t)((d[2] * keep + b * put) / 255U);
        }
    }
}

static void draw_hw_waveforms(const GdsLcdcState *s, uint8_t *dst)
{
    static const uint8_t kChRgb[GDS_MAX_CH][3] = {
        { 255, 232,   0 }, /* CH1 yellow */
        {   0, 224, 255 }, /* CH2 cyan   */
        { 255,  80, 255 }, /* CH3 magenta*/
        {  40, 255,  80 }, /* CH4 green  */
    };
    /* GDS-1000B graticule interior: 750x400 at x=25..774, y=18..417 (10x8 div = 75x50 px/div) */
    const int x0 = 25;
    const int y0 = 18;
    const int gw = 750;
    const int gh = 400;
    const double y_mid = y0 + (gh * 0.5); /* 218.0 */

    /* Strictly honor the firmware's real hardware channel display mask (LCDC +0x84, bits 0..3). */
    uint8_t samples[GDS_MAX_SCREEN_SAMPLES];
    for (int ch = 0; ch < GDS_MAX_CH; ++ch) {
        if (((s->ch_disp_mask >> ch) & 1U) == 0) {
            continue;
        }
        size_t n = 0;
        double f = 0.0;
        if (!gds1000b_fpga_get_screen(ch, samples, sizeof(samples), &n, &f) || n < 2) {
            continue;
        }
        int prev_y = -1;
        for (int dx = 0; dx < gw; ++dx) {
            double pos = ((double)dx * (double)(n - 1)) / (double)(gw - 1);
            size_t idx = (size_t)pos;
            if (idx >= n - 1) idx = n - 1;
            double frac = pos - (double)idx;
            double v0 = (double)samples[idx];
            double v1 = (idx + 1 < n) ? (double)samples[idx + 1] : v0;
            double code = v0 + (v1 - v0) * frac;
            /* 25 codes/div -> 50 px/div => 2.0 px per code */
            int py = (int)llround(y_mid - (code - 128.0) * 2.0);
            if (py < y0) py = y0;
            if (py >= y0 + gh) py = y0 + gh - 1;

            int ya = (prev_y >= 0) ? (prev_y < py ? prev_y : py) : py;
            int yb = (prev_y >= 0) ? (prev_y > py ? prev_y : py) : py;
            int px = x0 + dx;
            for (int yy = ya; yy <= yb; ++yy) {
                uint8_t *p = dst + ((yy * GDS_FB_WIDTH + px) * 3);
                p[0] = kChRgb[ch][0];
                p[1] = kChRgb[ch][1];
                p[2] = kChRgb[ch][2];
                if (yy + 1 < y0 + gh) {
                    uint8_t *p2 = dst + (((yy + 1) * GDS_FB_WIDTH + px) * 3);
                    p2[0] = kChRgb[ch][0];
                    p2[1] = kChRgb[ch][1];
                    p2[2] = kChRgb[ch][2];
                }
            }
            prev_y = py;
        }
    }
}

uint64_t gds1000b_lcdc_render_frame(void)
{
    GdsLcdcState *s = g_lcdc;
    if (!s) {
        return 0;
    }

    uint8_t *out = ensure_shm(s) ? s->shm_ptr : s->rgb_scratch;
    memset(out, 0, GDS_FB_RGB_BYTES);

    uint32_t l0 = s->layer0_addr ? s->layer0_addr : 0x07c00000U;
    uint32_t l1 = s->layer1_addr ? s->layer1_addr : 0x07cbb800U;
    uint32_t l2 = s->layer2_addr ? s->layer2_addr : 0x07d77000U;

    /* Layer 0: main UI + graticule */
    address_space_read(&address_space_memory, l0, MEMTXATTRS_UNSPECIFIED,
                       s->l0_buf, GDS_LAYER_BYTES);
    blend_layer(s, out, s->l0_buf, false);

    /* Hardware waveform plane inside graticule (below Layer 1 popups/menus) */
    if (s->waveform_overlay) {
        draw_hw_waveforms(s, out);
    }

    /* Layer 1: overlays, menus, measurement summary, cursors */
    if ((s->layer_enable & 2U) != 0 || l1 != 0) {
        address_space_read(&address_space_memory, l1, MEMTXATTRS_UNSPECIFIED,
                           s->l1_buf, GDS_LAYER_BYTES);
        blend_layer(s, out, s->l1_buf, true);
    }

    /* Layer 2: secondary overlay (if enabled) */
    if ((s->layer_enable & 4U) != 0 && l2 != 0) {
        address_space_read(&address_space_memory, l2, MEMTXATTRS_UNSPECIFIED,
                           s->l2_buf, GDS_LAYER_BYTES);
        blend_layer(s, out, s->l2_buf, true);
    }

    s->frame_seq++;
    return s->frame_seq;
}

void gds1000b_lcdc_get_status(uint32_t *enable_out,
                              uint32_t *l0_out,
                              uint32_t *l1_out,
                              uint32_t *l2_out,
                              uint64_t *dma_count_out,
                              const char **shm_name_out)
{
    GdsLcdcState *s = g_lcdc;
    if (!s) {
        if (enable_out) *enable_out = 0;
        if (l0_out) *l0_out = 0;
        if (l1_out) *l1_out = 0;
        if (l2_out) *l2_out = 0;
        if (dma_count_out) *dma_count_out = 0;
        if (shm_name_out) *shm_name_out = "";
        return;
    }
    if (enable_out) *enable_out = s->layer_enable;
    if (l0_out) *l0_out = s->layer0_addr;
    if (l1_out) *l1_out = s->layer1_addr;
    if (l2_out) *l2_out = s->layer2_addr;
    if (dma_count_out) *dma_count_out = s->dma_exec_count;
    if (shm_name_out) *shm_name_out = s->shm_name;
}

static void execute_pl_ring_dma(GdsLcdcState *s)
{
    uint32_t dst_phys = s->dma_dst_phys;
    uint32_t count = s->dma_count & 0x00ffffffU;
    uint32_t ch = s->dma_ch & 3U;

    if (dst_phys == 0 || count == 0 || count > (4U * 1024U * 1024U)) {
        return;
    }

    uint32_t cur_seq = gds1000b_fpga_screen_seq((int)ch);
    bool is_signed = gds1000b_fpga_is_signed_adc();
    if (cur_seq != 0) {
        if (!s->dma_cache_buf[ch] || s->dma_cache_cap[ch] < count) {
            g_free(s->dma_cache_buf[ch]);
            s->dma_cache_buf[ch] = g_malloc(count);
            s->dma_cache_cap[ch] = count;
            s->dma_cache_seq[ch] = 0;
        }
        if (s->dma_cache_seq[ch] != cur_seq ||
            s->dma_cache_count[ch] != count ||
            s->dma_cache_signed[ch] != is_signed) {
            uint8_t screen[GDS_MAX_SCREEN_SAMPLES];
            size_t slen = 0;
            double freq = 0.0;
            if (gds1000b_fpga_get_screen((int)ch, screen, sizeof(screen), &slen, &freq) && slen >= 2) {
                uint8_t *dst_c = s->dma_cache_buf[ch];
                for (uint32_t i = 0; i < count; ++i) {
                    double pos = (count > 1)
                        ? ((double)i * (double)(slen - 1)) / (double)(count - 1)
                        : 0.0;
                    size_t idx = (size_t)pos;
                    if (idx >= slen - 1) idx = slen - 1;
                    double frac = pos - (double)idx;
                    double v0 = (double)screen[idx];
                    double v1 = (idx + 1 < slen) ? (double)screen[idx + 1] : v0;
                    int code = (int)llround(v0 + (v1 - v0) * frac);
                    if (code < 0) code = 0;
                    if (code > 255) code = 255;
                    dst_c[i] = is_signed ? (uint8_t)((code - 128) & 0xff) : (uint8_t)code;
                }
                s->dma_cache_seq[ch] = cur_seq;
                s->dma_cache_count[ch] = count;
                s->dma_cache_signed[ch] = is_signed;
            }
        }
        if (s->dma_cache_seq[ch] == cur_seq && s->dma_cache_count[ch] == count) {
            address_space_write(&address_space_memory, dst_phys,
                                MEMTXATTRS_UNSPECIFIED, s->dma_cache_buf[ch], count);
            s->dma_exec_count++;
            return;
        }
    }

    uint8_t *tmp = g_malloc(count);
    uint32_t seg_size = (s->dma_seg_size_kb_m1 + 1U) << 10;
    if (seg_size == 0 || seg_size > (32U * 1024U * 1024U)) {
        seg_size = 64U * 1024U;
    }
    uint32_t stride = s->dma_stride ? s->dma_stride : 1U;
    uint32_t start = s->dma_start_off % seg_size;
    hwaddr base = GDS_DDR_BASE + ((hwaddr)ch * GDS_DDR_CH_STRIDE)
                + ((hwaddr)s->dma_seg_off_kb << 10);
    if (stride == 1U && start + count <= seg_size) {
        address_space_read(&address_space_memory, base + start,
                           MEMTXATTRS_UNSPECIFIED, tmp, count);
    } else {
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t off = (uint32_t)(((uint64_t)start + (uint64_t)i * stride) % seg_size);
            address_space_read(&address_space_memory, base + off,
                               MEMTXATTRS_UNSPECIFIED, &tmp[i], 1);
        }
    }

    address_space_write(&address_space_memory, dst_phys,
                        MEMTXATTRS_UNSPECIFIED, tmp, count);
    g_free(tmp);
    s->dma_exec_count++;
}

static uint64_t gds_lcdc_read(void *opaque, hwaddr offset, unsigned size)
{
    GdsLcdcState *s = opaque;

    switch (offset) {
    case 0x0000: return s->layer_enable;
    case 0x0004: return s->layer0_addr;
    case 0x0008: return s->layer1_addr;
    case 0x0040: return s->layer2_addr;
    case 0x0084: return s->ch_disp_mask;
    case 0x0088: return s->ref_disp_mask;
    case 0x00a0:
    case 0x00a4:
    case 0x010c:
    case 0x2000:
    case 0x8008:
        /* Self-clearing wait / DMA busy status = 0 (idle/ready) */
        return 0;
    default:
        break;
    }

    if (offset >= 0x10 && offset <= 0x3c) {
        return s->lut[(offset - 0x10) / 4];
    }
    if (offset >= 0xc0 && offset <= 0xcc) {
        return s->ch_disp[(offset - 0xc0) / 4];
    }
    if (offset >= 0x2000 && offset < 0x3000) {
        return 0;
    }
    if ((offset / 4) < ARRAY_SIZE(s->regs)) {
        return s->regs[offset / 4];
    }
    return 0;
}

static void gds_lcdc_write(void *opaque, hwaddr offset, uint64_t value,
                           unsigned size)
{
    GdsLcdcState *s = opaque;
    uint32_t v = (uint32_t)value;

    if ((offset / 4) < ARRAY_SIZE(s->regs)) {
        s->regs[offset / 4] = v;
    }

    switch (offset) {
    case 0x0000: s->layer_enable = v; return;
    case 0x0004: s->layer0_addr = v; return;
    case 0x0008: s->layer1_addr = v; return;
    case 0x0040: s->layer2_addr = v; return;
    case 0x0084:
        s->ch_disp_mask = v & 0x0fU;
        for (int i = 0; i < GDS_MAX_CH; ++i) {
            s->ch_disp[i] = (s->ch_disp_mask >> i) & 1U;
        }
        return;
    case 0x0088:
        s->ref_disp_mask = v & 0x0fU;
        return;
    case 0x8000:
        if (v & 1U) {
            execute_pl_ring_dma(s);
        }
        return;
    case 0x8004: s->dma_dst_phys = v; return;
    case 0x800c: s->dma_count = v; return;
    case 0x8010: s->dma_ch = v; return;
    case 0x8014: s->dma_seg_off_kb = v; return;
    case 0x8018: s->dma_seg_size_kb_m1 = v; return;
    case 0x801c: s->dma_start_off = v; return;
    case 0x8020: s->dma_stride = v; return;
    default:
        break;
    }

    if (offset >= 0x10 && offset <= 0x3c) {
        s->lut[(offset - 0x10) / 4] = v;
        rebuild_lut_table(s);
        return;
    }
    if (offset >= 0xc0 && offset <= 0xcc) {
        s->ch_disp[(offset - 0xc0) / 4] = v;
        return;
    }
}

static const MemoryRegionOps gds_lcdc_ops = {
    .read = gds_lcdc_read,
    .write = gds_lcdc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
};

static const Property gds_lcdc_props[] = {
    DEFINE_PROP_STRING("shm-name", GdsLcdcState, shm_name_prop),
};

static void gds_lcdc_realize(DeviceState *dev, Error **errp)
{
    GdsLcdcState *s = GDS1000B_LCDC(dev);
    memset(s->regs, 0, sizeof(s->regs));
    s->layer_enable = 1;
    s->layer0_addr = 0x07c00000U;
    s->layer1_addr = 0x07cbb800U;
    s->layer2_addr = 0x07d77000U;
    memset(s->lut, 0, sizeof(s->lut));
    memset(s->lut_alpha_table, 0, sizeof(s->lut_alpha_table));
    s->ch_disp_mask = 0x01U; /* CH1 ON default at boot until firmware writes LCDC+0x84 */
    s->ref_disp_mask = 0U;
    memset(s->ch_disp, 0, sizeof(s->ch_disp));
    s->ch_disp[0] = 1U;
    memset(s->dma_cache_buf, 0, sizeof(s->dma_cache_buf));
    memset(s->dma_cache_cap, 0, sizeof(s->dma_cache_cap));
    memset(s->dma_cache_count, 0, sizeof(s->dma_cache_count));
    memset(s->dma_cache_seq, 0, sizeof(s->dma_cache_seq));
    memset(s->dma_cache_signed, 0, sizeof(s->dma_cache_signed));
    s->dma_exec_count = 0;
    s->frame_seq = 0;
    s->waveform_overlay = true;
    s->shm_ptr = NULL;
#ifdef _WIN32
    s->shm_handle = NULL;
#endif
    if (s->shm_name_prop && s->shm_name_prop[0]) {
        g_strlcpy(s->shm_name, s->shm_name_prop, sizeof(s->shm_name));
        ensure_shm(s);
    }

    memory_region_init_io(&s->iomem, OBJECT(dev), &gds_lcdc_ops, s,
                          TYPE_GDS1000B_LCDC, GDS_LCDC_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
    g_lcdc = s;
}

static void gds_lcdc_finalize(Object *obj)
{
    GdsLcdcState *s = GDS1000B_LCDC(obj);
    for (int ch = 0; ch < GDS_MAX_CH; ++ch) {
        g_free(s->dma_cache_buf[ch]);
        s->dma_cache_buf[ch] = NULL;
    }
    close_shm(s);
}

static void gds_lcdc_class_init(ObjectClass *oc, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    dc->realize = gds_lcdc_realize;
    device_class_set_props(dc, gds_lcdc_props);
}

static const TypeInfo gds_lcdc_info = {
    .name = TYPE_GDS1000B_LCDC,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(GdsLcdcState),
    .instance_finalize = gds_lcdc_finalize,
    .class_init = gds_lcdc_class_init,
};

static void gds_lcdc_register_types(void)
{
    type_register_static(&gds_lcdc_info);
}

type_init(gds_lcdc_register_types)
