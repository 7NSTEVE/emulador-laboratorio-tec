/*
 * Virtual tinySA Ultra / tinySA4 (STM32F303CCT6 Cortex-M4F + ST7796S 480x320 RGB565 LCD
 * + Virtual Si4432 / MAX2871 / PE4302 RF Front-End fed by bench FFT SPECTRUM table
 * + STM32 USB-FS CDC Serial Shell + Win32 Shared Memory Framebuffer).
 *
 * Boots the unmodified official Erik Kaashoek tinySA4 binary natively on Windows x64
 * inside qemu-system-arm.exe (-M tinysa-ultra). Zero WSL2, zero Python runtime.
 */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "exec/address-spaces.h"
#include "exec/memory.h"
#include "hw/arm/armv7m.h"
#include "hw/arm/boot.h"
#include "target/arm/cpu.h"
#include "hw/boards.h"
#include "hw/irq.h"
#include "hw/loader.h"
#include "hw/qdev-clock.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "hw/sysbus.h"
#include "chardev/char.h"
#include "chardev/char-fe.h"
#include "qemu/timer.h"
#include "qom/object.h"
#include "system/system.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define SA_FLASH_BASE      0x08000000ULL
#define SA_FLASH_SIZE      (256 * 1024)
#define SA_SRAM_BASE       0x20000000ULL
#define SA_SRAM_SIZE       (40 * 1024)
#define SA_CCM_BASE        0x10000000ULL
#define SA_CCM_SIZE        (8 * 1024)
#define SA_SYSMEM_BASE     0x1FFFF000ULL
#define SA_SYSMEM_SIZE     (4 * 1024)

#define SA_SYSCLK_HZ       72000000ULL
#define SA_LCD_W           480
#define SA_LCD_H           320
#define SA_LCD_PIXELS      (SA_LCD_W * SA_LCD_H)
#define SA_LCD_RGB_BYTES   (SA_LCD_PIXELS * 3)
#define SA_MAX_SPEC_PTS    512

#define IRQ_TIM2           28
#define IRQ_TIM3           29
#define IRQ_USB1_LP_REMAP  75
#define IRQ_USB1_LP_ORIG   20

#define EPR_EA_MASK        0x000Fu
#define EPR_STAT_TX_MASK   0x0030u
#define EPR_STAT_TX_NAK    0x0020u
#define EPR_STAT_TX_VALID  0x0030u
#define EPR_DTOG_TX        0x0040u
#define EPR_CTR_TX         0x0080u
#define EPR_EP_KIND        0x0100u
#define EPR_EP_TYPE_MASK   0x0600u
#define EPR_SETUP          0x0800u
#define EPR_STAT_RX_MASK   0x3000u
#define EPR_STAT_RX_NAK    0x2000u
#define EPR_STAT_RX_VALID  0x3000u
#define EPR_DTOG_RX        0x4000u
#define EPR_CTR_RX         0x8000u

#define ISTR_DIR           0x0010u
#define ISTR_SOF           0x0200u
#define ISTR_RESET         0x0400u
#define ISTR_CTR           0x8000u
#define CNTR_FRES          0x0001u
#define CNTR_PDWN          0x0002u
#define CNTR_SOFM          0x0200u
#define CNTR_RESETM        0x0400u
#define CNTR_CTRM          0x8000u

#define TYPE_TINYSA_ULTRA_SOC "tinysa-ultra-soc"
typedef struct TinySaSocState TinySaSocState;
OBJECT_DECLARE_SIMPLE_TYPE(TinySaSocState, TINYSA_ULTRA_SOC)

struct TinySaSocState {
    SysBusDevice parent_obj;

    ARMv7MState armv7m;
    Clock *sysclk;
    Clock *refclk;

    MemoryRegion flash;
    MemoryRegion flash_alias;
    MemoryRegion sram;
    MemoryRegion ccm;
    MemoryRegion sysmem;

    MemoryRegion mmio_rcc;
    MemoryRegion mmio_flash_ctrl;
    MemoryRegion mmio_pwr;
    MemoryRegion mmio_rtc;
    MemoryRegion mmio_wwdg;
    MemoryRegion mmio_iwdg;
    MemoryRegion mmio_syscfg;
    MemoryRegion mmio_exti;
    MemoryRegion mmio_dac;
    MemoryRegion mmio_gpio;
    MemoryRegion mmio_adc;
    MemoryRegion mmio_tim1;
    MemoryRegion mmio_tim2;
    MemoryRegion mmio_tim3;
    MemoryRegion mmio_tim4;
    MemoryRegion mmio_tim8;
    MemoryRegion mmio_tim15;
    MemoryRegion mmio_tim17;
    MemoryRegion mmio_spi1;
    MemoryRegion mmio_spi2;
    MemoryRegion mmio_spi3;
    MemoryRegion mmio_i2c1;
    MemoryRegion mmio_dma1;
    MemoryRegion mmio_dma2;
    MemoryRegion mmio_usb;
    MemoryRegion mmio_usb_pma;
    MemoryRegion mmio_usart1;
    MemoryRegion mmio_dbgmcu;
    MemoryRegion mmio_dwt;
    uint32_t dwt_ctrl;
    uint32_t dwt_bias;

    uint32_t rcc_regs[16];
    uint32_t flash_regs[16];
    uint32_t pwr_regs[4];
    uint32_t rtc_regs[32];
    uint32_t wwdg_regs[4];
    uint32_t iwdg_regs[4];
    uint32_t syscfg_regs[16];
    uint32_t exti_regs[16];
    uint32_t dac_regs[16];
    uint32_t dbgmcu_regs[8];
    uint32_t tim1_regs[24];
    uint32_t tim2_regs[24];
    uint32_t tim3_regs[24];
    uint32_t tim4_regs[24];
    uint32_t tim8_regs[24];
    uint32_t tim15_regs[24];
    uint32_t tim17_regs[24];
    uint32_t dma2_regs[32];

    uint32_t gpio_regs[6][12];
    uint16_t gpio_ext_idr[6];
    uint32_t adc_regs[2][32];
    uint32_t adc_common[4];
    bool     touch_pressed;
    int      touch_x;
    int      touch_y;

    QEMUTimer *tim2_timer;
    int64_t  tim2_base_ns;

    /* SPI1 + ST7796S 480x320 RGB565 LCD */
    uint32_t spi1_regs[8];
    bool     spi1_rx_ready;
    uint8_t  lcd_cmd;
    uint8_t  lcd_param[8];
    int      lcd_param_idx;
    uint16_t lcd_x0, lcd_x1, lcd_y0, lcd_y1;
    uint16_t lcd_cur_x, lcd_cur_y;
    bool     lcd_has_hi;
    uint8_t  lcd_hi_byte;
    uint64_t lcd_pixel_writes;
    uint64_t lcd_frame_seq;
    uint16_t lcd_fb[SA_LCD_PIXELS];
    uint8_t  lcd_rgb[SA_LCD_RGB_BYTES];
    bool     lcd_ramrd_dummy;

    /* Win32 SHM framebuffer (480x320x3 RGB888) */
    char     shm_name[128];
    uint8_t *shm_ptr;
#ifdef _WIN32
    HANDLE   shm_handle;
#endif

    /* Virtual RF Front-End: Si4432 / MAX2871 / PE4302 + bench FFT SPECTRUM table */
    uint32_t spi2_regs[8];
    uint32_t spi3_regs[8];
    uint32_t i2c1_regs[12];
    uint8_t  si4432_regs[128];
    uint8_t  si4432_addr;
    bool     si4432_expect_data;
    double   tuned_freq_hz;
    double   pe4302_atten_db;
    double   noise_floor_dbm;
    int      spec_n;
    double   spec_f[SA_MAX_SPEC_PTS];
    double   spec_dbm[SA_MAX_SPEC_PTS];

    /* DMA1 */
    uint32_t dma1_isr;
    struct {
        uint32_t ccr;
        uint32_t cndtr;
        uint32_t cpar;
        uint32_t cmar;
    } dma1_ch[7];

    /* USB-FS + PMA */
    uint16_t usb_epr[8];
    uint16_t usb_cntr;
    uint16_t usb_istr;
    uint16_t usb_fnr;
    uint16_t usb_daddr;
    uint16_t usb_btable;
    uint16_t usb_pma[256];
    int      usb_enum_step;
    QEMUTimer *usb_timer;
    QEMUTimer *usb_sof_timer;

    CharBackend cdc_chr;
    uint8_t  cdc_rx_q[4096];
    int      cdc_rx_head;
    int      cdc_rx_tail;

    CharBackend ctl_chr;
    char     ctl_buf[32768];
    size_t   ctl_len;

    uint32_t usart1_regs[12];
};

static qemu_irq sa_irq(TinySaSocState *s, int n)
{
    return qdev_get_gpio_in(DEVICE(&s->armv7m), n);
}

