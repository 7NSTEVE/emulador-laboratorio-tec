/*
 * Virtual PL FPGA Core (0x78800000 .. 0x7882FEFF) for xilinx-zynq-gds1000b.
 *
 * Implements:
 *   - FPGA1 version (0x400 -> 43), sub-version (0x404), ready status (0x408)
 *   - Hardware frequency counter (0x40c, 0x410, 0x414; 1 GHz reference clock)
 *   - Acquisition/trigger state machine (0x128, 0x12c, 0x150, 0x198, 0x19c)
 *   - Acquisition DDR ring buffer population (0x08000000 + ch * 0x02000000)
 *   - Backing storage for all remaining PL & OPT (0x20000..0x29fff) registers
 */
#include "qemu/osdep.h"
#include "hw/sysbus.h"
#include "exec/address-spaces.h"
#include "exec/memory.h"
#include "qom/object.h"
#include "gds1000b_vm.h"
#include <math.h>
#include <string.h>

#define GDS_FPGA_SIZE       0x2FF00
#define GDS_DDR_BASE        0x08000000ULL
#define GDS_DDR_CH_STRIDE   0x02000000ULL
#define GDS_DDR_FILL_BYTES  (64 * 1024)

typedef struct GdsFpgaCoreState {
    SysBusDevice parent_obj;
    MemoryRegion iomem;

    uint8_t regs[GDS_FPGA_SIZE];
    uint32_t fpga1_ver;

    /* Per-channel injected screen waveform (uint8, 128=0div, 25 codes/div) */
    uint8_t screen[GDS_MAX_CH][GDS_MAX_SCREEN_SAMPLES];
    size_t screen_len[GDS_MAX_CH];
    double freq_hz[GDS_MAX_CH];
    bool screen_valid[GDS_MAX_CH];
    uint32_t screen_seq[GDS_MAX_CH];
    bool adc_signed;

    uint32_t freq_r40c;
    uint32_t freq_r410;
    uint32_t freq_r414;
    uint16_t acq_seq;
} GdsFpgaCoreState;

OBJECT_DECLARE_SIMPLE_TYPE(GdsFpgaCoreState, GDS1000B_FPGA_CORE)

static GdsFpgaCoreState *g_fpga_core;

static void update_freq_counter(GdsFpgaCoreState *s)
{
    double f = 0.0;
    for (int ch = 0; ch < GDS_MAX_CH; ++ch) {
        if (s->screen_valid[ch] && s->freq_hz[ch] > 0.1) {
            f = s->freq_hz[ch];
            break;
        }
    }
    if (f <= 0.1) {
        s->freq_r40c = 0;
        s->freq_r410 = 100000000U;
        s->freq_r414 = 0x3fffffffU;
        return;
    }
    if (f >= 10.0) {
        /* 0.1 s gate at 1 GHz clock: freq = (r40c * 1e9) / r410 */
        double edges = floor(f * 0.1 + 0.5);
        if (edges < 1.0) {
            edges = 1.0;
        }
        if (edges > 500000000.0) {
            edges = 500000000.0;
        }
        s->freq_r40c = (uint32_t)edges;
        s->freq_r410 = 100000000U;
    } else {
        double ticks = floor(1e9 / f + 0.5);
        if (ticks < 1.0) {
            ticks = 1.0;
        }
        if (ticks > 0x3fffffffU) {
            ticks = (double)0x3fffffffU;
        }
        s->freq_r40c = 1U;
        s->freq_r410 = (uint32_t)ticks;
    }
    double period_ticks = floor(1e9 / f + 0.5);
    if (period_ticks < 1.0) {
        period_ticks = 1.0;
    }
    if (period_ticks > 0x3fffffffU) {
        period_ticks = (double)0x3fffffffU;
    }
    s->freq_r414 = (uint32_t)period_ticks;
}

