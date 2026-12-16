/*
 * Virtual IO-FPGA (0x7882FF00 .. 0x7882FFFF) + Host Control Bridge
 * for xilinx-zynq-gds1000b.
 *
 * Implements:
 *   - SPI master (+0x04 dev_id, +0x30 width, +0x34 clkdiv, +0x38 busy=0, +0x3c data, +0x40 CS)
 *   - FM25CL 8 KiB SPI FRAM (dev_id=9: WREN/WRDI/RDSR/WRSR/READ/WRITE)
 *   - LM95071 temperature sensor (dev_id=7 -> 0x1003 BE = 32 C)
 *   - GDS_LED shift register (dev_id=8 -> tracks front-panel LED state)
 *   - AD5207 (0..3), HMCAD1511 (4), ADF4360 (6), GDS1000B_FE (14)
 *   - Hardware channel count (+0x20 bit0 = 0 -> 2-ch GDS-1202B)
 *   - FPGA2 version (+0x50 -> 0x000c)
 *   - Front-panel keypad & rotary encoder FIFO (+0x10, ioctl 0x80044903)
 *   - Non-blocking CharBackend control channel (STATUS, FRAME, KEY, ENC, SCREEN, SHM, ADCMODE)
 */
#include "qemu/osdep.h"
#include "hw/sysbus.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "chardev/char-fe.h"
#include "qom/object.h"
#include "gds1000b_vm.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GDS_IOFPGA_SIZE    0x100
#define FRAM_SIZE          32768
#define KEY_FIFO_CAP       128
#define CTL_LINE_MAX       16384

typedef struct GdsIoFpgaState {
    SysBusDevice parent_obj;
    MemoryRegion iomem;
    CharBackend chr;

    uint32_t regs[GDS_IOFPGA_SIZE / 4];

    /* SPI master state */
    uint32_t spi_dev_id;
    uint32_t spi_width_m1;
    uint32_t spi_clkdiv;
    uint32_t spi_cs;
    uint32_t spi_rx;

    /* FM25CL 8 KiB FRAM (dev_id == 9) */
    uint8_t  fram[FRAM_SIZE];
    uint8_t  fram_sr;
    uint8_t  fram_cmd;
    int      fram_phase;
    uint16_t fram_addr;

    /* LED & telemetry */
    uint32_t led_state;
    uint32_t fpga2_ver;

    /* Keypad / encoder FIFO read via +0x10 */
    uint32_t key_fifo[KEY_FIFO_CAP];
    int      key_head;
    int      key_tail;
    uint64_t key_reads;

    /* Host control line buffer */
    char     ctl_buf[CTL_LINE_MAX];
    size_t   ctl_len;
} GdsIoFpgaState;

OBJECT_DECLARE_SIMPLE_TYPE(GdsIoFpgaState, GDS1000B_IOFPGA)

static void fifo_push(GdsIoFpgaState *s, uint32_t word)
{
    int next = (s->key_tail + 1) % KEY_FIFO_CAP;
    if (next == s->key_head) {
        /* Drop oldest if full */
        s->key_head = (s->key_head + 1) % KEY_FIFO_CAP;
    }
    s->key_fifo[s->key_tail] = word;
    s->key_tail = next;
}

static uint32_t fifo_pop(GdsIoFpgaState *s)
{
    if (s->key_head == s->key_tail) {
        return 0;
    }
    uint32_t v = s->key_fifo[s->key_head];
    s->key_head = (s->key_head + 1) % KEY_FIFO_CAP;
    return v;
}