static void sa_close_shm(TinySaSocState *s)
{
#ifdef _WIN32
    if (s->shm_ptr) { UnmapViewOfFile(s->shm_ptr); s->shm_ptr = NULL; }
    if (s->shm_handle) { CloseHandle(s->shm_handle); s->shm_handle = NULL; }
#else
    s->shm_ptr = NULL;
#endif
}

static bool sa_ensure_shm(TinySaSocState *s)
{
    if (s->shm_ptr) return true;
    if (!s->shm_name[0]) return false;
#ifdef _WIN32
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                  0, (DWORD)SA_LCD_RGB_BYTES, s->shm_name);
    if (!h) return false;
    void *p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, SA_LCD_RGB_BYTES);
    if (!p) { CloseHandle(h); return false; }
    s->shm_handle = h;
    s->shm_ptr = (uint8_t *)p;
    return true;
#else
    return false;
#endif
}

static void sa_flush_lcd_to_shm(TinySaSocState *s)
{
    for (int i = 0; i < SA_LCD_PIXELS; ++i) {
        uint16_t px = s->lcd_fb[i];
        uint8_t r5 = (uint8_t)((px >> 11) & 0x1Fu);
        uint8_t g6 = (uint8_t)((px >> 5) & 0x3Fu);
        uint8_t b5 = (uint8_t)(px & 0x1Fu);
        s->lcd_rgb[i * 3 + 0] = (uint8_t)((r5 << 3) | (r5 >> 2));
        s->lcd_rgb[i * 3 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
        s->lcd_rgb[i * 3 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
    }
    if (sa_ensure_shm(s)) {
        memcpy(s->shm_ptr, s->lcd_rgb, SA_LCD_RGB_BYTES);
    }
    s->lcd_frame_seq++;
}

static uint8_t sa_eval_rssi(const TinySaSocState *s, double freq_hz)
{
    double dbm = s->noise_floor_dbm;
    if (s->spec_n > 0) {
        int n = s->spec_n;
        if (freq_hz <= s->spec_f[0] || n == 1) {
            dbm = s->spec_dbm[0];
        } else if (freq_hz >= s->spec_f[n - 1]) {
            dbm = s->spec_dbm[n - 1];
        } else {
            int lo = 0, hi = n - 1;
            while (hi - lo > 1) {
                int mid = (lo + hi) >> 1;
                if (s->spec_f[mid] <= freq_hz) lo = mid;
                else hi = mid;
            }
            double df = s->spec_f[hi] - s->spec_f[lo];
            double a = (df > 1e-9) ? ((freq_hz - s->spec_f[lo]) / df) : 0.0;
            dbm = s->spec_dbm[lo] + a * (s->spec_dbm[hi] - s->spec_dbm[lo]);
        }
    }
    dbm -= s->pe4302_atten_db;
    /* Si4432 RSSI register 0x26 linear approximation: ~0.5 dB/LSB above -120 dBm */
    double code = (dbm + 120.0) * 1.9;
    if (code < 0.0) code = 0.0;
    if (code > 255.0) code = 255.0;
    return (uint8_t)lrint(code);
}

static void sa_st7796s_write_px(TinySaSocState *s, uint16_t rgb565)
{
    if (s->lcd_cur_x < SA_LCD_W && s->lcd_cur_y < SA_LCD_H) {
        s->lcd_fb[s->lcd_cur_y * SA_LCD_W + s->lcd_cur_x] = rgb565;
        s->lcd_pixel_writes++;
    }
    if (s->lcd_cur_x >= s->lcd_x1) {
        s->lcd_cur_x = s->lcd_x0;
        if (s->lcd_cur_y >= s->lcd_y1) s->lcd_cur_y = s->lcd_y0;
        else s->lcd_cur_y++;
    } else {
        s->lcd_cur_x++;
    }
}

static uint16_t sa_st7796s_read_px(TinySaSocState *s)
{
    uint16_t px = 0;
    if (s->lcd_cur_x < SA_LCD_W && s->lcd_cur_y < SA_LCD_H) {
        px = s->lcd_fb[s->lcd_cur_y * SA_LCD_W + s->lcd_cur_x];
    }
    if (s->lcd_cur_x >= s->lcd_x1) {
        s->lcd_cur_x = s->lcd_x0;
        if (s->lcd_cur_y >= s->lcd_y1) s->lcd_cur_y = s->lcd_y0;
        else s->lcd_cur_y++;
    } else {
        s->lcd_cur_x++;
    }
    return px;
}

static void sa_st7796s_spi_byte(TinySaSocState *s, uint8_t b)
{
    uint32_t gpiob_odr = s->gpio_regs[1][5];
    if (gpiob_odr & (1u << 11)) return;           /* PB11: LCD_CS active-low */
    bool is_data = (gpiob_odr & (1u << 10)) != 0; /* PB10: LCD_DC (0=cmd, 1=data) */
    if (!is_data) {
        s->lcd_cmd = b;
        s->lcd_param_idx = 0;
        s->lcd_has_hi = false;
        if (b == 0x2Cu || b == 0x2Eu) {
            s->lcd_cur_x = s->lcd_x0;
            s->lcd_cur_y = s->lcd_y0;
            s->lcd_ramrd_dummy = true;
        }
        return;
    }
    if (s->lcd_cmd == 0x2Au) {
        if (s->lcd_param_idx < 4) s->lcd_param[s->lcd_param_idx++] = b;
        if (s->lcd_param_idx == 4) {
            s->lcd_x0 = (uint16_t)((s->lcd_param[0] << 8) | s->lcd_param[1]);
            s->lcd_x1 = (uint16_t)((s->lcd_param[2] << 8) | s->lcd_param[3]);
            if (s->lcd_x1 >= SA_LCD_W) s->lcd_x1 = SA_LCD_W - 1;
            if (s->lcd_x0 > s->lcd_x1) s->lcd_x0 = s->lcd_x1;
            s->lcd_cur_x = s->lcd_x0;
        }
    } else if (s->lcd_cmd == 0x2Bu) {
        if (s->lcd_param_idx < 4) s->lcd_param[s->lcd_param_idx++] = b;
        if (s->lcd_param_idx == 4) {
            s->lcd_y0 = (uint16_t)((s->lcd_param[0] << 8) | s->lcd_param[1]);
            s->lcd_y1 = (uint16_t)((s->lcd_param[2] << 8) | s->lcd_param[3]);
            if (s->lcd_y1 >= SA_LCD_H) s->lcd_y1 = SA_LCD_H - 1;
            if (s->lcd_y0 > s->lcd_y1) s->lcd_y0 = s->lcd_y1;
            s->lcd_cur_y = s->lcd_y0;
        }
    } else if (s->lcd_cmd == 0x2Cu) {
        if (!s->lcd_has_hi) {
            s->lcd_hi_byte = b;
            s->lcd_has_hi = true;
        } else {
            uint16_t px = (uint16_t)(((uint16_t)s->lcd_hi_byte << 8) | b);
            s->lcd_has_hi = false;
            sa_st7796s_write_px(s, px);
        }
    }
}

/* USB-FS CDC Shell (identical STM32F303 USBv1 protocol as NanoVNA-H4) */
static int sa_usb_irq_num(const TinySaSocState *s)
{
    return (s->syscfg_regs[0] & (1u << 5)) ? IRQ_USB1_LP_REMAP : IRQ_USB1_LP_ORIG;
}

static void sa_usb_update_irq(TinySaSocState *s)
{
    s->usb_istr &= ~(ISTR_CTR | ISTR_DIR | 0x0Fu);
    for (int ep = 0; ep < 8; ++ep) {
        if (s->usb_epr[ep] & EPR_CTR_RX) { s->usb_istr |= ISTR_CTR | ISTR_DIR | (uint16_t)ep; break; }
        if (s->usb_epr[ep] & EPR_CTR_TX) { s->usb_istr |= ISTR_CTR | (uint16_t)ep; break; }
    }
    bool pending = ((s->usb_istr & ISTR_CTR) && (s->usb_cntr & CNTR_CTRM)) ||
                   ((s->usb_istr & ISTR_SOF) && (s->usb_cntr & CNTR_SOFM)) ||
                   ((s->usb_istr & ISTR_RESET) && (s->usb_cntr & CNTR_RESETM));
    qemu_set_irq(sa_irq(s, sa_usb_irq_num(s)), pending ? 1 : 0);
}

static void sa_usb_sof_tick(void *opaque)
{
    TinySaSocState *s = opaque;
    if (s->usb_enum_step != 3 || (s->usb_cntr & (CNTR_FRES | CNTR_PDWN)) != 0) return;
    s->usb_fnr = (uint16_t)((s->usb_fnr + 1u) & 0x07FFu);
    if (s->usb_cntr & CNTR_SOFM) {
        s->usb_istr |= ISTR_SOF;
        sa_usb_update_irq(s);
    }
    timer_mod(s->usb_sof_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 2000000LL);
}

static void sa_usb_pma_write_bytes(TinySaSocState *s, uint16_t pma_off, const uint8_t *src, size_t len)
{
    for (size_t i = 0; i < len; i += 2) {
        uint16_t hw = src[i];
        if (i + 1 < len) hw |= (uint16_t)((uint16_t)src[i + 1] << 8);
        size_t idx = (pma_off + i) >> 1;
        if (idx < 256) s->usb_pma[idx] = hw;
    }
}

static void sa_usb_pma_read_bytes(const TinySaSocState *s, uint16_t pma_off, uint8_t *dst, size_t len)
{
    for (size_t i = 0; i < len; i += 2) {
        size_t idx = (pma_off + i) >> 1;
        uint16_t hw = (idx < 256) ? s->usb_pma[idx] : 0;
        dst[i] = (uint8_t)(hw & 0xFFu);
        if (i + 1 < len) dst[i + 1] = (uint8_t)((hw >> 8) & 0xFFu);
    }
}

static void sa_usb_inject_setup(TinySaSocState *s, const uint8_t setup8[8])
{
    uint16_t btable_idx = (s->usb_btable >> 1);
    uint16_t rx_addr = s->usb_pma[(btable_idx + 2) & 0xFFu];
    sa_usb_pma_write_bytes(s, rx_addr, setup8, 8);
    s->usb_pma[(btable_idx + 3) & 0xFFu] = (uint16_t)((s->usb_pma[(btable_idx + 3) & 0xFFu] & ~0x03FFu) | 8u);
    s->usb_epr[0] = (uint16_t)((s->usb_epr[0] & ~EPR_STAT_RX_MASK) | EPR_STAT_RX_NAK | EPR_SETUP | EPR_CTR_RX);
    sa_usb_update_irq(s);
}

static void sa_usb_try_pump_cdc_rx(TinySaSocState *s)
{
    if (s->usb_enum_step != 3 || s->cdc_rx_head == s->cdc_rx_tail) return;
    if ((s->usb_epr[1] & EPR_STAT_RX_MASK) != EPR_STAT_RX_VALID || (s->usb_epr[1] & EPR_CTR_RX)) return;
    uint8_t pkt[64];
    size_t n = 0;
    while (n < sizeof(pkt) && s->cdc_rx_head != s->cdc_rx_tail) {
        pkt[n++] = s->cdc_rx_q[s->cdc_rx_head];
        s->cdc_rx_head = (s->cdc_rx_head + 1) % (int)sizeof(s->cdc_rx_q);
    }
    uint16_t btable_idx = (uint16_t)((s->usb_btable >> 1) + 4u);
    uint16_t rx_addr = s->usb_pma[(btable_idx + 2) & 0xFFu];
    sa_usb_pma_write_bytes(s, rx_addr, pkt, n);
    s->usb_pma[(btable_idx + 3) & 0xFFu] =
        (uint16_t)((s->usb_pma[(btable_idx + 3) & 0xFFu] & ~0x03FFu) | (n & 0x03FFu));
    s->usb_epr[1] = (uint16_t)((s->usb_epr[1] & ~(EPR_STAT_RX_MASK | EPR_SETUP)) | EPR_STAT_RX_NAK | EPR_CTR_RX);
    sa_usb_update_irq(s);
}

static void sa_usb_service(void *opaque)
{
    TinySaSocState *s = opaque;
    if ((s->usb_cntr & (CNTR_FRES | CNTR_PDWN)) != 0 || !(s->usb_cntr & CNTR_CTRM)) return;

    if (s->usb_enum_step == 0 && (s->usb_epr[0] & EPR_STAT_RX_MASK) != 0 && !(s->usb_epr[0] & EPR_CTR_RX)) {
        static const uint8_t set_addr[8] = {0x00, 0x05, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
        s->usb_enum_step = 1;
        sa_usb_inject_setup(s, set_addr);
        return;
    }
    if ((s->usb_epr[0] & EPR_STAT_TX_MASK) == EPR_STAT_TX_VALID && !(s->usb_epr[0] & EPR_CTR_TX)) {
        s->usb_epr[0] = (uint16_t)((s->usb_epr[0] & ~EPR_STAT_TX_MASK) | EPR_STAT_TX_NAK | EPR_CTR_TX);
        sa_usb_update_irq(s);
        timer_mod(s->usb_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 500000);
        return;
    }
    if (s->usb_enum_step == 1 && (s->usb_daddr & 0x7Fu) == 1 &&
        (s->usb_epr[0] & EPR_STAT_RX_MASK) != 0 && !(s->usb_epr[0] & EPR_CTR_RX)) {
        static const uint8_t set_cfg[8] = {0x00, 0x09, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
        s->usb_enum_step = 2;
        sa_usb_inject_setup(s, set_cfg);
        return;
    }
    if (s->usb_enum_step == 2 && (s->usb_epr[1] & 0x0Fu) == 1 &&
        !(s->usb_epr[0] & EPR_CTR_TX) && !(s->usb_epr[0] & EPR_CTR_RX)) {
        s->usb_enum_step = 3;
        timer_mod(s->usb_sof_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000000LL);
    }
    if (s->usb_enum_step == 3 &&
        (s->usb_epr[1] & EPR_STAT_TX_MASK) == EPR_STAT_TX_VALID &&
        !(s->usb_epr[1] & EPR_CTR_TX)) {
        uint16_t btable_idx = (uint16_t)((s->usb_btable >> 1) + 4u);
        uint16_t tx_addr = s->usb_pma[(btable_idx + 0) & 0xFFu];
        uint16_t tx_cnt  = s->usb_pma[(btable_idx + 1) & 0xFFu] & 0x03FFu;
        if (tx_cnt > 64) tx_cnt = 64;
        if (tx_cnt > 0 && qemu_chr_fe_backend_connected(&s->cdc_chr)) {
            uint8_t pkt[64];
            sa_usb_pma_read_bytes(s, tx_addr, pkt, tx_cnt);
            qemu_chr_fe_write_all(&s->cdc_chr, pkt, (int)tx_cnt);
        }
        s->usb_epr[1] = (uint16_t)((s->usb_epr[1] & ~EPR_STAT_TX_MASK) | EPR_STAT_TX_NAK | EPR_CTR_TX);
        sa_usb_update_irq(s);
    }
    sa_usb_try_pump_cdc_rx(s);
}

static int sa_cdc_can_receive(void *opaque)
{
    TinySaSocState *s = opaque;
    int used = (s->cdc_rx_tail - s->cdc_rx_head + (int)sizeof(s->cdc_rx_q)) % (int)sizeof(s->cdc_rx_q);
    return (int)sizeof(s->cdc_rx_q) - 1 - used;
}

static void sa_cdc_receive(void *opaque, const uint8_t *buf, int size)
{
    TinySaSocState *s = opaque;
    for (int i = 0; i < size; ++i) {
        int next = (s->cdc_rx_tail + 1) % (int)sizeof(s->cdc_rx_q);
        if (next == s->cdc_rx_head) break;
        s->cdc_rx_q[s->cdc_rx_tail] = buf[i];
        s->cdc_rx_tail = next;
    }
    sa_usb_try_pump_cdc_rx(s);
}

/* Control channel (sactl): STATUS, SHM, FRAME, SPECTRUM, SPECTRUM_CLEAR, SPECTRUM_ADD, BTN */
static void sa_ctl_reply(TinySaSocState *s, const char *msg)
{
    if (qemu_chr_fe_backend_connected(&s->ctl_chr)) {
        qemu_chr_fe_write_all(&s->ctl_chr, (const uint8_t *)msg, (int)strlen(msg));
    }
}

static void sa_handle_ctl_line(TinySaSocState *s, char *line)
{
    while (*line == ' ' || *line == '\t' || *line == '\r' || *line == '\n') line++;
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n' || line[len - 1] == ' ')) {
        line[--len] = '\0';
    }
    if (len == 0) return;

    char reply[512];
    if (strcmp(line, "STATUS") == 0) {
        uint32_t cur_pc = s->armv7m.cpu ? s->armv7m.cpu->env.regs[15] : 0;
        snprintf(reply, sizeof(reply),
                 "OK ready=%d usb_enum=%d pc=0x%08x freq_hz=%.1f spec_n=%d lcd_px=%llu shm=%s\n",
                 (s->usb_enum_step == 3 && s->lcd_pixel_writes > 0) ? 1 : 0,
                 s->usb_enum_step, cur_pc, s->tuned_freq_hz, s->spec_n,
                 (unsigned long long)s->lcd_pixel_writes,
                 s->shm_name[0] ? s->shm_name : "none");
        sa_ctl_reply(s, reply);
    } else if (strncmp(line, "SHM ", 4) == 0) {
        const char *name = line + 4;
        while (*name == ' ') name++;
        sa_close_shm(s);
        g_strlcpy(s->shm_name, name, sizeof(s->shm_name));
        bool ok = sa_ensure_shm(s);
        if (ok) sa_flush_lcd_to_shm(s);
        snprintf(reply, sizeof(reply), "%s shm=%s w=%d h=%d\n",
                 ok ? "OK" : "ERR", s->shm_name, SA_LCD_W, SA_LCD_H);
        sa_ctl_reply(s, reply);
    } else if (strcmp(line, "FRAME") == 0) {
        sa_flush_lcd_to_shm(s);
        snprintf(reply, sizeof(reply), "OK seq=%llu px=%llu w=%d h=%d\n",
                 (unsigned long long)s->lcd_frame_seq,
                 (unsigned long long)s->lcd_pixel_writes,
                 SA_LCD_W, SA_LCD_H);
        sa_ctl_reply(s, reply);
    } else if (strcmp(line, "SPECTRUM_CLEAR") == 0) {
        s->spec_n = 0;
        sa_ctl_reply(s, "OK spec_n=0\n");
    } else if (strncmp(line, "SPECTRUM_ADD ", 13) == 0) {
        double fk = 0, dbm = -100.0;
        if (sscanf(line + 13, "%lf %lf", &fk, &dbm) == 2 && s->spec_n < SA_MAX_SPEC_PTS) {
            int idx = s->spec_n++;
            s->spec_f[idx] = fk;
            s->spec_dbm[idx] = dbm;
            snprintf(reply, sizeof(reply), "OK spec_n=%d\n", s->spec_n);
            sa_ctl_reply(s, reply);
        } else {
            sa_ctl_reply(s, "ERR bad SPECTRUM_ADD\n");
        }
    } else if (strncmp(line, "SPECTRUM ", 9) == 0) {
        /* SPECTRUM f0,dbm0;f1,dbm1;... */
        s->spec_n = 0;
        const char *p = line + 9;
        while (*p && s->spec_n < SA_MAX_SPEC_PTS) {
            while (*p == ' ' || *p == ';') p++;
            if (!*p) break;
            double fk = 0, dbm = -100.0;
            int consumed = 0;
            if (sscanf(p, "%lf,%lf%n", &fk, &dbm, &consumed) == 2 && consumed > 0) {
                int idx = s->spec_n++;
                s->spec_f[idx] = fk;
                s->spec_dbm[idx] = dbm;
                p += consumed;
            } else {
                break;
            }
        }
        snprintf(reply, sizeof(reply), "%s spec_n=%d\n", s->spec_n > 0 ? "OK" : "ERR", s->spec_n);
        sa_ctl_reply(s, reply);
    } else if (strncmp(line, "BTN ", 4) == 0) {
        char which[16] = {0};
        int pressed = 0;
        if (sscanf(line + 4, "%15s %d", which, &pressed) == 2) {
            int bit = -1;
            if (strcmp(which, "left") == 0) bit = 1;
            else if (strcmp(which, "push") == 0) bit = 2;
            else if (strcmp(which, "right") == 0) bit = 3;
            if (bit >= 0) {
                if (pressed) s->gpio_ext_idr[0] &= (uint16_t)~(1u << bit);
                else         s->gpio_ext_idr[0] |= (uint16_t)(1u << bit);
                sa_ctl_reply(s, "OK\n");
            } else {
                sa_ctl_reply(s, "ERR unknown btn\n");
            }
        } else {
            sa_ctl_reply(s, "ERR bad BTN\n");
        }
    } else if (strncmp(line, "TOUCH ", 6) == 0) {
        /* TOUCH <x> <y> <pressed:0|1> (480x320 logical LCD coordinates) */
        int tx = 0, ty = 0, pressed = 0;
        if (sscanf(line + 6, "%d %d %d", &tx, &ty, &pressed) == 3) {
            if (tx < 0) tx = 0;
            if (tx >= SA_LCD_W) tx = SA_LCD_W - 1;
            if (ty < 0) ty = 0;
            if (ty >= SA_LCD_H) ty = SA_LCD_H - 1;
            s->touch_x = tx;
            s->touch_y = ty;
            s->touch_pressed = (pressed != 0);
            snprintf(reply, sizeof(reply), "OK touch=%d,%d pressed=%d\n",
                     s->touch_x, s->touch_y, s->touch_pressed ? 1 : 0);
            sa_ctl_reply(s, reply);
        } else {
            sa_ctl_reply(s, "ERR bad TOUCH args\n");
        }
    } else {
        sa_ctl_reply(s, "ERR unknown cmd\n");
    }
}

static int sa_ctl_can_receive(void *opaque)
{
    TinySaSocState *s = opaque;
    return (int)(sizeof(s->ctl_buf) - 1 - s->ctl_len);
}

static void sa_ctl_receive(void *opaque, const uint8_t *buf, int size)
{
    TinySaSocState *s = opaque;
    for (int i = 0; i < size; ++i) {
        char c = (char)buf[i];
        if (c == '\n') {
            s->ctl_buf[s->ctl_len] = '\0';
            sa_handle_ctl_line(s, s->ctl_buf);
            s->ctl_len = 0;
        } else if (s->ctl_len + 1 < sizeof(s->ctl_buf)) {
            s->ctl_buf[s->ctl_len++] = c;
        }
    }
}

/* STM32F303 Peripheral MMIO handlers */
typedef struct SaSimpleBank {
    uint32_t *regs;
    size_t count;
} SaSimpleBank;

static uint64_t sa_simple_read(void *opaque, hwaddr off, unsigned size)
{
    SaSimpleBank *b = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    return (idx < b->count) ? b->regs[idx] : 0;
}

static void sa_simple_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    SaSimpleBank *b = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < b->count) b->regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps sa_simple_ops = {
    .read = sa_simple_read, .write = sa_simple_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_rcc_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    return (idx < ARRAY_SIZE(s->rcc_regs)) ? s->rcc_regs[idx] : 0;
}

static void sa_rcc_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->rcc_regs)) return;
    uint32_t v = (uint32_t)val;
    if (idx == 0) {
        if (v & (1u << 0))  v |= (1u << 1);
        if (v & (1u << 16)) v |= (1u << 17);
        if (v & (1u << 24)) v |= (1u << 25);
    } else if (idx == 1) {
        uint32_t sw = v & 0x3u;
        v = (v & ~0xCu) | (sw << 2);
    } else if (idx == 8 || idx == 9) {
        if (v & (1u << 0)) v |= (1u << 1);
    }
    s->rcc_regs[idx] = v;
}