void gds1000b_fpga_sync_ddr(int ch)
{
    GdsFpgaCoreState *s = g_fpga_core;
    if (!s || ch < 0 || ch >= GDS_MAX_CH || !s->screen_valid[ch] || s->screen_len[ch] < 2) {
        return;
    }
    /*
     * 0x08000000..0x0fffffff (128 MiB) is dedicated acquisition DDR outside
     * Linux's 124 MiB lowmem (DTB sits at 0x03e00000). Populate 10,000 samples
     * (default 10K record) tiled across GDS_DDR_FILL_BYTES so both PL Ring DMA
     * (0x445a04) and direct /dev/mem mmap reads (0x44573c) see valid samples.
     */
    const size_t slen = s->screen_len[ch];
    const size_t record_len = 10000;
    uint8_t buf[GDS_DDR_FILL_BYTES];
    for (size_t i = 0; i < sizeof(buf); ++i) {
        double pos = ((double)(i % record_len) * (double)(slen - 1)) / (double)(record_len - 1);
        size_t idx = (size_t)pos;
        if (idx >= slen - 1) idx = slen - 1;
        double frac = pos - (double)idx;
        double v0 = (double)s->screen[ch][idx];
        double v1 = (idx + 1 < slen) ? (double)s->screen[ch][idx + 1] : v0;
        int code = (int)llround(v0 + (v1 - v0) * frac);
        if (code < 0) code = 0;
        if (code > 255) code = 255;
        buf[i] = s->adc_signed ? (uint8_t)((code - 128) & 0xff) : (uint8_t)code;
    }
    hwaddr base = GDS_DDR_BASE + ((hwaddr)ch * GDS_DDR_CH_STRIDE);
    address_space_write(&address_space_memory, base, MEMTXATTRS_UNSPECIFIED,
                        buf, sizeof(buf));
}

void gds1000b_fpga_set_screen(int ch, double freq_hz,
                              const uint8_t *samples, size_t count)
{
    GdsFpgaCoreState *s = g_fpga_core;
    if (!s || ch < 0 || ch >= GDS_MAX_CH || !samples || count < 2) {
        return;
    }
    if (count > GDS_MAX_SCREEN_SAMPLES) {
        count = GDS_MAX_SCREEN_SAMPLES;
    }
    memcpy(s->screen[ch], samples, count);
    s->screen_len[ch] = count;
    s->freq_hz[ch] = freq_hz;
    s->screen_valid[ch] = true;
    s->screen_seq[ch]++;
    s->acq_seq++;
    update_freq_counter(s);
    gds1000b_fpga_sync_ddr(ch);
}

bool gds1000b_fpga_get_screen(int ch, uint8_t *out_buf, size_t max_len,
                              size_t *out_len, double *out_freq_hz)
{
    GdsFpgaCoreState *s = g_fpga_core;
    if (!s || ch < 0 || ch >= GDS_MAX_CH || !s->screen_valid[ch]) {
        if (out_len) *out_len = 0;
        if (out_freq_hz) *out_freq_hz = 0.0;
        return false;
    }
    size_t n = s->screen_len[ch];
    if (out_buf && max_len > 0) {
        size_t cp = n < max_len ? n : max_len;
        memcpy(out_buf, s->screen[ch], cp);
        if (out_len) *out_len = cp;
    } else if (out_len) {
        *out_len = n;
    }
    if (out_freq_hz) {
        *out_freq_hz = s->freq_hz[ch];
    }
    return true;
}

uint32_t gds1000b_fpga_active_mask(void)
{
    GdsFpgaCoreState *s = g_fpga_core;
    if (!s) return 0;
    uint32_t m = 0;
    for (int ch = 0; ch < GDS_MAX_CH; ++ch) {
        if (s->screen_valid[ch]) {
            m |= (1U << ch);
        }
    }
    return m;
}

uint32_t gds1000b_fpga_screen_seq(int ch)
{
    GdsFpgaCoreState *s = g_fpga_core;
    if (!s || ch < 0 || ch >= GDS_MAX_CH) {
        return 0;
    }
    return s->screen_seq[ch];
}