static void ctl_reply(GdsIoFpgaState *s, const char *line)
{
    if (!qemu_chr_fe_backend_connected(&s->chr)) {
        return;
    }
    qemu_chr_fe_write_all(&s->chr, (const uint8_t *)line, (int)strlen(line));
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void handle_ctl_line(GdsIoFpgaState *s, char *line)
{
    while (*line && (*line == ' ' || *line == '\t' || *line == '\r' || *line == '\n')) {
        line++;
    }
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n' || line[len - 1] == ' ')) {
        line[--len] = '\0';
    }
    if (len == 0) {
        return;
    }

    if (strcmp(line, "STATUS") == 0) {
        uint32_t lcdc_en = 0, l0 = 0, l1 = 0, l2 = 0;
        uint64_t dma_cnt = 0;
        const char *shm = "";
        gds1000b_lcdc_get_status(&lcdc_en, &l0, &l1, &l2, &dma_cnt, &shm);
        char resp[512];
        snprintf(resp, sizeof(resp),
                 "{\"ok\":true,\"fpga1_ver\":%u,\"fpga2_ver\":%u,"
                 "\"lcdc_enable\":%u,\"ch_disp_mask\":%u,\"layer0\":\"0x%08x\",\"layer1\":\"0x%08x\",\"layer2\":\"0x%08x\","
                 "\"led\":%u,\"dma_count\":%" PRIu64 ",\"key_reads\":%" PRIu64 ","
                 "\"screen_mask\":%u,\"adc_signed\":%s,\"shm\":\"%s\"}\n",
                 gds1000b_fpga_version(), s->fpga2_ver,
                 lcdc_en, gds1000b_lcdc_ch_disp_mask(), l0, l1, l2,
                 s->led_state, dma_cnt, s->key_reads,
                 gds1000b_fpga_active_mask(),
                 gds1000b_fpga_is_signed_adc() ? "true" : "false",
                 shm ? shm : "");
        ctl_reply(s, resp);
        return;
    }

    if (strcmp(line, "FRAME") == 0) {
        uint64_t seq = gds1000b_lcdc_render_frame();
        char resp[64];
        snprintf(resp, sizeof(resp), "OK %" PRIu64 "\n", seq);
        ctl_reply(s, resp);
        return;
    }

    if (strncmp(line, "SHM ", 4) == 0) {
        gds1000b_lcdc_set_shm_name(line + 4);
        ctl_reply(s, "OK\n");
        return;
    }

    if (strncmp(line, "OVERLAY ", 8) == 0) {
        gds1000b_lcdc_set_waveform_overlay(atoi(line + 8) != 0);
        ctl_reply(s, "OK\n");
        return;
    }

    if (strncmp(line, "ADCMODE ", 8) == 0) {
        gds1000b_fpga_set_signed_adc(strcmp(line + 8, "signed") == 0 || atoi(line + 8) != 0);
        ctl_reply(s, "OK\n");
        return;
    }

    if (strcmp(line, "KEYCLEAR") == 0) {
        s->key_head = 0;
        s->key_tail = 0;
        ctl_reply(s, "OK\n");
        return;
    }

    if (strncmp(line, "KEY ", 4) == 0) {
        unsigned raw = (unsigned)strtoul(line + 4, NULL, 0);
        fifo_push(s, raw & 0x7fU);
        ctl_reply(s, "OK\n");
        return;
    }

    if (strncmp(line, "ENCRAW ", 7) == 0) {
        uint32_t word = (uint32_t)strtoul(line + 7, NULL, 0);
        fifo_push(s, word);
        ctl_reply(s, "OK\n");
        return;
    }

    if (strncmp(line, "ENC ", 4) == 0) {
        int enc_id = 0, dir = 1, steps = 1;
        if (sscanf(line + 4, "%d %d %d", &enc_id, &dir, &steps) >= 2) {
            if (steps < 1) steps = 1;
            if (steps > 64) steps = 64;
            /*
             * gds1000b unpacks +0x10 (0x3fb27c..0x3fb340):
             *   raw_id  = (val >> 8) & 0x1f;   enc_id = raw_id >> 1;
             *   raw_val = (val >> 16) & 0xff;
             *   if (raw_id & 1): delta = (raw_val - 0x80) & 0xff
             *   else:            delta = (0x80 - raw_val) & 0xff
             * Emit one tick per step so firmware state machine tracks smoothly.
             */
            uint32_t raw_id = (((uint32_t)enc_id & 0x0fU) << 1) | 1U;
            uint32_t raw_val = (dir != 0) ? 0x7fU : 0x81U;
            uint32_t word = (raw_id << 8) | (raw_val << 16);
            for (int i = 0; i < steps; ++i) {
                fifo_push(s, word);
            }
            ctl_reply(s, "OK\n");
        } else {
            ctl_reply(s, "ERR bad_enc\n");
        }
        return;
    }

    if (strncmp(line, "SCREEN ", 7) == 0 || strncmp(line, "SAMPLES ", 8) == 0) {
        const char *p = (line[0] == 'S' && line[1] == 'C') ? (line + 7) : (line + 8);
        char *end1 = NULL;
        long ch = strtol(p, &end1, 10);
        if (!end1 || end1 == p || ch < 0 || ch >= GDS_MAX_CH) {
            ctl_reply(s, "ERR bad_ch\n");
            return;
        }
        char *end2 = NULL;
        double freq = strtod(end1, &end2);
        if (!end2 || end2 == end1) {
            ctl_reply(s, "ERR bad_freq\n");
            return;
        }
        while (*end2 == ' ' || *end2 == '\t') {
            end2++;
        }
        uint8_t samples[GDS_MAX_SCREEN_SAMPLES];
        size_t n = 0;
        while (end2[0] && end2[1] && n < GDS_MAX_SCREEN_SAMPLES) {
            int hi = hex_nibble(end2[0]);
            int lo = hex_nibble(end2[1]);
            if (hi < 0 || lo < 0) {
                break;
            }
            samples[n++] = (uint8_t)((hi << 4) | lo);
            end2 += 2;
        }
        if (n >= 2) {
            gds1000b_fpga_set_screen((int)ch, freq, samples, n);
            ctl_reply(s, "OK\n");
        } else {
            ctl_reply(s, "ERR bad_samples\n");
        }
        return;
    }

    ctl_reply(s, "ERR unknown_cmd\n");
}