static const MemoryRegionOps sa_rcc_ops = {
    .read = sa_rcc_read, .write = sa_rcc_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_flash_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 3) return 0;
    return (idx < ARRAY_SIZE(s->flash_regs)) ? s->flash_regs[idx] : 0;
}

static void sa_flash_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->flash_regs)) return;
    s->flash_regs[idx] = (uint32_t)val;
    if (idx == 4 && (val & (1u << 1)) && (val & (1u << 6))) {
        uint32_t ar = s->flash_regs[5];
        if (ar >= SA_FLASH_BASE && ar + 2048 <= SA_FLASH_BASE + SA_FLASH_SIZE) {
            memset((uint8_t *)memory_region_get_ram_ptr(&s->flash) + (ar - SA_FLASH_BASE), 0xFF, 2048);
        }
        s->flash_regs[4] &= ~(1u << 6);
    }
}

static const MemoryRegionOps sa_flash_ops = {
    .read = sa_flash_read, .write = sa_flash_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_rtc_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->rtc_regs)) return 0;
    if (idx == 3) {
        uint32_t v = s->rtc_regs[3] | (1u << 5) | (1u << 4);
        if (v & (1u << 7)) v |= (1u << 6);
        return v;
    }
    return s->rtc_regs[idx];
}

static void sa_rtc_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < ARRAY_SIZE(s->rtc_regs)) s->rtc_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps sa_rtc_ops = {
    .read = sa_rtc_read, .write = sa_rtc_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_gpio_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    unsigned port = (unsigned)(off >> 10);
    unsigned reg = (unsigned)((off & 0x3FFu) >> 2);
    if (port >= 6 || reg >= 12) return 0;
    if (reg == 4) {
        uint32_t moder = s->gpio_regs[port][0];
        uint32_t odr = s->gpio_regs[port][5];
        uint32_t idr = 0;
        for (int p = 0; p < 16; ++p) {
            uint32_t m = (moder >> (p * 2)) & 3u;
            if (m == 1u) idr |= (odr & (1u << p));
            else         idr |= (s->gpio_ext_idr[port] & (1u << p));
        }
        return idr;
    }
    return s->gpio_regs[port][reg];
}