uint32_t gds1000b_fpga_version(void)
{
    return g_fpga_core ? g_fpga_core->fpga1_ver : 43U;
}

void gds1000b_fpga_set_signed_adc(bool is_signed)
{
    if (!g_fpga_core) return;
    g_fpga_core->adc_signed = is_signed;
    for (int ch = 0; ch < GDS_MAX_CH; ++ch) {
        if (g_fpga_core->screen_valid[ch]) {
            g_fpga_core->screen_seq[ch]++;
            gds1000b_fpga_sync_ddr(ch);
        }
    }
}

bool gds1000b_fpga_is_signed_adc(void)
{
    return g_fpga_core ? g_fpga_core->adc_signed : true;
}

static uint64_t gds_fpga_read(void *opaque, hwaddr offset, unsigned size)
{
    GdsFpgaCoreState *s = opaque;

    switch (offset) {
    case 0x128:
        /* Trigger / acquisition status: bit 2 (0x0004) = Trig'd */
        return 0x0004;
    case 0x150:
        /* Trigger address offset in segment */
        return 0;
    case 0x198:
        /* Captured segment count (non-zero so firmware reads waveform) */
        return 1;
    case 0x19c:
        /* Current segment index */
        return 0;
    case 0x400:
        /* FPGA1 version(2K) */
        return s->fpga1_ver;
    case 0x404:
        return 1;
    case 0x408:
        /* Bits 0 & 2 must both be set (0x0005: FPGA ready + clock/PLL locked) */
        return 5;
    case 0x40c:
        return s->freq_r40c & 0x1fffffffU;
    case 0x410:
        return s->freq_r410 & 0x3fffffffU;
    case 0x414:
        return s->freq_r414 & 0x3fffffffU;
    default:
        break;
    }

    if (offset + size <= GDS_FPGA_SIZE) {
        uint64_t val = 0;
        memcpy(&val, &s->regs[offset], size);
        return val;
    }
    return 0;
}

static void gds_fpga_write(void *opaque, hwaddr offset, uint64_t value,
                           unsigned size)
{
    GdsFpgaCoreState *s = opaque;

    if (offset + size <= GDS_FPGA_SIZE) {
        memcpy(&s->regs[offset], &value, size);
    }

    if (offset == 0x224 || offset == 0x230) {
        s->acq_seq++;
    }
}

static const MemoryRegionOps gds_fpga_ops = {
    .read = gds_fpga_read,
    .write = gds_fpga_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
};

static void gds_fpga_realize(DeviceState *dev, Error **errp)
{
    GdsFpgaCoreState *s = GDS1000B_FPGA_CORE(dev);
    s->fpga1_ver = 43;
    s->adc_signed = false; /* uint8 (0..255, 128=0div, 25 codes/div) verified vs GDS-1202B V1.32 */
    memset(s->regs, 0, sizeof(s->regs));
    memset(s->screen_valid, 0, sizeof(s->screen_valid));
    memset(s->screen_seq, 0, sizeof(s->screen_seq));
    s->freq_r40c = 0;
    s->freq_r410 = 0;
    s->freq_r414 = 0;
    s->acq_seq = 1;

    memory_region_init_io(&s->iomem, OBJECT(dev), &gds_fpga_ops, s,
                          TYPE_GDS1000B_FPGA_CORE, GDS_FPGA_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
    g_fpga_core = s;
}

static void gds_fpga_class_init(ObjectClass *oc, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    dc->realize = gds_fpga_realize;
}

static const TypeInfo gds_fpga_info = {
    .name = TYPE_GDS1000B_FPGA_CORE,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(GdsFpgaCoreState),
    .class_init = gds_fpga_class_init,
};

static void gds_fpga_register_types(void)
{
    type_register_static(&gds_fpga_info);
}

type_init(gds_fpga_register_types)