static int ctl_can_receive(void *opaque)
{
    GdsIoFpgaState *s = opaque;
    return (int)(CTL_LINE_MAX - 1 - s->ctl_len);
}

static void ctl_receive(void *opaque, const uint8_t *buf, int size)
{
    GdsIoFpgaState *s = opaque;
    for (int i = 0; i < size; ++i) {
        char c = (char)buf[i];
        if (c == '\n') {
            s->ctl_buf[s->ctl_len] = '\0';
            handle_ctl_line(s, s->ctl_buf);
            s->ctl_len = 0;
        } else if (s->ctl_len + 1 < CTL_LINE_MAX) {
            s->ctl_buf[s->ctl_len++] = c;
        } else {
            s->ctl_len = 0;
        }
    }
}

static void ctl_event(void *opaque, QEMUChrEvent event)
{
    GdsIoFpgaState *s = opaque;
    if (event == CHR_EVENT_OPENED || event == CHR_EVENT_CLOSED) {
        s->ctl_len = 0;
    }
}

/* FM25CL 8 KiB SPI FRAM byte exchange */
static uint8_t fram_xfer_byte(GdsIoFpgaState *s, uint8_t tx)
{
    if (s->fram_phase == 0) {
        s->fram_cmd = tx;
        switch (tx) {
        case 0x06: /* WREN */
            s->fram_sr |= 0x02;
            s->fram_phase = 10;
            return 0;
        case 0x04: /* WRDI */
            s->fram_sr &= (uint8_t)~0x02;
            s->fram_phase = 10;
            return 0;
        case 0x05: /* RDSR */
            s->fram_phase = 1;
            return 0;
        case 0x01: /* WRSR */
            s->fram_phase = 2;
            return 0;
        case 0x03: /* READ */
        case 0x02: /* WRITE */
            s->fram_phase = 3;
            s->fram_addr = 0;
            return 0;
        default:
            s->fram_phase = 10;
            return 0;
        }
    }

    switch (s->fram_phase) {
    case 1: /* RDSR data */
        return s->fram_sr;
    case 2: /* WRSR data */
        if (s->fram_sr & 0x02) {
            s->fram_sr = (uint8_t)((tx & 0x8cU) | (s->fram_sr & 0x02U));
        }
        s->fram_phase = 10;
        return 0;
    case 3: /* Address high byte */
        s->fram_addr = (uint16_t)(tx << 8);
        s->fram_phase = 4;
        return 0;
    case 4: /* Address low byte */
        s->fram_addr = (uint16_t)((s->fram_addr | tx) & (FRAM_SIZE - 1));
        s->fram_phase = 5;
        return 0;
    case 5: { /* Sequential READ or WRITE */
        uint16_t a = s->fram_addr & (FRAM_SIZE - 1);
        s->fram_addr = (uint16_t)((a + 1) & (FRAM_SIZE - 1));
        if (s->fram_cmd == 0x03) {
            return s->fram[a];
        } else if (s->fram_cmd == 0x02 && (s->fram_sr & 0x02)) {
            s->fram[a] = tx;
            return 0;
        }
        return 0;
    }
    default:
        return 0;
    }
}