static void sa_gpio_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    unsigned port = (unsigned)(off >> 10);
    unsigned reg = (unsigned)((off & 0x3FFu) >> 2);
    if (port >= 6 || reg >= 12) return;
    uint32_t v = (uint32_t)val;
    if (reg == 6) {
        /* STM32F303 BSRR (+0x18): ChibiOS HAL writes 16-bit strh to +0x18 (set) or +0x1A (clear) */
        if (size == 2 && (off & 2u)) {
            s->gpio_regs[port][5] &= ~(v & 0xFFFFu);
        } else if (size == 2) {
            s->gpio_regs[port][5] |= (v & 0xFFFFu);
        } else {
            s->gpio_regs[port][5] = (s->gpio_regs[port][5] & ~((v >> 16) & 0xFFFFu)) | (v & 0xFFFFu);
        }
    } else if (reg == 10) {
        s->gpio_regs[port][5] &= ~(v & 0xFFFFu);
    } else {
        s->gpio_regs[port][reg] = v;
    }
}

static const MemoryRegionOps sa_gpio_ops = {
    .read = sa_gpio_read, .write = sa_gpio_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_adc_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    if (off >= 0x300) {
        uint32_t idx = (uint32_t)((off - 0x300) >> 2);
        return (idx < 4) ? s->adc_common[idx] : 0;
    }
    unsigned unit = (off >= 0x100) ? 1u : 0u;
    unsigned reg = (unsigned)((off & 0xFFu) >> 2);
    if (reg >= 32) return 0;
    if (reg == 16) {
        s->adc_regs[unit][0] &= ~(1u << 2);
        if (unit == 0) return 2480u;
        if (!s->touch_pressed) return 0u;
        uint32_t sq1 = (s->adc_regs[unit][12] >> 6) & 0x1Fu;
        if (sq1 == 12u || sq1 == 1u) {
            return (uint32_t)((s->touch_x * 3800) / (SA_LCD_W - 1) + 150);
        }
        if (sq1 == 11u || sq1 == 2u) {
            return (uint32_t)((s->touch_y * 3800) / (SA_LCD_H - 1) + 150);
        }
        return 2048u;
    }
    return s->adc_regs[unit][reg];
}

static void sa_dma1_update_irqs(TinySaSocState *s)
{
    for (unsigned ch = 0; ch < 7; ++ch) {
        uint32_t tc_mask = (1u << (ch * 4u + 1u));
        bool pending = (s->dma1_isr & tc_mask) && (s->dma1_ch[ch].ccr & (1u << 1));
        qemu_set_irq(sa_irq(s, 11 + (int)ch), pending ? 1 : 0);
    }
}

static void sa_dma2_update_irqs(TinySaSocState *s)
{
    for (unsigned ch = 0; ch < 5; ++ch) {
        uint32_t tc_mask = (1u << (ch * 4u + 1u));
        uint32_t ccr = s->dma2_regs[2 + ch * 5];
        bool pending = (s->dma2_regs[0] & tc_mask) && (ccr & (1u << 1));
        qemu_set_irq(sa_irq(s, 56 + (int)ch), pending ? 1 : 0);
    }
}

static void sa_adc_trigger_dma(TinySaSocState *s, unsigned unit)
{
    if (!(s->adc_regs[unit][3] & 1u)) return; /* CFGR.DMAEN */
    if (unit == 0) {
        uint32_t ccr = s->dma1_ch[0].ccr;
        uint32_t cnt = s->dma1_ch[0].cndtr;
        uint32_t maddr = s->dma1_ch[0].cmar;
        if ((ccr & 1u) && cnt > 0 && s->dma1_ch[0].cpar == 0x50000040u) {
            bool minc = (ccr & (1u << 7)) != 0;
            uint32_t step = (((ccr >> 10) & 3u) == 1u) ? 2u : 4u;
            uint16_t sample = 2480u; /* ~4.0 V Li-Ion battery reading */
            for (uint32_t i = 0; i < cnt; ++i) {
                uint8_t b[4] = { (uint8_t)(sample & 0xFFu), (uint8_t)(sample >> 8), 0, 0 };
                address_space_write(&address_space_memory, minc ? (maddr + i * step) : maddr,
                                    MEMTXATTRS_UNSPECIFIED, b, step);
            }
            s->dma1_ch[0].cndtr = 0;
            s->dma1_isr |= 0x03u; /* GIF1 | TCIF1 */
            sa_dma1_update_irqs(s);
        }
    } else if (unit == 1) {
        uint32_t ccr = s->dma2_regs[2];
        uint32_t cnt = s->dma2_regs[3];
        uint32_t cpar = s->dma2_regs[4];
        uint32_t maddr = s->dma2_regs[5];
        if ((ccr & 1u) && cnt > 0 && cpar == 0x50000140u) {
            bool minc = (ccr & (1u << 7)) != 0;
            uint32_t step = (((ccr >> 10) & 3u) == 1u) ? 2u : 4u;
            uint16_t sample = 2048u;
            for (uint32_t i = 0; i < cnt; ++i) {
                uint8_t b[4] = { (uint8_t)(sample & 0xFFu), (uint8_t)(sample >> 8), 0, 0 };
                address_space_write(&address_space_memory, minc ? (maddr + i * step) : maddr,
                                    MEMTXATTRS_UNSPECIFIED, b, step);
            }
            s->dma2_regs[3] = 0;
            s->dma2_regs[0] |= 0x03u;
            sa_dma2_update_irqs(s);
        }
    }
}

static void sa_adc_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    if (off >= 0x300) {
        uint32_t idx = (uint32_t)((off - 0x300) >> 2);
        if (idx < 4) s->adc_common[idx] = (uint32_t)val;
        return;
    }
    unsigned unit = (off >= 0x100) ? 1u : 0u;
    unsigned reg = (unsigned)((off & 0xFFu) >> 2);
    if (reg >= 32) return;
    uint32_t v = (uint32_t)val;
    if (reg == 0) s->adc_regs[unit][0] &= ~v;
    else if (reg == 2) {
        bool start = (v & (1u << 2)) != 0;
        if (v & (1u << 31)) v &= ~(1u << 31);
        if (v & (1u << 0)) s->adc_regs[unit][0] |= (1u << 0);
        if (start) { s->adc_regs[unit][0] |= (1u << 2) | (1u << 3); v &= ~(1u << 2); }
        s->adc_regs[unit][2] = v;
        if (start) sa_adc_trigger_dma(s, unit);
    } else {
        s->adc_regs[unit][reg] = v;
    }
}

static const MemoryRegionOps sa_adc_ops = {
    .read = sa_adc_read, .write = sa_adc_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint32_t sa_tim2_now_ticks(const TinySaSocState *s)
{
    int64_t dt_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - s->tim2_base_ns;
    if (dt_ns < 0) dt_ns = 0;
    uint32_t psc = s->tim2_regs[10] & 0xFFFFu;
    uint64_t div = (uint64_t)(psc + 1u);
    return (uint32_t)((((uint64_t)dt_ns) * 72ULL) / (1000ULL * div));
}

static void sa_tim2_arm(TinySaSocState *s)
{
    if (!(s->tim2_regs[0] & 1u) || !(s->tim2_regs[3] & 2u)) {
        timer_del(s->tim2_timer);
        return;
    }
    uint32_t now = sa_tim2_now_ticks(s);
    uint32_t ccr1 = s->tim2_regs[13];
    int32_t diff = (int32_t)(ccr1 - now);
    uint32_t psc = s->tim2_regs[10] & 0xFFFFu;
    int64_t ns_per_tick = ((int64_t)(psc + 1u) * 1000LL) / 72LL;
    if (ns_per_tick < 10) ns_per_tick = 10;
    int64_t delay_ns = (diff <= 0) ? 1000LL : ((int64_t)diff * ns_per_tick);
    if (delay_ns > 5000000000LL) delay_ns = 5000000000LL;
    timer_mod(s->tim2_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + delay_ns);
}

static void sa_tim2_cb(void *opaque)
{
    TinySaSocState *s = opaque;
    s->tim2_regs[4] |= (1u << 1);
    if (s->tim2_regs[3] & (1u << 1)) qemu_irq_raise(sa_irq(s, IRQ_TIM2));
}

static uint64_t sa_tim2_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->tim2_regs)) return 0;
    if (idx == 9) return sa_tim2_now_ticks(s);
    return s->tim2_regs[idx];
}

static void sa_tim2_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->tim2_regs)) return;
    uint32_t v = (uint32_t)val;
    if (idx == 4) {
        s->tim2_regs[4] &= v;
        if (!(s->tim2_regs[4] & 2u)) qemu_irq_lower(sa_irq(s, IRQ_TIM2));
        return;
    }
    if (idx == 5 && (v & 1u)) {
        s->tim2_base_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        return;
    }
    s->tim2_regs[idx] = v;
    if (idx == 0 || idx == 3 || idx == 10 || idx == 13) sa_tim2_arm(s);
}

static const MemoryRegionOps sa_tim2_ops = {
    .read = sa_tim2_read, .write = sa_tim2_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_tim3_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->tim3_regs)) return 0;
    if (idx == 9) return (uint32_t)((qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) / 1000000LL) & 0xFFFFu);
    return s->tim3_regs[idx];
}

static void sa_tim3_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < ARRAY_SIZE(s->tim3_regs)) s->tim3_regs[idx] = (uint32_t)val;
}

static uint64_t sa_tim4_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->tim4_regs)) return 0;
    if (idx == 4) {
        if (s->tim4_regs[0] & 1u) {
            s->tim4_regs[4] |= 1u;
            if (s->tim4_regs[0] & 8u) {
                s->tim4_regs[0] &= ~1u;
            }
        }
        return s->tim4_regs[4];
    }
    if (idx == 9) return (uint32_t)((qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) / 1000LL) & 0xFFFFu);
    return s->tim4_regs[idx];
}