static void spi_handle_tx(GdsIoFpgaState *s, uint32_t val)
{
    uint32_t bits = s->spi_width_m1 + 1U;
    uint32_t nbytes = (bits + 7U) / 8U;
    if (nbytes < 1U) nbytes = 1U;
    if (nbytes > 4U) nbytes = 4U;

    switch (s->spi_dev_id) {
    case 7: /* LM95071 temperature sensor -> 32.0 C (0x1003 BE) */
        s->spi_rx = (nbytes >= 2) ? 0x1003U : 0x10U;
        break;
    case 8: /* GDS_LED */
        s->led_state = val;
        s->spi_rx = 0;
        break;
    case 9: { /* FM25CL FRAM */
        uint32_t rx = 0;
        for (uint32_t i = 0; i < nbytes; ++i) {
            uint8_t shift = (uint8_t)((nbytes - 1U - i) * 8U);
            uint8_t tx_b = (uint8_t)((val >> shift) & 0xffU);
            uint8_t rx_b = fram_xfer_byte(s, tx_b);
            rx = (rx << 8) | rx_b;
        }
        s->spi_rx = rx;
        break;
    }
    default:
        s->spi_rx = 0;
        break;
    }
}

static uint64_t gds_iofpga_read(void *opaque, hwaddr offset, unsigned size)
{
    GdsIoFpgaState *s = opaque;

    switch (offset) {
    case 0x04: return s->spi_dev_id;
    case 0x10:
        s->key_reads++;
        return fifo_pop(s);
    case 0x20:
        /* Bit 0 == 0 => 2-channel model (GDS-1202B) */
        return 0;
    case 0x2c: return 0;
    case 0x30: return s->spi_width_m1;
    case 0x34: return s->spi_clkdiv;
    case 0x38: return 0; /* SPI busy = 0 */
    case 0x3c: return s->spi_rx;
    case 0x40: return s->spi_cs;
    case 0x50: return s->fpga2_ver;
    default:
        break;
    }

    if ((offset / 4) < ARRAY_SIZE(s->regs)) {
        return s->regs[offset / 4];
    }
    return 0;
}

static void gds_iofpga_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    GdsIoFpgaState *s = opaque;
    uint32_t v = (uint32_t)value;

    if ((offset / 4) < ARRAY_SIZE(s->regs)) {
        s->regs[offset / 4] = v;
    }

    switch (offset) {
    case 0x04:
        s->spi_dev_id = v;
        break;
    case 0x30:
        s->spi_width_m1 = v & 0x1fU;
        break;
    case 0x34:
        s->spi_clkdiv = v;
        break;
    case 0x3c:
        spi_handle_tx(s, v);
        break;
    case 0x40:
        s->spi_cs = v;
        if (v != 0) {
            /* CS deasserted: finish SPI transaction */
            if (s->spi_dev_id == 9 && s->fram_cmd == 0x02) {
                /* FM25CL auto-clears WEL after WRITE completes */
                s->fram_sr &= (uint8_t)~0x02;
            }
            s->fram_phase = 0;
        } else {
            /* CS asserted: start new transaction */
            s->fram_phase = 0;
        }
        break;
    default:
        break;
    }
}

static const MemoryRegionOps gds_iofpga_ops = {
    .read = gds_iofpga_read,
    .write = gds_iofpga_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
};

static const Property gds_iofpga_props[] = {
    DEFINE_PROP_CHR("chardev", GdsIoFpgaState, chr),
};

static void gds_iofpga_realize(DeviceState *dev, Error **errp)
{
    GdsIoFpgaState *s = GDS1000B_IOFPGA(dev);
    memset(s->regs, 0, sizeof(s->regs));
    memset(s->fram, 0, sizeof(s->fram));
    s->spi_dev_id = 0;
    s->spi_width_m1 = 7;
    s->spi_clkdiv = 0;
    s->spi_cs = 1;
    s->spi_rx = 0;
    s->fram_sr = 0;
    s->fram_cmd = 0;
    s->fram_phase = 0;
    s->fram_addr = 0;
    s->led_state = 0;
    s->fpga2_ver = 0x000c;
    s->key_head = 0;
    s->key_tail = 0;
    s->key_reads = 0;
    s->ctl_len = 0;

    memory_region_init_io(&s->iomem, OBJECT(dev), &gds_iofpga_ops, s,
                          TYPE_GDS1000B_IOFPGA, GDS_IOFPGA_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);

    qemu_chr_fe_set_handlers(&s->chr, ctl_can_receive, ctl_receive,
                             ctl_event, NULL, s, NULL, true);
}

static void gds_iofpga_class_init(ObjectClass *oc, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    dc->realize = gds_iofpga_realize;
    device_class_set_props(dc, gds_iofpga_props);
}

static const TypeInfo gds_iofpga_info = {
    .name = TYPE_GDS1000B_IOFPGA,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(GdsIoFpgaState),
    .class_init = gds_iofpga_class_init,
};

static void gds_iofpga_register_types(void)
{
    type_register_static(&gds_iofpga_info);
}

type_init(gds_iofpga_register_types)