static void sa_tim4_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    uint32_t v = (uint32_t)val;
    if (idx >= ARRAY_SIZE(s->tim4_regs)) return;
    if (idx == 4) {
        s->tim4_regs[4] &= v;
        return;
    }
    if (idx == 5) {
        if (v & 1u) {
            s->tim4_regs[9] = 0;
            if (!(s->tim4_regs[0] & 4u)) {
                s->tim4_regs[4] |= 1u;
            }
        }
        return;
    }
    s->tim4_regs[idx] = v;
    if (idx == 0 && (v & 1u) && (v & 8u)) {
        s->tim4_regs[4] |= 1u;
    }
}

static uint64_t sa_dwt_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 0) return s->dwt_ctrl | 0x40000000u; /* NUMCOMP=4 */
    if (idx == 1) {
        s->dwt_bias += 16u;
        uint64_t cyc = (uint64_t)((qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) * 72LL) / 1000LL);
        return (uint32_t)(cyc + s->dwt_bias);
    }
    return 0;
}

static void sa_dwt_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 0) s->dwt_ctrl = (uint32_t)val;
    else if (idx == 1) s->dwt_bias = (uint32_t)val;
}

static const MemoryRegionOps sa_dwt_ops = {
    .read = sa_dwt_read, .write = sa_dwt_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static const MemoryRegionOps sa_tim4_ops = {
    .read = sa_tim4_read, .write = sa_tim4_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static const MemoryRegionOps sa_tim3_ops = {
    .read = sa_tim3_read, .write = sa_tim3_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_spi1_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 2) return 0x0002u | (s->spi1_rx_ready ? 0x0001u : 0u);
    if (idx == 3) {
        s->spi1_rx_ready = false;
        if (s->lcd_cmd == 0x2Eu) {
            if (s->lcd_ramrd_dummy) { s->lcd_ramrd_dummy = false; return 0x00u; }
            return sa_st7796s_read_px(s);
        }
        return 0xFFu;
    }
    return (idx < ARRAY_SIZE(s->spi1_regs)) ? s->spi1_regs[idx] : 0;
}

static void sa_spi1_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 3) {
        s->spi1_rx_ready = true;
        if (size == 1) {
            sa_st7796s_spi_byte(s, (uint8_t)(val & 0xFFu));
        } else {
            sa_st7796s_spi_byte(s, (uint8_t)(val & 0xFFu));
            sa_st7796s_spi_byte(s, (uint8_t)((val >> 8) & 0xFFu));
        }
        return;
    }
    if (idx < ARRAY_SIZE(s->spi1_regs)) s->spi1_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps sa_spi1_ops = {
    .read = sa_spi1_read, .write = sa_spi1_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* SPI2 -> Virtual Si4432 RF Receiver/RSSI + PE4302 Attenuator */
static uint64_t sa_spi2_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 2) return 0x0003u; /* TXE | RXNE */
    if (idx == 3) {
        uint8_t a = s->si4432_addr & 0x7Fu;
        if (a == 0x00u) return 0x08u; /* Si4432 device type */
        if (a == 0x01u) return 0x06u; /* Si4432 version */
        if (a == 0x02u) return 0x00u; /* device status ready */
        if (a == 0x26u) return sa_eval_rssi(s, s->tuned_freq_hz);
        return s->si4432_regs[a];
    }
    return (idx < ARRAY_SIZE(s->spi2_regs)) ? s->spi2_regs[idx] : 0;
}

static void sa_spi2_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 3) {
        uint8_t b = (uint8_t)(val & 0xFFu);
        if (!s->si4432_expect_data) {
            s->si4432_addr = b;
            s->si4432_expect_data = true;
        } else {
            if (s->si4432_addr & 0x80u) {
                uint8_t a = s->si4432_addr & 0x7Fu;
                s->si4432_regs[a] = b;
                if (a == 0x75u || a == 0x76u || a == 0x77u) {
                    /* Si4432 carrier freq from regs 0x75..0x77 */
                    uint32_t fb = s->si4432_regs[0x75] & 0x1Fu;
                    uint32_t hbsel = (s->si4432_regs[0x75] >> 5) & 1u;
                    uint32_t fc = ((uint32_t)s->si4432_regs[0x76] << 8) | s->si4432_regs[0x77];
                    s->tuned_freq_hz = 10e6 * (double)(hbsel + 1u) * ((double)(fb + 24u) + (double)fc / 64000.0);
                }
            }
            s->si4432_expect_data = false;
        }
        return;
    }
    if (idx < ARRAY_SIZE(s->spi2_regs)) s->spi2_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps sa_spi2_ops = {
    .read = sa_spi2_read, .write = sa_spi2_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_i2c1_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 6) return (1u << 0) | (1u << 1) | (1u << 2) | (1u << 6);
    if (idx == 9) return 0x00u;
    return (idx < ARRAY_SIZE(s->i2c1_regs)) ? s->i2c1_regs[idx] : 0;
}

static void sa_i2c1_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < ARRAY_SIZE(s->i2c1_regs)) s->i2c1_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps sa_i2c1_ops = {
    .read = sa_i2c1_read, .write = sa_i2c1_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static void sa_dma1_run_lcd_tx(TinySaSocState *s)
{
    uint32_t ccr = s->dma1_ch[2].ccr, cnt = s->dma1_ch[2].cndtr, maddr = s->dma1_ch[2].cmar;
    bool minc = (ccr & (1u << 7)) != 0;
    uint32_t step = (((ccr >> 10) & 3u) == 1u) ? 2u : 1u;
    for (uint32_t i = 0; i < cnt; ++i) {
        uint8_t tmp[2] = {0, 0};
        address_space_read(&address_space_memory, minc ? (maddr + i * step) : maddr,
                           MEMTXATTRS_UNSPECIFIED, tmp, step);
        sa_st7796s_spi_byte(s, tmp[0]);
        if (step == 2u) sa_st7796s_spi_byte(s, tmp[1]);
    }
    s->dma1_ch[2].cndtr = 0;
    s->dma1_isr |= (1u << 8) | (1u << 9);
}

static void sa_dma1_run_lcd_rx(TinySaSocState *s)
{
    uint32_t ccr = s->dma1_ch[1].ccr, cnt = s->dma1_ch[1].cndtr, maddr = s->dma1_ch[1].cmar;
    bool minc = (ccr & (1u << 7)) != 0;
    uint32_t step = (((ccr >> 10) & 3u) == 1u) ? 2u : 1u;
    for (uint32_t i = 0; i < cnt; ) {
        uint16_t px = sa_st7796s_read_px(s);
        uint8_t b[2] = { (uint8_t)(px >> 8), (uint8_t)(px & 0xFFu) };
        if (step == 1u && i + 1 < cnt) {
            address_space_write(&address_space_memory, minc ? (maddr + i) : maddr, MEMTXATTRS_UNSPECIFIED, b, 2);
            i += 2;
        } else {
            address_space_write(&address_space_memory, minc ? (maddr + i * step) : maddr, MEMTXATTRS_UNSPECIFIED, b, step);
            i += 1;
        }
    }
    s->dma1_ch[1].cndtr = 0;
    s->dma1_isr |= (1u << 4) | (1u << 5);
}

static uint64_t sa_dma1_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    if (off == 0x00) return s->dma1_isr;
    if (off >= 0x08) {
        unsigned ch = (unsigned)((off - 0x08) / 0x14);
        unsigned reg = (unsigned)(((off - 0x08) % 0x14) >> 2);
        if (ch < 7) {
            if (reg == 0) return s->dma1_ch[ch].ccr;
            if (reg == 1) return s->dma1_ch[ch].cndtr;
            if (reg == 2) return s->dma1_ch[ch].cpar;
            if (reg == 3) return s->dma1_ch[ch].cmar;
        }
    }
    return 0;
}

static void sa_dma1_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t v = (uint32_t)val;
    if (off == 0x04) { s->dma1_isr &= ~v; sa_dma1_update_irqs(s); return; }
    if (off >= 0x08) {
        unsigned ch = (unsigned)((off - 0x08) / 0x14);
        unsigned reg = (unsigned)(((off - 0x08) % 0x14) >> 2);
        if (ch < 7) {
            if (reg == 0) {
                uint32_t prev = s->dma1_ch[ch].ccr;
                s->dma1_ch[ch].ccr = v;
                if (!(prev & 1u) && (v & 1u)) {
                    if (ch == 2 && s->dma1_ch[2].cpar == 0x4001300Cu) sa_dma1_run_lcd_tx(s);
                    else if (ch == 1 && s->dma1_ch[1].cpar == 0x4001300Cu) sa_dma1_run_lcd_rx(s);
                }
                sa_dma1_update_irqs(s);
            } else if (reg == 1) s->dma1_ch[ch].cndtr = v;
            else if (reg == 2) s->dma1_ch[ch].cpar = v;
            else if (reg == 3) s->dma1_ch[ch].cmar = v;
        }
    }
}

static uint64_t sa_dma2_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    return (idx < ARRAY_SIZE(s->dma2_regs)) ? s->dma2_regs[idx] : 0;
}

static void sa_dma2_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    uint32_t v = (uint32_t)val;
    if (idx == 1) { s->dma2_regs[0] &= ~v; sa_dma2_update_irqs(s); return; }
    if (idx < ARRAY_SIZE(s->dma2_regs)) {
        s->dma2_regs[idx] = v;
        sa_dma2_update_irqs(s);
    }
}

static const MemoryRegionOps sa_dma2_ops = {
    .read = sa_dma2_read, .write = sa_dma2_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static const MemoryRegionOps sa_dma1_ops = {
    .read = sa_dma1_read, .write = sa_dma1_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_usb_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < 8) return s->usb_epr[idx];
    if (off == 0x40) return s->usb_cntr;
    if (off == 0x44) return s->usb_istr;
    if (off == 0x48) return s->usb_fnr;
    if (off == 0x4C) return s->usb_daddr;
    if (off == 0x50) return s->usb_btable;
    return 0;
}

static void sa_usb_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint16_t v = (uint16_t)(val & 0xFFFFu);
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < 8) {
        uint16_t cur = s->usb_epr[idx];
        uint16_t rc_w0 = (uint16_t)(cur & (v | ~(EPR_CTR_RX | EPR_CTR_TX)) & (EPR_CTR_RX | EPR_CTR_TX));
        uint16_t tog_mask = EPR_STAT_RX_MASK | EPR_STAT_TX_MASK | EPR_DTOG_RX | EPR_DTOG_TX;
        uint16_t toggled = (uint16_t)((cur ^ (v & tog_mask)) & tog_mask);
        uint16_t rw = (uint16_t)(v & (EPR_EP_TYPE_MASK | EPR_EP_KIND | EPR_EA_MASK));
        uint16_t ro = (uint16_t)(cur & EPR_SETUP);
        if (!(rc_w0 & EPR_CTR_RX)) ro = 0;
        s->usb_epr[idx] = (uint16_t)(rc_w0 | toggled | rw | ro);
        sa_usb_update_irq(s);
        timer_mod(s->usb_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 200000);
        return;
    }
    if (off == 0x40) {
        s->usb_cntr = v;
        if (v & CNTR_FRES) {
            s->usb_enum_step = 0;
            timer_del(s->usb_sof_timer);
            memset(s->usb_epr, 0, sizeof(s->usb_epr));
        } else if (v & CNTR_CTRM) {
            timer_mod(s->usb_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000000);
        }
        sa_usb_update_irq(s);
    } else if (off == 0x44) {
        s->usb_istr &= (uint16_t)(v | ISTR_CTR | ISTR_DIR | 0x0Fu);
        sa_usb_update_irq(s);
    } else if (off == 0x4C) {
        s->usb_daddr = v;
        if ((v & 0x7Fu) == 1 && s->usb_enum_step == 1) {
            timer_mod(s->usb_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 500000);
        }
    } else if (off == 0x50) {
        s->usb_btable = v & 0xFFF8u;
    }
}

static const MemoryRegionOps sa_usb_ops = {
    .read = sa_usb_read, .write = sa_usb_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_usb_pma_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    return (idx < 256) ? s->usb_pma[idx] : 0;
}

static void sa_usb_pma_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < 256) s->usb_pma[idx] = (uint16_t)(val & 0xFFFFu);
}

static const MemoryRegionOps sa_usb_pma_ops = {
    .read = sa_usb_pma_read, .write = sa_usb_pma_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t sa_usart1_read(void *opaque, hwaddr off, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 7) return (1u << 6) | (1u << 7);
    return (idx < ARRAY_SIZE(s->usart1_regs)) ? s->usart1_regs[idx] : 0;
}

static void sa_usart1_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    TinySaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < ARRAY_SIZE(s->usart1_regs)) s->usart1_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps sa_usart1_ops = {
    .read = sa_usart1_read, .write = sa_usart1_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static void sa_add_simple(DeviceState *dev, MemoryRegion *sysmem, MemoryRegion *mr,
                          uint32_t *regs, size_t count, const char *name, hwaddr addr)
{
    SaSimpleBank *b = g_new0(SaSimpleBank, 1);
    b->regs = regs;
    b->count = count;
    memory_region_init_io(mr, OBJECT(dev), &sa_simple_ops, b, name, 0x400);
    memory_region_add_subregion(sysmem, addr, mr);
}

static void tinysa_soc_init(Object *obj)
{
    TinySaSocState *s = TINYSA_ULTRA_SOC(obj);
    object_initialize_child(obj, "armv7m", &s->armv7m, TYPE_ARMV7M);
    s->sysclk = qdev_init_clock_in(DEVICE(s), "sysclk", NULL, NULL, 0);
    s->refclk = qdev_init_clock_in(DEVICE(s), "refclk", NULL, NULL, 0);
}

static void tinysa_soc_realize(DeviceState *dev_soc, Error **errp)
{
    TinySaSocState *s = TINYSA_ULTRA_SOC(dev_soc);
    MemoryRegion *sysmem = get_system_memory();
    Error *err = NULL;

    clock_set_mul_div(s->refclk, 8, 1);
    clock_set_source(s->refclk, s->sysclk);

    memory_region_init_ram(&s->flash, OBJECT(dev_soc), "tinysa.flash", SA_FLASH_SIZE, &err);
    if (err) { error_propagate(errp, err); return; }
    memset(memory_region_get_ram_ptr(&s->flash), 0xFF, SA_FLASH_SIZE);
    memory_region_init_alias(&s->flash_alias, OBJECT(dev_soc), "tinysa.flash.alias", &s->flash, 0, SA_FLASH_SIZE);
    memory_region_add_subregion(sysmem, SA_FLASH_BASE, &s->flash);
    memory_region_add_subregion(sysmem, 0, &s->flash_alias);

    memory_region_init_ram(&s->sram, OBJECT(dev_soc), "tinysa.sram", SA_SRAM_SIZE, &err);
    if (err) { error_propagate(errp, err); return; }
    memory_region_add_subregion(sysmem, SA_SRAM_BASE, &s->sram);

    memory_region_init_ram(&s->ccm, OBJECT(dev_soc), "tinysa.ccm", SA_CCM_SIZE, &err);
    if (err) { error_propagate(errp, err); return; }
    memory_region_add_subregion(sysmem, SA_CCM_BASE, &s->ccm);

    memory_region_init_ram(&s->sysmem, OBJECT(dev_soc), "tinysa.sysmem", SA_SYSMEM_SIZE, &err);
    if (err) { error_propagate(errp, err); return; }
    uint32_t *uid = (uint32_t *)((uint8_t *)memory_region_get_ram_ptr(&s->sysmem) + 0x7AC);
    uid[0] = 0x54494E59u; /* TINY */
    uid[1] = 0x53413455u; /* SA4U */
    uid[2] = 0x00000004u;
    *(uint16_t *)((uint8_t *)memory_region_get_ram_ptr(&s->sysmem) + 0x7CC) = 256u;
    memory_region_add_subregion(sysmem, SA_SYSMEM_BASE, &s->sysmem);

    DeviceState *armv7m = DEVICE(&s->armv7m);
    qdev_prop_set_uint32(armv7m, "num-irq", 96);
    qdev_prop_set_uint8(armv7m, "num-prio-bits", 4);
    qdev_prop_set_string(armv7m, "cpu-type", ARM_CPU_TYPE_NAME("cortex-m4"));
    qdev_prop_set_bit(armv7m, "enable-bitband", true);
    qdev_connect_clock_in(armv7m, "cpuclk", s->sysclk);
    qdev_connect_clock_in(armv7m, "refclk", s->refclk);
    object_property_set_link(OBJECT(&s->armv7m), "memory", OBJECT(sysmem), &error_abort);
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->armv7m), errp)) return;

    s->rcc_regs[0] = 0x00000083u;
    for (int p = 0; p < 6; ++p) s->gpio_ext_idr[p] = 0xFFFFu;
    s->lcd_x0 = 0; s->lcd_x1 = SA_LCD_W - 1;
    s->lcd_y0 = 0; s->lcd_y1 = SA_LCD_H - 1;
    s->tuned_freq_hz = 10000000.0;
    s->noise_floor_dbm = -105.0;
    s->pe4302_atten_db = 0.0;
    s->tim2_base_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    s->tim2_timer    = timer_new_ns(QEMU_CLOCK_VIRTUAL, sa_tim2_cb, s);
    s->usb_timer     = timer_new_ns(QEMU_CLOCK_VIRTUAL, sa_usb_service, s);
    s->usb_sof_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, sa_usb_sof_tick, s);

    memory_region_init_io(&s->mmio_tim2, OBJECT(dev_soc), &sa_tim2_ops, s, "sa.tim2", 0x400);
    memory_region_add_subregion(sysmem, 0x40000000, &s->mmio_tim2);
    memory_region_init_io(&s->mmio_tim3, OBJECT(dev_soc), &sa_tim3_ops, s, "sa.tim3", 0x400);
    memory_region_add_subregion(sysmem, 0x40000400, &s->mmio_tim3);
    memory_region_init_io(&s->mmio_tim4, OBJECT(dev_soc), &sa_tim4_ops, s, "sa.tim4", 0x400);
    memory_region_add_subregion(sysmem, 0x40000800, &s->mmio_tim4);
    memory_region_init_io(&s->mmio_rtc, OBJECT(dev_soc), &sa_rtc_ops, s, "sa.rtc", 0x400);
    memory_region_add_subregion(sysmem, 0x40002800, &s->mmio_rtc);
    sa_add_simple(dev_soc, sysmem, &s->mmio_wwdg, s->wwdg_regs, ARRAY_SIZE(s->wwdg_regs), "sa.wwdg", 0x40002C00);
    sa_add_simple(dev_soc, sysmem, &s->mmio_iwdg, s->iwdg_regs, ARRAY_SIZE(s->iwdg_regs), "sa.iwdg", 0x40003000);
    memory_region_init_io(&s->mmio_spi2, OBJECT(dev_soc), &sa_spi2_ops, s, "sa.spi2", 0x400);
    memory_region_add_subregion(sysmem, 0x40003800, &s->mmio_spi2);
    sa_add_simple(dev_soc, sysmem, &s->mmio_spi3, s->spi3_regs, ARRAY_SIZE(s->spi3_regs), "sa.spi3", 0x40003C00);
    memory_region_init_io(&s->mmio_i2c1, OBJECT(dev_soc), &sa_i2c1_ops, s, "sa.i2c1", 0x400);
    memory_region_add_subregion(sysmem, 0x40005400, &s->mmio_i2c1);
    memory_region_init_io(&s->mmio_usb, OBJECT(dev_soc), &sa_usb_ops, s, "sa.usb", 0x400);
    memory_region_add_subregion(sysmem, 0x40005C00, &s->mmio_usb);
    memory_region_init_io(&s->mmio_usb_pma, OBJECT(dev_soc), &sa_usb_pma_ops, s, "sa.usb_pma", 0x400);
    memory_region_add_subregion(sysmem, 0x40006000, &s->mmio_usb_pma);
    sa_add_simple(dev_soc, sysmem, &s->mmio_pwr, s->pwr_regs, ARRAY_SIZE(s->pwr_regs), "sa.pwr", 0x40007000);
    sa_add_simple(dev_soc, sysmem, &s->mmio_dac, s->dac_regs, ARRAY_SIZE(s->dac_regs), "sa.dac", 0x40007400);
    sa_add_simple(dev_soc, sysmem, &s->mmio_syscfg, s->syscfg_regs, ARRAY_SIZE(s->syscfg_regs), "sa.syscfg", 0x40010000);
    sa_add_simple(dev_soc, sysmem, &s->mmio_exti, s->exti_regs, ARRAY_SIZE(s->exti_regs), "sa.exti", 0x40010400);
    sa_add_simple(dev_soc, sysmem, &s->mmio_tim1, s->tim1_regs, ARRAY_SIZE(s->tim1_regs), "sa.tim1", 0x40012C00);
    memory_region_init_io(&s->mmio_spi1, OBJECT(dev_soc), &sa_spi1_ops, s, "sa.spi1", 0x400);
    memory_region_add_subregion(sysmem, 0x40013000, &s->mmio_spi1);
    sa_add_simple(dev_soc, sysmem, &s->mmio_tim8, s->tim8_regs, ARRAY_SIZE(s->tim8_regs), "sa.tim8", 0x40013400);
    memory_region_init_io(&s->mmio_usart1, OBJECT(dev_soc), &sa_usart1_ops, s, "sa.usart1", 0x400);
    memory_region_add_subregion(sysmem, 0x40013800, &s->mmio_usart1);
    sa_add_simple(dev_soc, sysmem, &s->mmio_tim15, s->tim15_regs, ARRAY_SIZE(s->tim15_regs), "sa.tim15", 0x40014000);
    sa_add_simple(dev_soc, sysmem, &s->mmio_tim17, s->tim17_regs, ARRAY_SIZE(s->tim17_regs), "sa.tim17", 0x40014800);
    memory_region_init_io(&s->mmio_dma1, OBJECT(dev_soc), &sa_dma1_ops, s, "sa.dma1", 0x400);
    memory_region_add_subregion(sysmem, 0x40020000, &s->mmio_dma1);
    memory_region_init_io(&s->mmio_dma2, OBJECT(dev_soc), &sa_dma2_ops, s, "sa.dma2", 0x400);
    memory_region_add_subregion(sysmem, 0x40020400, &s->mmio_dma2);
    memory_region_init_io(&s->mmio_rcc, OBJECT(dev_soc), &sa_rcc_ops, s, "sa.rcc", 0x400);
    memory_region_add_subregion(sysmem, 0x40021000, &s->mmio_rcc);
    memory_region_init_io(&s->mmio_flash_ctrl, OBJECT(dev_soc), &sa_flash_ops, s, "sa.flash", 0x400);
    memory_region_add_subregion(sysmem, 0x40022000, &s->mmio_flash_ctrl);
    memory_region_init_io(&s->mmio_gpio, OBJECT(dev_soc), &sa_gpio_ops, s, "sa.gpio", 0x1800);
    memory_region_add_subregion(sysmem, 0x48000000, &s->mmio_gpio);
    memory_region_init_io(&s->mmio_adc, OBJECT(dev_soc), &sa_adc_ops, s, "sa.adc12", 0x400);
    memory_region_add_subregion(sysmem, 0x50000000, &s->mmio_adc);
    memory_region_init_io(&s->mmio_dwt, OBJECT(dev_soc), &sa_dwt_ops, s, "sa.dwt", 0x1000);
    memory_region_add_subregion_overlap(&s->armv7m.container, 0xE0001000, &s->mmio_dwt, 2);
    SaSimpleBank *dbgmcu_bank = g_new0(SaSimpleBank, 1);
    dbgmcu_bank->regs = s->dbgmcu_regs;
    dbgmcu_bank->count = ARRAY_SIZE(s->dbgmcu_regs);
    memory_region_init_io(&s->mmio_dbgmcu, OBJECT(dev_soc), &sa_simple_ops, dbgmcu_bank, "sa.dbgmcu", 0x1000);
    memory_region_add_subregion_overlap(&s->armv7m.container, 0xE0042000, &s->mmio_dbgmcu, 2);

    Chardev *cdc = qemu_chr_find("sacdc");
    if (cdc) {
        qemu_chr_fe_init(&s->cdc_chr, cdc, &error_abort);
        qemu_chr_fe_set_handlers(&s->cdc_chr, sa_cdc_can_receive, sa_cdc_receive, NULL, NULL, s, NULL, true);
    }
    Chardev *ctl = qemu_chr_find("sactl");
    if (ctl) {
        qemu_chr_fe_init(&s->ctl_chr, ctl, &error_abort);
        qemu_chr_fe_set_handlers(&s->ctl_chr, sa_ctl_can_receive, sa_ctl_receive, NULL, NULL, s, NULL, true);
    }
}

static void tinysa_soc_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    dc->realize = tinysa_soc_realize;
}

static const TypeInfo tinysa_soc_info = {
    .name          = TYPE_TINYSA_ULTRA_SOC,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TinySaSocState),
    .instance_init = tinysa_soc_init,
    .class_init    = tinysa_soc_class_init,
};

static void tinysa_ultra_init(MachineState *machine)
{
    Clock *sysclk = clock_new(OBJECT(machine), "SYSCLK");
    clock_set_hz(sysclk, SA_SYSCLK_HZ);

    DeviceState *soc = qdev_new(TYPE_TINYSA_ULTRA_SOC);
    object_property_add_child(OBJECT(machine), "soc", OBJECT(soc));
    qdev_connect_clock_in(soc, "sysclk", sysclk);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(soc), &error_fatal);

    if (machine->kernel_filename) {
        armv7m_load_kernel(TINYSA_ULTRA_SOC(soc)->armv7m.cpu,
                           machine->kernel_filename, 0, SA_FLASH_SIZE);
    }
}

static void tinysa_ultra_machine_init(MachineClass *mc)
{
    static const char * const valid_cpu_types[] = {
        ARM_CPU_TYPE_NAME("cortex-m4"),
        NULL
    };
    mc->desc = "tinySA Ultra / tinySA4 (STM32F303CCT6 Cortex-M4F + ST7796S + Virtual RF Front-End)";
    mc->init = tinysa_ultra_init;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-m4");
    mc->valid_cpu_types = valid_cpu_types;
}

static void tinysa_ultra_register_types(void)
{
    type_register_static(&tinysa_soc_info);
}

type_init(tinysa_ultra_register_types)
DEFINE_MACHINE("tinysa-ultra", tinysa_ultra_machine_init)
