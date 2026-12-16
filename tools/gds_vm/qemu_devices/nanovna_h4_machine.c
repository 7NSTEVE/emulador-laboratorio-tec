/*
 * Virtual NanoVNA-H4 (STM32F303CCT6 Cortex-M4F + ST7796S 480x320 RGB565 LCD
 * + Si5351A RF Synthesizer + TLV320AIC3204 Audio IF Codec + I2S2 Circular DMA
 * + STM32 USB-FS CDC Serial Shell + Win32 Shared Memory Framebuffer).
 *
 * Boots the unmodified official DiSlord/NanoVNA-D NanoVNA-H4 v1.2.46 binary
 * natively on Windows x64 inside qemu-system-arm.exe (zero WSL2, zero Python).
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

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define NV_FLASH_BASE      0x08000000ULL
#define NV_FLASH_SIZE      (256 * 1024)
#define NV_SRAM_BASE       0x20000000ULL
#define NV_SRAM_SIZE       (40 * 1024)
#define NV_CCM_BASE        0x10000000ULL
#define NV_CCM_SIZE        (8 * 1024)
#define NV_SYSMEM_BASE     0x1FFFF000ULL
#define NV_SYSMEM_SIZE     (4 * 1024)

#define NV_SYSCLK_HZ       72000000ULL
#define NV_LCD_W           480
#define NV_LCD_H           320
#define NV_LCD_PIXELS      (NV_LCD_W * NV_LCD_H)
#define NV_LCD_RGB_BYTES   (NV_LCD_PIXELS * 3)

/* STM32F303xC IRQ numbers (from ChibiOS STM32F3xx/stm32_isr.h) */
#define IRQ_DMA1_CH4       14
#define IRQ_TIM2           28
#define IRQ_TIM3           29
#define IRQ_USART1         37
#define IRQ_USB1_LP_REMAP  75
#define IRQ_USB1_LP_ORIG   20

/* USB EPR bits (STM32 USBv1) */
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

#define TYPE_NANOVNA_H4_SOC "nanovna-h4-soc"
typedef struct NanoVnaSocState NanoVnaSocState;
OBJECT_DECLARE_SIMPLE_TYPE(NanoVnaSocState, NANOVNA_H4_SOC)

typedef enum {
    DUT_LOAD50 = 0,
    DUT_OPEN,
    DUT_SHORT,
    DUT_RES,
    DUT_RC_SERIES,
    DUT_RLC_SERIES,
    DUT_THRU,
    DUT_ATTEN_DB,
    DUT_CUSTOM_S,
    DUT_TABLE,
} NanoVnaDutMode;

#define NV_MAX_DUT_PTS 256

struct NanoVnaSocState {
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
    MemoryRegion mmio_syscfg;
    MemoryRegion mmio_exti;
    MemoryRegion mmio_dac;
    MemoryRegion mmio_gpio;
    MemoryRegion mmio_adc;
    MemoryRegion mmio_tim2;
    MemoryRegion mmio_tim3;
    MemoryRegion mmio_spi1;
    MemoryRegion mmio_spi2;
    MemoryRegion mmio_i2c1;
    MemoryRegion mmio_dma1;
    MemoryRegion mmio_usb;
    MemoryRegion mmio_usb_pma;
    MemoryRegion mmio_usart1;
    MemoryRegion mmio_dbgmcu;

    /* Clocks / RCC / Flash / RTC / Misc */
    uint32_t rcc_regs[16];
    uint32_t flash_regs[16];
    uint32_t pwr_regs[4];
    uint32_t rtc_regs[32];
    uint32_t syscfg_regs[16];
    uint32_t exti_regs[16];
    uint32_t dac_regs[16];
    uint32_t dbgmcu_regs[8];

    /* GPIO A..F (6 ports x 12 regs) */
    uint32_t gpio_regs[6][12];
    uint16_t gpio_ext_idr[6]; /* active-low buttons on PA1..PA3 */

    /* ADC1 & ADC2 */
    uint32_t adc_regs[2][32];
    uint32_t adc_common[4];
    bool     touch_pressed;
    int      touch_x;
    int      touch_y;

    /* TIM2 (32-bit 100kHz ChibiOS ST) & TIM3 */
    uint32_t tim2_regs[24];
    uint32_t tim3_regs[24];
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
    uint16_t lcd_fb[NV_LCD_PIXELS];
    uint8_t  lcd_rgb[NV_LCD_RGB_BYTES];
    bool     lcd_ramrd_dummy;

    /* Win32 Shared Memory framebuffer (480x320x3 RGB888) */
    char     shm_name[128];
    uint8_t *shm_ptr;
#ifdef _WIN32
    HANDLE   shm_handle;
#endif

    /* SPI2 / I2S2 + DMA1 (7 channels) */
    uint32_t spi2_regs[8];
    uint32_t dma1_isr;
    struct {
        uint32_t ccr;
        uint32_t cndtr;
        uint32_t cpar;
        uint32_t cmar;
    } dma1_ch[7];
    QEMUTimer *i2s_timer;
    int      i2s_half;
    uint64_t i2s_irqs;

    /* I2C1 + Virtual Si5351A (0x60) + Virtual TLV320AIC3204 (0x18) */
    uint32_t i2c1_regs[12];
    uint8_t  i2c_addr;
    uint8_t  i2c_nbytes;
    uint8_t  i2c_buf[64];
    int      i2c_pos;
    uint8_t  si_regs[256];
    double   rf_freq_hz;
    uint8_t  aic_page;
    int      aic_channel; /* 0 = CH0 reflect S11 (IN3R), 1 = CH1 thru S21 (IN1R) */

    /* Virtual DUT RF S-parameter model */
    NanoVnaDutMode dut_mode;
    double   dut_p1; /* R (ohm) or atten (dB) or Re(S11) */
    double   dut_p2; /* C (pF) or Im(S11) */
    double   dut_p3; /* L (nH) or Re(S21) */
    double   dut_p4; /* Im(S21) */
    int      dut_table_n;
    double   dut_table_f[NV_MAX_DUT_PTS];
    double   dut_table_s11r[NV_MAX_DUT_PTS];
    double   dut_table_s11i[NV_MAX_DUT_PTS];
    double   dut_table_s21r[NV_MAX_DUT_PTS];
    double   dut_table_s21i[NV_MAX_DUT_PTS];

    /* USB-FS (0x40005C00) + PMA (512 bytes, 32-bit stride) */
    uint16_t usb_epr[8];
    uint16_t usb_cntr;
    uint16_t usb_istr;
    uint16_t usb_fnr;
    uint16_t usb_daddr;
    uint16_t usb_btable;
    uint16_t usb_pma[256]; /* 256 x 16-bit halfwords = 512 bytes */
    int      usb_enum_step; /* 0=idle, 1=wait_addr_zlp, 2=wait_cfg_zlp, 3=active */
    QEMUTimer *usb_timer;
    QEMUTimer *usb_sof_timer;

    /* CDC Host serial stream (vnacdc) */
    CharBackend cdc_chr;
    uint8_t  cdc_rx_q[4096];
    int      cdc_rx_head;
    int      cdc_rx_tail;

    /* Control channel (vnactl) */
    CharBackend ctl_chr;
    char     ctl_buf[32768];
    size_t   ctl_len;

    /* USART1 fallback */
    uint32_t usart1_regs[12];
};

static qemu_irq nv_irq(NanoVnaSocState *s, int n)
{
    return qdev_get_gpio_in(DEVICE(&s->armv7m), n);
}

/* ========================================================================= */
/* Win32 Shared Memory RGB888 Framebuffer (480x320x3)                        */
/* ========================================================================= */
static void nv_close_shm(NanoVnaSocState *s)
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

static bool nv_ensure_shm(NanoVnaSocState *s)
{
    if (s->shm_ptr) {
        return true;
    }
    if (!s->shm_name[0]) {
        return false;
    }
#ifdef _WIN32
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                  0, (DWORD)NV_LCD_RGB_BYTES, s->shm_name);
    if (!h) {
        return false;
    }
    void *p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, NV_LCD_RGB_BYTES);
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

static void nv_flush_lcd_to_shm(NanoVnaSocState *s)
{
    for (int i = 0; i < NV_LCD_PIXELS; ++i) {
        uint16_t px = s->lcd_fb[i];
        uint8_t r5 = (uint8_t)((px >> 11) & 0x1Fu);
        uint8_t g6 = (uint8_t)((px >> 5) & 0x3Fu);
        uint8_t b5 = (uint8_t)(px & 0x1Fu);
        s->lcd_rgb[i * 3 + 0] = (uint8_t)((r5 << 3) | (r5 >> 2));
        s->lcd_rgb[i * 3 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
        s->lcd_rgb[i * 3 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
    }
    if (nv_ensure_shm(s)) {
        memcpy(s->shm_ptr, s->lcd_rgb, NV_LCD_RGB_BYTES);
    }
    s->lcd_frame_seq++;
}

/* ========================================================================= */
/* ST7796S 480x320 RGB565 LCD State Machine (driven by SPI1 + DMA1_Ch3)      */
/* ========================================================================= */
static void st7796s_write_pixel_be16(NanoVnaSocState *s, uint16_t rgb565)
{
    if (s->lcd_cur_x < NV_LCD_W && s->lcd_cur_y < NV_LCD_H) {
        s->lcd_fb[s->lcd_cur_y * NV_LCD_W + s->lcd_cur_x] = rgb565;
        s->lcd_pixel_writes++;
    }
    if (s->lcd_cur_x >= s->lcd_x1) {
        s->lcd_cur_x = s->lcd_x0;
        if (s->lcd_cur_y >= s->lcd_y1) {
            s->lcd_cur_y = s->lcd_y0;
        } else {
            s->lcd_cur_y++;
        }
    } else {
        s->lcd_cur_x++;
    }
}

static uint16_t st7796s_read_pixel_be16(NanoVnaSocState *s)
{
    uint16_t px = 0;
    if (s->lcd_cur_x < NV_LCD_W && s->lcd_cur_y < NV_LCD_H) {
        px = s->lcd_fb[s->lcd_cur_y * NV_LCD_W + s->lcd_cur_x];
    }
    if (s->lcd_cur_x >= s->lcd_x1) {
        s->lcd_cur_x = s->lcd_x0;
        if (s->lcd_cur_y >= s->lcd_y1) {
            s->lcd_cur_y = s->lcd_y0;
        } else {
            s->lcd_cur_y++;
        }
    } else {
        s->lcd_cur_x++;
    }
    return px;
}

static void st7796s_spi_byte(NanoVnaSocState *s, uint8_t b)
{
    /* GPIOB bit 6 = LCD_CS (active low), bit 7 = LCD_CD (0=cmd, 1=data) */
    uint32_t gpiob_odr = s->gpio_regs[1][5];
    if (gpiob_odr & (1u << 6)) {
        return; /* CS high: not selected */
    }
    bool is_data = (gpiob_odr & (1u << 7)) != 0;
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

    if (s->lcd_cmd == 0x2Au) { /* CASET */
        if (s->lcd_param_idx < 4) {
            s->lcd_param[s->lcd_param_idx++] = b;
        }
        if (s->lcd_param_idx == 4) {
            s->lcd_x0 = (uint16_t)((s->lcd_param[0] << 8) | s->lcd_param[1]);
            s->lcd_x1 = (uint16_t)((s->lcd_param[2] << 8) | s->lcd_param[3]);
            if (s->lcd_x1 >= NV_LCD_W) s->lcd_x1 = NV_LCD_W - 1;
            if (s->lcd_x0 > s->lcd_x1) s->lcd_x0 = s->lcd_x1;
            s->lcd_cur_x = s->lcd_x0;
        }
    } else if (s->lcd_cmd == 0x2Bu) { /* RASET */
        if (s->lcd_param_idx < 4) {
            s->lcd_param[s->lcd_param_idx++] = b;
        }
        if (s->lcd_param_idx == 4) {
            s->lcd_y0 = (uint16_t)((s->lcd_param[0] << 8) | s->lcd_param[1]);
            s->lcd_y1 = (uint16_t)((s->lcd_param[2] << 8) | s->lcd_param[3]);
            if (s->lcd_y1 >= NV_LCD_H) s->lcd_y1 = NV_LCD_H - 1;
            if (s->lcd_y0 > s->lcd_y1) s->lcd_y0 = s->lcd_y1;
            s->lcd_cur_y = s->lcd_y0;
        }
    } else if (s->lcd_cmd == 0x2Cu) { /* RAMWR */
        if (!s->lcd_has_hi) {
            s->lcd_hi_byte = b;
            s->lcd_has_hi = true;
        } else {
            uint16_t px = (uint16_t)(((uint16_t)s->lcd_hi_byte << 8) | b);
            s->lcd_has_hi = false;
            st7796s_write_pixel_be16(s, px);
        }
    }
}

/* ========================================================================= */
/* Virtual Si5351A RF Frequency Decoder + DUT S-Parameter Solver             */
/* ========================================================================= */
static double si5351_decode_ms(const uint8_t *r, bool is_pll, int *rdiv_out)
{
    uint32_t p3 = ((uint32_t)(r[5] & 0xF0u) << 12) | ((uint32_t)r[0] << 8) | r[1];
    uint32_t p1 = ((uint32_t)(r[2] & 0x03u) << 16) | ((uint32_t)r[3] << 8) | r[4];
    uint32_t p2 = ((uint32_t)(r[5] & 0x0Fu) << 16) | ((uint32_t)r[6] << 8) | r[7];
    if (rdiv_out) {
        int rbits = (r[2] >> 4) & 0x07;
        *rdiv_out = 1 << rbits;
    }
    if (!is_pll && ((r[2] & 0x0Cu) == 0x0Cu)) {
        return 4.0; /* DIVBY4 mode */
    }
    if (p3 == 0) {
        p3 = 1;
    }
    return ((double)p1 + 512.0 + ((double)p2 / (double)p3)) / 128.0;
}

static void si5351_recompute_freq(NanoVnaSocState *s)
{
    /* NanoVNA uses PLLA (regs 26..33) + MS0 (regs 42..49) for RF stimulus CLK0 */
    double pll_mult = si5351_decode_ms(&s->si_regs[26], true, NULL);
    int rdiv = 1;
    double ms0_div = si5351_decode_ms(&s->si_regs[42], false, &rdiv);
    if (pll_mult > 10.0 && pll_mult < 90.0 && ms0_div >= 4.0 && rdiv >= 1) {
        double f_pll = 26000000.0 * pll_mult;
        double f_out = f_pll / (ms0_div * (double)rdiv);
        if (f_out >= 1000.0 && f_out <= 350000000.0) {
            s->rf_freq_hz = f_out;
        }
    }
}

static void nv_eval_dut_sparam(const NanoVnaSocState *s, double freq_hz, int ch,
                               double *re_out, double *im_out)
{
    const double z0 = 50.0;
    double s11_r = 0.0, s11_i = 0.0;
    double s21_r = 0.0, s21_i = 0.0;
    double w = 2.0 * M_PI * (freq_hz > 1.0 ? freq_hz : 50000.0);

    switch (s->dut_mode) {
    case DUT_LOAD50:
        s11_r = 0.0; s11_i = 0.0;
        break;
    case DUT_OPEN:
        s11_r = 1.0; s11_i = 0.0;
        break;
    case DUT_SHORT:
        s11_r = -1.0; s11_i = 0.0;
        break;
    case DUT_RES: {
        double r = s->dut_p1;
        s11_r = (r - z0) / (r + z0);
        s11_i = 0.0;
        break;
    }
    case DUT_RC_SERIES: {
        double r = s->dut_p1;
        double c = s->dut_p2 * 1e-12;
        double x = (c > 0.0) ? (-1.0 / (w * c)) : 0.0;
        /* Gamma = (Z - Z0) / (Z + Z0) */
        double nr = r - z0, ni = x;
        double dr = r + z0, di = x;
        double den = dr * dr + di * di;
        if (den > 1e-18) {
            s11_r = (nr * dr + ni * di) / den;
            s11_i = (ni * dr - nr * di) / den;
        }
        break;
    }
    case DUT_RLC_SERIES: {
        double r = s->dut_p1;
        double l = s->dut_p3 * 1e-9;
        double c = s->dut_p2 * 1e-12;
        double x = w * l - ((c > 0.0) ? (1.0 / (w * c)) : 0.0);
        double nr = r - z0, ni = x;
        double dr = r + z0, di = x;
        double den = dr * dr + di * di;
        if (den > 1e-18) {
            s11_r = (nr * dr + ni * di) / den;
            s11_i = (ni * dr - nr * di) / den;
        }
        break;
    }
    case DUT_THRU:
        s11_r = 0.0; s11_i = 0.0;
        s21_r = 1.0; s21_i = 0.0;
        break;
    case DUT_ATTEN_DB: {
        double g = pow(10.0, -fabs(s->dut_p1) / 20.0);
        s11_r = 0.0; s11_i = 0.0;
        s21_r = g;   s21_i = 0.0;
        break;
    }
    case DUT_CUSTOM_S:
        s11_r = s->dut_p1; s11_i = s->dut_p2;
        s21_r = s->dut_p3; s21_i = s->dut_p4;
        break;
    case DUT_TABLE:
        if (s->dut_table_n > 0) {
            int n = s->dut_table_n;
            if (freq_hz <= s->dut_table_f[0] || n == 1) {
                s11_r = s->dut_table_s11r[0]; s11_i = s->dut_table_s11i[0];
                s21_r = s->dut_table_s21r[0]; s21_i = s->dut_table_s21i[0];
            } else if (freq_hz >= s->dut_table_f[n - 1]) {
                s11_r = s->dut_table_s11r[n - 1]; s11_i = s->dut_table_s11i[n - 1];
                s21_r = s->dut_table_s21r[n - 1]; s21_i = s->dut_table_s21i[n - 1];
            } else {
                int lo = 0, hi = n - 1;
                while (hi - lo > 1) {
                    int mid = (lo + hi) >> 1;
                    if (s->dut_table_f[mid] <= freq_hz) lo = mid;
                    else hi = mid;
                }
                double df = s->dut_table_f[hi] - s->dut_table_f[lo];
                double alpha = (df > 1e-9) ? ((freq_hz - s->dut_table_f[lo]) / df) : 0.0;
                s11_r = s->dut_table_s11r[lo] + alpha * (s->dut_table_s11r[hi] - s->dut_table_s11r[lo]);
                s11_i = s->dut_table_s11i[lo] + alpha * (s->dut_table_s11i[hi] - s->dut_table_s11i[lo]);
                s21_r = s->dut_table_s21r[lo] + alpha * (s->dut_table_s21r[hi] - s->dut_table_s21r[lo]);
                s21_i = s->dut_table_s21i[lo] + alpha * (s->dut_table_s21i[hi] - s->dut_table_s21i[lo]);
            }
        }
        break;
    }

    if (ch == 0) {
        *re_out = s11_r;
        *im_out = s11_i;
    } else {
        *re_out = s21_r;
        *im_out = s21_i;
    }
}

/* ========================================================================= */
/* I2S2 Circular DMA1 Channel 4 -> Real 192 kHz / 12 kHz IF Audio Samples    */
/* ========================================================================= */
static void nv_i2s_dma_tick(void *opaque)
{
    NanoVnaSocState *s = opaque;
    uint32_t ccr = s->dma1_ch[3].ccr;
    if ((ccr & 1u) == 0) {
        return; /* DMA1_Ch4 disabled */
    }
    uint32_t total_hwords = s->dma1_ch[3].cndtr;
    uint32_t base_addr = s->dma1_ch[3].cmar;
    if (total_hwords < 8 || total_hwords > 4096) {
        timer_mod(s->i2s_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 250000);
        return;
    }

    /* Half-buffer has total_hwords/2 int16 values = total_hwords/4 stereo pairs (48 pairs) */
    uint32_t half_hwords = total_hwords / 2;
    uint32_t pairs = half_hwords / 2;
    uint32_t dst_addr = base_addr + (s->i2s_half ? (half_hwords * 2u) : 0u);

    double gr = 0.0, gi = 0.0;
    nv_eval_dut_sparam(s, s->rf_freq_hz, s->aic_channel, &gr, &gi);

    int16_t buf[512];
    uint32_t n = (pairs <= 256) ? pairs : 256;
    const double step = 2.0 * M_PI * (12000.0 / 192000.0);
    const double amp = 12000.0;
    for (uint32_t i = 0; i < n; ++i) {
        double w = step * ((double)i + 0.5);
        double sw = sin(w);
        double cw = cos(w);
        double ref = amp * cw;
        double smp = amp * (gr * cw + gi * sw);
        if (smp > 30000.0) smp = 30000.0;
        if (smp < -30000.0) smp = -30000.0;
        buf[i * 2 + 0] = (int16_t)lrint(ref);
        buf[i * 2 + 1] = (int16_t)lrint(smp);
    }
    address_space_write(&address_space_memory, dst_addr, MEMTXATTRS_UNSPECIFIED,
                        buf, n * 4u);

    /* Channel 4 flags: GIF4=bit12, TCIF4=bit13, HTIF4=bit14 */
    uint32_t flag = s->i2s_half ? (1u << 13) : (1u << 14);
    s->dma1_isr |= flag | (1u << 12);
    s->i2s_half ^= 1;
    s->i2s_irqs++;

    bool irq_en = ((s->dma1_isr & (1u << 13)) && (ccr & (1u << 1))) ||
                  ((s->dma1_isr & (1u << 14)) && (ccr & (1u << 2)));
    if (irq_en) {
        qemu_irq_raise(nv_irq(s, IRQ_DMA1_CH4));
    }

    /* 48 stereo pairs @ 192 kHz = 250 us virtual time */
    timer_mod(s->i2s_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 250000);
}

/* ========================================================================= */
/* STM32F303 USB-FS CDC Serial Shell (0x40005C00 + PMA 0x40006000, IRQ 75)   */
/* ========================================================================= */
static int nv_usb_irq_num(const NanoVnaSocState *s)
{
    /* SYSCFG->CFGR1 bit 5 = USB_IT_RMP */
    return (s->syscfg_regs[0] & (1u << 5)) ? IRQ_USB1_LP_REMAP : IRQ_USB1_LP_ORIG;
}

static void nv_usb_update_irq(NanoVnaSocState *s)
{
    /* Recompute ISTR CTR bit from EPR[0..7] */
    s->usb_istr &= ~(ISTR_CTR | ISTR_DIR | 0x0Fu);
    for (int ep = 0; ep < 8; ++ep) {
        if (s->usb_epr[ep] & EPR_CTR_RX) {
            s->usb_istr |= ISTR_CTR | ISTR_DIR | (uint16_t)ep;
            break;
        }
        if (s->usb_epr[ep] & EPR_CTR_TX) {
            s->usb_istr |= ISTR_CTR | (uint16_t)ep;
            break;
        }
    }
    bool pending = ((s->usb_istr & ISTR_CTR) && (s->usb_cntr & CNTR_CTRM)) ||
                   ((s->usb_istr & ISTR_SOF) && (s->usb_cntr & CNTR_SOFM)) ||
                   ((s->usb_istr & ISTR_RESET) && (s->usb_cntr & CNTR_RESETM));
    qemu_set_irq(nv_irq(s, nv_usb_irq_num(s)), pending ? 1 : 0);
}

static void nv_usb_sof_tick(void *opaque)
{
    NanoVnaSocState *s = opaque;
    if (s->usb_enum_step != 3 || (s->usb_cntr & (CNTR_FRES | CNTR_PDWN)) != 0) {
        return;
    }
    s->usb_fnr = (uint16_t)((s->usb_fnr + 1u) & 0x07FFu);
    if (s->usb_cntr & CNTR_SOFM) {
        s->usb_istr |= ISTR_SOF;
        nv_usb_update_irq(s);
    }
    timer_mod(s->usb_sof_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 2000000LL);
}

static void nv_usb_pma_write_bytes(NanoVnaSocState *s, uint16_t pma_off,
                                   const uint8_t *src, size_t len)
{
    for (size_t i = 0; i < len; i += 2) {
        uint16_t hw = src[i];
        if (i + 1 < len) {
            hw |= (uint16_t)((uint16_t)src[i + 1] << 8);
        }
        size_t idx = (pma_off + i) >> 1;
        if (idx < 256) {
            s->usb_pma[idx] = hw;
        }
    }
}

static void nv_usb_pma_read_bytes(const NanoVnaSocState *s, uint16_t pma_off,
                                  uint8_t *dst, size_t len)
{
    for (size_t i = 0; i < len; i += 2) {
        size_t idx = (pma_off + i) >> 1;
        uint16_t hw = (idx < 256) ? s->usb_pma[idx] : 0;
        dst[i] = (uint8_t)(hw & 0xFFu);
        if (i + 1 < len) {
            dst[i + 1] = (uint8_t)((hw >> 8) & 0xFFu);
        }
    }
}

static void nv_usb_inject_setup(NanoVnaSocState *s, const uint8_t setup8[8])
{
    uint16_t btable_idx = (s->usb_btable >> 1);
    uint16_t rx_addr = s->usb_pma[(btable_idx + 2) & 0xFFu];
    nv_usb_pma_write_bytes(s, rx_addr, setup8, 8);
    s->usb_pma[(btable_idx + 3) & 0xFFu] = (uint16_t)((s->usb_pma[(btable_idx + 3) & 0xFFu] & ~0x03FFu) | 8u);
    s->usb_epr[0] = (uint16_t)((s->usb_epr[0] & ~EPR_STAT_RX_MASK) | EPR_STAT_RX_NAK | EPR_SETUP | EPR_CTR_RX);
    nv_usb_update_irq(s);
}

static void nv_usb_try_pump_cdc_rx(NanoVnaSocState *s)
{
    if (s->usb_enum_step != 3) {
        return;
    }
    if (s->cdc_rx_head == s->cdc_rx_tail) {
        return;
    }
    if ((s->usb_epr[1] & EPR_STAT_RX_MASK) != EPR_STAT_RX_VALID ||
        (s->usb_epr[1] & EPR_CTR_RX)) {
        return;
    }
    uint8_t pkt[64];
    size_t n = 0;
    while (n < sizeof(pkt) && s->cdc_rx_head != s->cdc_rx_tail) {
        pkt[n++] = s->cdc_rx_q[s->cdc_rx_head];
        s->cdc_rx_head = (s->cdc_rx_head + 1) % (int)sizeof(s->cdc_rx_q);
    }
    uint16_t btable_idx = (uint16_t)((s->usb_btable >> 1) + 4u); /* EP1 descriptor */
    uint16_t rx_addr = s->usb_pma[(btable_idx + 2) & 0xFFu];
    nv_usb_pma_write_bytes(s, rx_addr, pkt, n);
    s->usb_pma[(btable_idx + 3) & 0xFFu] =
        (uint16_t)((s->usb_pma[(btable_idx + 3) & 0xFFu] & ~0x03FFu) | (n & 0x03FFu));
    s->usb_epr[1] = (uint16_t)((s->usb_epr[1] & ~(EPR_STAT_RX_MASK | EPR_SETUP)) | EPR_STAT_RX_NAK | EPR_CTR_RX);
    nv_usb_update_irq(s);
}

static void nv_usb_service(void *opaque)
{
    NanoVnaSocState *s = opaque;
    if ((s->usb_cntr & (CNTR_FRES | CNTR_PDWN)) != 0 || !(s->usb_cntr & CNTR_CTRM)) {
        return;
    }

    /* Step 0 -> Step 1: Send USB RESET first if not done, then SET_ADDRESS(1)
     * Note: STM32 USBv1 hardware accepts SETUP tokens on CONTROL EP0 even when STAT_RX == NAK! */
    if (s->usb_enum_step == 0 && (s->usb_epr[0] & EPR_STAT_RX_MASK) != 0 &&
        !(s->usb_epr[0] & EPR_CTR_RX)) {
        static const uint8_t set_addr[8] = {0x00, 0x05, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
        s->usb_enum_step = 1;
        nv_usb_inject_setup(s, set_addr);
        return;
    }

    /* Complete EP0 IN ZLP for SET_ADDRESS / SET_CONFIGURATION */
    if ((s->usb_epr[0] & EPR_STAT_TX_MASK) == EPR_STAT_TX_VALID && !(s->usb_epr[0] & EPR_CTR_TX)) {
        s->usb_epr[0] = (uint16_t)((s->usb_epr[0] & ~EPR_STAT_TX_MASK) | EPR_STAT_TX_NAK | EPR_CTR_TX);
        nv_usb_update_irq(s);
        timer_mod(s->usb_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 500000);
        return;
    }

    /* Step 1 -> Step 2: Once DADDR has address 1 and EP0 is not busy, send SET_CONFIGURATION(1) */
    if (s->usb_enum_step == 1 && (s->usb_daddr & 0x7Fu) == 1 &&
        (s->usb_epr[0] & EPR_STAT_RX_MASK) != 0 &&
        !(s->usb_epr[0] & EPR_CTR_RX)) {
        static const uint8_t set_cfg[8] = {0x00, 0x09, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
        s->usb_enum_step = 2;
        nv_usb_inject_setup(s, set_cfg);
        return;
    }

    /* Step 2 -> Step 3: Configuration active once EP1 is configured and EP0 ZLP done */
    if (s->usb_enum_step == 2 && (s->usb_epr[1] & 0x0Fu) == 1 &&
        !(s->usb_epr[0] & EPR_CTR_TX) && !(s->usb_epr[0] & EPR_CTR_RX)) {
        s->usb_enum_step = 3;
        timer_mod(s->usb_sof_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000000LL);
    }

    /* Pump EP1 IN (firmware -> host CDC TCP) */
    if (s->usb_enum_step == 3 &&
        (s->usb_epr[1] & EPR_STAT_TX_MASK) == EPR_STAT_TX_VALID &&
        !(s->usb_epr[1] & EPR_CTR_TX)) {
        uint16_t btable_idx = (uint16_t)((s->usb_btable >> 1) + 4u);
        uint16_t tx_addr = s->usb_pma[(btable_idx + 0) & 0xFFu];
        uint16_t tx_cnt  = s->usb_pma[(btable_idx + 1) & 0xFFu] & 0x03FFu;
        if (tx_cnt > 64) tx_cnt = 64;
        if (tx_cnt > 0 && qemu_chr_fe_backend_connected(&s->cdc_chr)) {
            uint8_t pkt[64];
            nv_usb_pma_read_bytes(s, tx_addr, pkt, tx_cnt);
            qemu_chr_fe_write_all(&s->cdc_chr, pkt, (int)tx_cnt);
        }
        s->usb_epr[1] = (uint16_t)((s->usb_epr[1] & ~EPR_STAT_TX_MASK) | EPR_STAT_TX_NAK | EPR_CTR_TX);
        nv_usb_update_irq(s);
    }

    /* Pump EP1 OUT (host CDC TCP -> firmware) */
    nv_usb_try_pump_cdc_rx(s);
}

static int nv_cdc_can_receive(void *opaque)
{
    NanoVnaSocState *s = opaque;
    int used = (s->cdc_rx_tail - s->cdc_rx_head + (int)sizeof(s->cdc_rx_q)) % (int)sizeof(s->cdc_rx_q);
    return (int)sizeof(s->cdc_rx_q) - 1 - used;
}

static void nv_cdc_receive(void *opaque, const uint8_t *buf, int size)
{
    NanoVnaSocState *s = opaque;
    for (int i = 0; i < size; ++i) {
        int next = (s->cdc_rx_tail + 1) % (int)sizeof(s->cdc_rx_q);
        if (next == s->cdc_rx_head) {
            break;
        }
        s->cdc_rx_q[s->cdc_rx_tail] = buf[i];
        s->cdc_rx_tail = next;
    }
    nv_usb_try_pump_cdc_rx(s);
}

/* ========================================================================= */
/* Control Channel (vnactl): STATUS, SHM, FRAME, DUT, BTN, TOUCH             */
/* ========================================================================= */
static void nv_ctl_reply(NanoVnaSocState *s, const char *msg)
{
    if (qemu_chr_fe_backend_connected(&s->ctl_chr)) {
        qemu_chr_fe_write_all(&s->ctl_chr, (const uint8_t *)msg, (int)strlen(msg));
    }
}

static void nv_handle_ctl_line(NanoVnaSocState *s, char *line)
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
                 "OK ready=%d usb_enum=%d epr0=0x%04x epr1=0x%04x cntr=0x%04x pc=0x%08x freq_hz=%.1f aic_ch=%d lcd_px=%llu i2s_irqs=%llu dut_mode=%d shm=%s\n",
                 (s->usb_enum_step == 3 && s->lcd_pixel_writes > 0) ? 1 : 0,
                 s->usb_enum_step, s->usb_epr[0], s->usb_epr[1], s->usb_cntr, cur_pc,
                 s->rf_freq_hz, s->aic_channel,
                 (unsigned long long)s->lcd_pixel_writes,
                 (unsigned long long)s->i2s_irqs,
                 (int)s->dut_mode,
                 s->shm_name[0] ? s->shm_name : "none");
        nv_ctl_reply(s, reply);
    } else if (strncmp(line, "SHM ", 4) == 0) {
        const char *name = line + 4;
        while (*name == ' ') name++;
        nv_close_shm(s);
        g_strlcpy(s->shm_name, name, sizeof(s->shm_name));
        bool ok = nv_ensure_shm(s);
        if (ok) {
            nv_flush_lcd_to_shm(s);
        }
        snprintf(reply, sizeof(reply), "%s shm=%s w=%d h=%d\n",
                 ok ? "OK" : "ERR", s->shm_name, NV_LCD_W, NV_LCD_H);
        nv_ctl_reply(s, reply);
    } else if (strcmp(line, "FRAME") == 0) {
        nv_flush_lcd_to_shm(s);
        snprintf(reply, sizeof(reply), "OK seq=%llu px=%llu w=%d h=%d\n",
                 (unsigned long long)s->lcd_frame_seq,
                 (unsigned long long)s->lcd_pixel_writes,
                 NV_LCD_W, NV_LCD_H);
        nv_ctl_reply(s, reply);
    } else if (strncmp(line, "DUT ", 4) == 0) {
        char mode[32] = {0};
        double p1 = 0, p2 = 0, p3 = 0, p4 = 0;
        int n = sscanf(line + 4, "%31s %lf %lf %lf %lf", mode, &p1, &p2, &p3, &p4);
        if (n >= 1) {
            if (strcmp(mode, "load50") == 0) s->dut_mode = DUT_LOAD50;
            else if (strcmp(mode, "open") == 0) s->dut_mode = DUT_OPEN;
            else if (strcmp(mode, "short") == 0) s->dut_mode = DUT_SHORT;
            else if (strcmp(mode, "res") == 0) { s->dut_mode = DUT_RES; s->dut_p1 = p1; }
            else if (strcmp(mode, "rc_series") == 0) { s->dut_mode = DUT_RC_SERIES; s->dut_p1 = p1; s->dut_p2 = p2; }
            else if (strcmp(mode, "rlc_series") == 0) { s->dut_mode = DUT_RLC_SERIES; s->dut_p1 = p1; s->dut_p2 = p2; s->dut_p3 = p3; }
            else if (strcmp(mode, "thru") == 0) s->dut_mode = DUT_THRU;
            else if (strcmp(mode, "atten") == 0) { s->dut_mode = DUT_ATTEN_DB; s->dut_p1 = p1; }
            else if (strcmp(mode, "custom") == 0) {
                s->dut_mode = DUT_CUSTOM_S;
                s->dut_p1 = p1; s->dut_p2 = p2; s->dut_p3 = p3; s->dut_p4 = p4;
            }
            snprintf(reply, sizeof(reply), "OK dut=%s p1=%.6g p2=%.6g p3=%.6g p4=%.6g\n",
                     mode, s->dut_p1, s->dut_p2, s->dut_p3, s->dut_p4);
            nv_ctl_reply(s, reply);
        } else {
            nv_ctl_reply(s, "ERR bad DUT args\n");
        }
    } else if (strcmp(line, "DUT_TABLE_CLEAR") == 0) {
        s->dut_table_n = 0;
        s->dut_mode = DUT_TABLE;
        nv_ctl_reply(s, "OK dut_table_n=0\n");
    } else if (strncmp(line, "DUT_TABLE_ADD ", 14) == 0) {
        double fk = 0, r11 = 0, i11 = 0, r21 = 0, i21 = 0;
        if (sscanf(line + 14, "%lf %lf %lf %lf %lf", &fk, &r11, &i11, &r21, &i21) == 5 &&
            s->dut_table_n < NV_MAX_DUT_PTS) {
            int idx = s->dut_table_n++;
            s->dut_table_f[idx] = fk;
            s->dut_table_s11r[idx] = r11;
            s->dut_table_s11i[idx] = i11;
            s->dut_table_s21r[idx] = r21;
            s->dut_table_s21i[idx] = i21;
            s->dut_mode = DUT_TABLE;
            snprintf(reply, sizeof(reply), "OK dut_table_n=%d\n", s->dut_table_n);
            nv_ctl_reply(s, reply);
        } else {
            nv_ctl_reply(s, "ERR bad DUT_TABLE_ADD\n");
        }
    } else if (strncmp(line, "DUT_TABLE ", 10) == 0) {
        /* Format: DUT_TABLE f0,s11r0,s11i0,s21r0,s21i0;f1,s11r1,... */
        s->dut_table_n = 0;
        const char *p = line + 10;
        while (*p && s->dut_table_n < NV_MAX_DUT_PTS) {
            while (*p == ' ' || *p == ';') p++;
            if (!*p) break;
            double fk = 0, r11 = 0, i11 = 0, r21 = 0, i21 = 0;
            int consumed = 0;
            if (sscanf(p, "%lf,%lf,%lf,%lf,%lf%n", &fk, &r11, &i11, &r21, &i21, &consumed) == 5 && consumed > 0) {
                int idx = s->dut_table_n++;
                s->dut_table_f[idx] = fk;
                s->dut_table_s11r[idx] = r11;
                s->dut_table_s11i[idx] = i11;
                s->dut_table_s21r[idx] = r21;
                s->dut_table_s21i[idx] = i21;
                p += consumed;
            } else {
                break;
            }
        }
        if (s->dut_table_n > 0) {
            s->dut_mode = DUT_TABLE;
            snprintf(reply, sizeof(reply), "OK dut_table_n=%d\n", s->dut_table_n);
            nv_ctl_reply(s, reply);
        } else {
            nv_ctl_reply(s, "ERR bad DUT_TABLE\n");
        }
    } else if (strncmp(line, "BTN ", 4) == 0) {
        /* BTN left|push|right 1|0 (active-low on PA1, PA2, PA3) */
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
                nv_ctl_reply(s, "OK\n");
            } else {
                nv_ctl_reply(s, "ERR unknown btn\n");
            }
        } else {
            nv_ctl_reply(s, "ERR bad BTN\n");
        }
    } else if (strncmp(line, "TOUCH ", 6) == 0) {
        /* TOUCH <x> <y> <pressed:0|1> (480x320 logical LCD coordinates) */
        int tx = 0, ty = 0, pressed = 0;
        if (sscanf(line + 6, "%d %d %d", &tx, &ty, &pressed) == 3) {
            if (tx < 0) tx = 0;
            if (tx >= NV_LCD_W) tx = NV_LCD_W - 1;
            if (ty < 0) ty = 0;
            if (ty >= NV_LCD_H) ty = NV_LCD_H - 1;
            s->touch_x = tx;
            s->touch_y = ty;
            s->touch_pressed = (pressed != 0);
            snprintf(reply, sizeof(reply), "OK touch=%d,%d pressed=%d\n",
                     s->touch_x, s->touch_y, s->touch_pressed ? 1 : 0);
            nv_ctl_reply(s, reply);
        } else {
            nv_ctl_reply(s, "ERR bad TOUCH args\n");
        }
    } else {
        nv_ctl_reply(s, "ERR unknown cmd\n");
    }
}

static int nv_ctl_can_receive(void *opaque)
{
    NanoVnaSocState *s = opaque;
    return (int)(sizeof(s->ctl_buf) - 1 - s->ctl_len);
}

static void nv_ctl_receive(void *opaque, const uint8_t *buf, int size)
{
    NanoVnaSocState *s = opaque;
    for (int i = 0; i < size; ++i) {
        char c = (char)buf[i];
        if (c == '\n') {
            s->ctl_buf[s->ctl_len] = '\0';
            nv_handle_ctl_line(s, s->ctl_buf);
            s->ctl_len = 0;
        } else if (s->ctl_len + 1 < sizeof(s->ctl_buf)) {
            s->ctl_buf[s->ctl_len++] = c;
        }
    }
}

/* ========================================================================= */
/* MMIO Handlers for STM32F303 Peripherals                                   */
/* ========================================================================= */

/* RCC (0x40021000) */
static uint64_t nv_rcc_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->rcc_regs)) return 0;
    return s->rcc_regs[idx];
}

static void nv_rcc_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->rcc_regs)) return;
    uint32_t v = (uint32_t)val;
    if (idx == 0) { /* CR */
        if (v & (1u << 0))  v |= (1u << 1);  /* HSION -> HSIRDY */
        if (v & (1u << 16)) v |= (1u << 17); /* HSEON -> HSERDY */
        if (v & (1u << 24)) v |= (1u << 25); /* PLLON -> PLLRDY */
    } else if (idx == 1) { /* CFGR */
        uint32_t sw = v & 0x3u;
        v = (v & ~0xCu) | (sw << 2); /* SWS = SW immediately */
    } else if (idx == 8) { /* BDCR (+0x20) */
        if (v & (1u << 0)) v |= (1u << 1); /* LSEON -> LSERDY */
    } else if (idx == 9) { /* CSR (+0x24) */
        if (v & (1u << 0)) v |= (1u << 1); /* LSION -> LSIRDY */
    }
    s->rcc_regs[idx] = v;
}

static const MemoryRegionOps nv_rcc_ops = {
    .read = nv_rcc_read, .write = nv_rcc_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* FLASH Controller (0x40022000) */
static uint64_t nv_flash_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 3) return 0; /* SR: never BSY */
    return (idx < ARRAY_SIZE(s->flash_regs)) ? s->flash_regs[idx] : 0;
}

static void nv_flash_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->flash_regs)) return;
    s->flash_regs[idx] = (uint32_t)val;
    if (idx == 4 && (val & (1u << 1)) && (val & (1u << 6))) { /* CR: PER & STRT */
        uint32_t ar = s->flash_regs[5];
        if (ar >= NV_FLASH_BASE && ar + 2048 <= NV_FLASH_BASE + NV_FLASH_SIZE) {
            uint8_t *fp = memory_region_get_ram_ptr(&s->flash);
            memset(fp + (ar - NV_FLASH_BASE), 0xFF, 2048);
        }
        s->flash_regs[4] &= ~(1u << 6);
    }
}

static const MemoryRegionOps nv_flash_ops = {
    .read = nv_flash_read, .write = nv_flash_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* RTC (0x40002800) */
static uint64_t nv_rtc_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->rtc_regs)) return 0;
    if (idx == 3) { /* ISR */
        uint32_t v = s->rtc_regs[3] | (1u << 5) | (1u << 4); /* RSF | INITS */
        if (v & (1u << 7)) v |= (1u << 6); /* INIT -> INITF */
        return v;
    }
    return s->rtc_regs[idx];
}

static void nv_rtc_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < ARRAY_SIZE(s->rtc_regs)) s->rtc_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps nv_rtc_ops = {
    .read = nv_rtc_read, .write = nv_rtc_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* Generic small backing array for PWR/SYSCFG/EXTI/DAC/DBGMCU */
typedef struct SimpleRegBank {
    uint32_t *regs;
    size_t count;
} SimpleRegBank;

static uint64_t nv_simple_read(void *opaque, hwaddr off, unsigned size)
{
    SimpleRegBank *b = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    return (idx < b->count) ? b->regs[idx] : 0;
}

static void nv_simple_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    SimpleRegBank *b = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < b->count) b->regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps nv_simple_ops = {
    .read = nv_simple_read, .write = nv_simple_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* GPIO A..F (0x48000000 .. 0x480017FF) */
static uint64_t nv_gpio_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    unsigned port = (unsigned)(off >> 10);
    unsigned reg = (unsigned)((off & 0x3FFu) >> 2);
    if (port >= 6 || reg >= 12) return 0;
    if (reg == 4) { /* IDR */
        /* For output pins return ODR; for input pins return ext_idr */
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

static void nv_gpio_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    unsigned port = (unsigned)(off >> 10);
    unsigned reg = (unsigned)((off & 0x3FFu) >> 2);
    if (port >= 6 || reg >= 12) return;
    uint32_t v = (uint32_t)val;
    if (reg == 6) { /* BSRR */
        uint32_t set_bits = v & 0xFFFFu;
        uint32_t clr_bits = (v >> 16) & 0xFFFFu;
        s->gpio_regs[port][5] = (s->gpio_regs[port][5] & ~clr_bits) | set_bits;
    } else if (reg == 10) { /* BRR */
        s->gpio_regs[port][5] &= ~(v & 0xFFFFu);
    } else {
        s->gpio_regs[port][reg] = v;
    }
}

static const MemoryRegionOps nv_gpio_ops = {
    .read = nv_gpio_read, .write = nv_gpio_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ADC1 & ADC2 (0x50000000 .. 0x500003FF) */
static uint64_t nv_adc_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    if (off >= 0x300) {
        uint32_t idx = (uint32_t)((off - 0x300) >> 2);
        return (idx < 4) ? s->adc_common[idx] : 0;
    }
    unsigned unit = (off >= 0x100) ? 1u : 0u;
    unsigned reg = (unsigned)((off & 0xFFu) >> 2);
    if (reg >= 32) return 0;
    if (reg == 16) { /* DR (+0x40) */
        s->adc_regs[unit][0] &= ~(1u << 2); /* clear EOC */
        if (unit == 0) return 2450u; /* VBAT ~4.0V */
        if (!s->touch_pressed) return 0u;
        uint32_t sq1 = (s->adc_regs[unit][12] >> 6) & 0x1Fu; /* SQR1.SQ1 (+0x30) */
        if (sq1 == 12u || sq1 == 1u) {
            return (uint32_t)((s->touch_x * 3800) / (NV_LCD_W - 1) + 150);
        }
        if (sq1 == 11u || sq1 == 2u) {
            return (uint32_t)((s->touch_y * 3800) / (NV_LCD_H - 1) + 150);
        }
        return 2048u;
    }
    return s->adc_regs[unit][reg];
}

static void nv_adc_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    if (off >= 0x300) {
        uint32_t idx = (uint32_t)((off - 0x300) >> 2);
        if (idx < 4) s->adc_common[idx] = (uint32_t)val;
        return;
    }
    unsigned unit = (off >= 0x100) ? 1u : 0u;
    unsigned reg = (unsigned)((off & 0xFFu) >> 2);
    if (reg >= 32) return;
    uint32_t v = (uint32_t)val;
    if (reg == 0) { /* ISR: write-1-to-clear */
        s->adc_regs[unit][0] &= ~v;
    } else if (reg == 2) { /* CR (+0x08) */
        if (v & (1u << 31)) { /* ADCAL: complete immediately */
            v &= ~(1u << 31);
        }
        if (v & (1u << 0)) { /* ADEN -> ADRDY */
            s->adc_regs[unit][0] |= (1u << 0);
        }
        if (v & (1u << 2)) { /* ADSTART -> immediate EOC + EOS */
            s->adc_regs[unit][0] |= (1u << 2) | (1u << 3);
            v &= ~(1u << 2);
        }
        s->adc_regs[unit][2] = v;
    } else {
        s->adc_regs[unit][reg] = v;
    }
}

static const MemoryRegionOps nv_adc_ops = {
    .read = nv_adc_read, .write = nv_adc_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* TIM2 (0x40000000): 32-bit 100kHz free-running ChibiOS tickless system timer */
static uint32_t nv_tim2_now_ticks(const NanoVnaSocState *s)
{
    int64_t dt_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - s->tim2_base_ns;
    if (dt_ns < 0) dt_ns = 0;
    uint32_t psc = s->tim2_regs[10] & 0xFFFFu; /* PSC (+0x28) */
    uint64_t div = (uint64_t)(psc + 1u);
    /* TIM2 clock = 72 MHz => ticks = dt_ns * 72 / (1000 * div) */
    return (uint32_t)((((uint64_t)dt_ns) * 72ULL) / (1000ULL * div));
}

static void nv_tim2_arm(NanoVnaSocState *s)
{
    if (!(s->tim2_regs[0] & 1u) || !(s->tim2_regs[3] & 2u)) { /* CEN & CC1IE */
        timer_del(s->tim2_timer);
        return;
    }
    uint32_t now = nv_tim2_now_ticks(s);
    uint32_t ccr1 = s->tim2_regs[13]; /* CCR1 (+0x34) */
    int32_t diff = (int32_t)(ccr1 - now);
    uint32_t psc = s->tim2_regs[10] & 0xFFFFu;
    int64_t ns_per_tick = ((int64_t)(psc + 1u) * 1000LL) / 72LL;
    if (ns_per_tick < 10) ns_per_tick = 10;
    int64_t delay_ns = (diff <= 0) ? 1000LL : ((int64_t)diff * ns_per_tick);
    if (delay_ns > 5000000000LL) delay_ns = 5000000000LL;
    timer_mod(s->tim2_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + delay_ns);
}

static void nv_tim2_cb(void *opaque)
{
    NanoVnaSocState *s = opaque;
    s->tim2_regs[4] |= (1u << 1); /* SR |= CC1IF */
    if (s->tim2_regs[3] & (1u << 1)) {
        qemu_irq_raise(nv_irq(s, IRQ_TIM2));
    }
}

static uint64_t nv_tim2_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->tim2_regs)) return 0;
    if (idx == 9) return nv_tim2_now_ticks(s); /* CNT (+0x24) */
    return s->tim2_regs[idx];
}

static void nv_tim2_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->tim2_regs)) return;
    uint32_t v = (uint32_t)val;
    if (idx == 4) { /* SR (+0x10): write 0 to clear */
        s->tim2_regs[4] &= v;
        if (!(s->tim2_regs[4] & 2u)) {
            qemu_irq_lower(nv_irq(s, IRQ_TIM2));
        }
        return;
    }
    if (idx == 5 && (v & 1u)) { /* EGR UG */
        s->tim2_base_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        return;
    }
    s->tim2_regs[idx] = v;
    if (idx == 0 || idx == 3 || idx == 10 || idx == 13) {
        nv_tim2_arm(s);
    }
}

static const MemoryRegionOps nv_tim2_ops = {
    .read = nv_tim2_read, .write = nv_tim2_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* TIM3 (0x40000400) */
static uint64_t nv_tim3_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx >= ARRAY_SIZE(s->tim3_regs)) return 0;
    if (idx == 9) { /* CNT */
        return (uint32_t)((qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) / 1000000LL) & 0xFFFFu);
    }
    return s->tim3_regs[idx];
}

static void nv_tim3_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < ARRAY_SIZE(s->tim3_regs)) s->tim3_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps nv_tim3_ops = {
    .read = nv_tim3_read, .write = nv_tim3_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* SPI1 (0x40013000) -> ST7796S LCD */
static uint64_t nv_spi1_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 2) return 0x0002u | (s->spi1_rx_ready ? 0x0001u : 0u); /* SR: TXE | RXNE(when data arrived), BSY=0 */
    if (idx == 3) { /* DR */
        s->spi1_rx_ready = false;
        if (s->lcd_cmd == 0x2Eu) {
            if (s->lcd_ramrd_dummy) {
                s->lcd_ramrd_dummy = false;
                return 0x00u;
            }
            return st7796s_read_pixel_be16(s);
        }
        return 0xFFu;
    }
    return (idx < ARRAY_SIZE(s->spi1_regs)) ? s->spi1_regs[idx] : 0;
}

static void nv_spi1_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 3) { /* DR */
        s->spi1_rx_ready = true;
        if (size == 1) {
            st7796s_spi_byte(s, (uint8_t)(val & 0xFFu));
        } else {
            st7796s_spi_byte(s, (uint8_t)(val & 0xFFu));
            st7796s_spi_byte(s, (uint8_t)((val >> 8) & 0xFFu));
        }
        return;
    }
    if (idx < ARRAY_SIZE(s->spi1_regs)) s->spi1_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps nv_spi1_ops = {
    .read = nv_spi1_read, .write = nv_spi1_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* SPI2 / I2S2 (0x40003800) */
static uint64_t nv_spi2_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 2) return 0x0002u; /* SR: TXE */
    return (idx < ARRAY_SIZE(s->spi2_regs)) ? s->spi2_regs[idx] : 0;
}

static void nv_spi2_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < ARRAY_SIZE(s->spi2_regs)) s->spi2_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps nv_spi2_ops = {
    .read = nv_spi2_read, .write = nv_spi2_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* I2C1 (0x40005400) -> Virtual Si5351A (0x60) & TLV320AIC3204 (0x18) */
static uint64_t nv_i2c1_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 6) { /* ISR (+0x18): TXE | TXIS | RXNE | TC (never BUSY, never NACK) */
        return (1u << 0) | (1u << 1) | (1u << 2) | (1u << 6);
    }
    if (idx == 9) { /* RXDR (+0x24) */
        return 0x00u; /* Si5351A status 0 = PLL locked */
    }
    return (idx < ARRAY_SIZE(s->i2c1_regs)) ? s->i2c1_regs[idx] : 0;
}

static void nv_i2c1_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    uint32_t v = (uint32_t)val;
    if (idx < ARRAY_SIZE(s->i2c1_regs)) s->i2c1_regs[idx] = v;

    if (idx == 1 && (v & (1u << 13))) { /* CR2 START */
        s->i2c_addr = (uint8_t)((v >> 1) & 0x7Fu);
        s->i2c_nbytes = (uint8_t)((v >> 16) & 0xFFu);
        s->i2c_pos = 0;
    } else if (idx == 10) { /* TXDR (+0x28) */
        if (s->i2c_pos < (int)sizeof(s->i2c_buf)) {
            s->i2c_buf[s->i2c_pos++] = (uint8_t)(v & 0xFFu);
        }
        if (s->i2c_pos >= (int)s->i2c_nbytes && s->i2c_nbytes >= 2) {
            uint8_t reg0 = s->i2c_buf[0];
            if (s->i2c_addr == 0x60u) { /* Si5351A */
                for (int k = 1; k < s->i2c_pos; ++k) {
                    s->si_regs[(reg0 + k - 1) & 0xFFu] = s->i2c_buf[k];
                }
                si5351_recompute_freq(s);
            } else if (s->i2c_addr == 0x18u) { /* TLV320AIC3204 */
                for (int k = 1; k < s->i2c_pos; ++k) {
                    uint8_t r = (uint8_t)(reg0 + k - 1);
                    uint8_t d = s->i2c_buf[k];
                    if (r == 0x00u) {
                        s->aic_page = d;
                    } else if (s->aic_page == 1u && r == 0x37u) {
                        /* IN1R (bits 7:6) => CH1 thru S21; IN3R (bits 3:2) => CH0 reflect S11 */
                        s->aic_channel = ((d & 0xC0u) != 0) ? 1 : 0;
                    }
                }
            }
        }
    }
}

static const MemoryRegionOps nv_i2c1_ops = {
    .read = nv_i2c1_read, .write = nv_i2c1_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* DMA1 (0x40020000): Ch2/Ch3 for SPI1 LCD, Ch4 for I2S2 circular RX */
static void nv_dma1_run_lcd_tx(NanoVnaSocState *s)
{
    uint32_t ccr   = s->dma1_ch[2].ccr;
    uint32_t cnt   = s->dma1_ch[2].cndtr;
    uint32_t maddr = s->dma1_ch[2].cmar;
    bool minc  = (ccr & (1u << 7)) != 0;
    uint32_t msize = (ccr >> 10) & 3u; /* 0=8-bit, 1=16-bit */
    uint32_t step = (msize == 1u) ? 2u : 1u;

    for (uint32_t i = 0; i < cnt; ++i) {
        uint32_t addr = minc ? (maddr + i * step) : maddr;
        uint8_t tmp[2] = {0, 0};
        address_space_read(&address_space_memory, addr, MEMTXATTRS_UNSPECIFIED, tmp, step);
        if (step == 1u) {
            st7796s_spi_byte(s, tmp[0]);
        } else {
            st7796s_spi_byte(s, tmp[0]);
            st7796s_spi_byte(s, tmp[1]);
        }
    }
    s->dma1_ch[2].cndtr = 0;
    s->dma1_isr |= (1u << 8) | (1u << 9); /* GIF3 | TCIF3 */
}

static void nv_dma1_run_lcd_rx(NanoVnaSocState *s)
{
    uint32_t ccr   = s->dma1_ch[1].ccr;
    uint32_t cnt   = s->dma1_ch[1].cndtr;
    uint32_t maddr = s->dma1_ch[1].cmar;
    bool minc  = (ccr & (1u << 7)) != 0;
    uint32_t msize = (ccr >> 10) & 3u;
    uint32_t step = (msize == 1u) ? 2u : 1u;

    for (uint32_t i = 0; i < cnt; ) {
        if (step == 1u && i + 1 < cnt) {
            uint16_t px = st7796s_read_pixel_be16(s);
            uint8_t b[2] = { (uint8_t)(px >> 8), (uint8_t)(px & 0xFFu) };
            address_space_write(&address_space_memory, minc ? (maddr + i) : maddr,
                                MEMTXATTRS_UNSPECIFIED, b, 2);
            i += 2;
        } else {
            uint16_t px = st7796s_read_pixel_be16(s);
            uint8_t b[2] = { (uint8_t)(px >> 8), (uint8_t)(px & 0xFFu) };
            address_space_write(&address_space_memory, minc ? (maddr + i * step) : maddr,
                                MEMTXATTRS_UNSPECIFIED, b, step);
            i += 1;
        }
    }
    s->dma1_ch[1].cndtr = 0;
    s->dma1_isr |= (1u << 4) | (1u << 5); /* GIF2 | TCIF2 */
}

static uint64_t nv_dma1_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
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

static void nv_dma1_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t v = (uint32_t)val;
    if (off == 0x04) { /* IFCR */
        s->dma1_isr &= ~v;
        if (!(s->dma1_isr & ((1u << 13) | (1u << 14)))) {
            qemu_irq_lower(nv_irq(s, IRQ_DMA1_CH4));
        }
        return;
    }
    if (off >= 0x08) {
        unsigned ch = (unsigned)((off - 0x08) / 0x14);
        unsigned reg = (unsigned)(((off - 0x08) % 0x14) >> 2);
        if (ch < 7) {
            if (reg == 0) {
                uint32_t prev = s->dma1_ch[ch].ccr;
                s->dma1_ch[ch].ccr = v;
                if (!(prev & 1u) && (v & 1u)) { /* EN 0 -> 1 */
                    if (ch == 2 && s->dma1_ch[2].cpar == 0x4001300Cu) {
                        nv_dma1_run_lcd_tx(s);
                    } else if (ch == 1 && s->dma1_ch[1].cpar == 0x4001300Cu) {
                        nv_dma1_run_lcd_rx(s);
                    } else if (ch == 3 && s->dma1_ch[3].cpar == 0x4000380Cu) {
                        s->i2s_half = 0;
                        timer_mod(s->i2s_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 250000);
                    }
                } else if ((prev & 1u) && !(v & 1u) && ch == 3) {
                    timer_del(s->i2s_timer);
                }
            } else if (reg == 1) {
                s->dma1_ch[ch].cndtr = v;
            } else if (reg == 2) {
                s->dma1_ch[ch].cpar = v;
            } else if (reg == 3) {
                s->dma1_ch[ch].cmar = v;
            }
        }
    }
}

static const MemoryRegionOps nv_dma1_ops = {
    .read = nv_dma1_read, .write = nv_dma1_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* USB-FS Registers (0x40005C00) */
static uint64_t nv_usb_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < 8) return s->usb_epr[idx];
    if (off == 0x40) return s->usb_cntr;
    if (off == 0x44) return s->usb_istr;
    if (off == 0x48) return s->usb_fnr;
    if (off == 0x4C) return s->usb_daddr;
    if (off == 0x50) return s->usb_btable;
    return 0;
}

static void nv_usb_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint16_t v = (uint16_t)(val & 0xFFFFu);
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < 8) {
        /* STM32 USB EPR semantics:
         *  - CTR_RX (0x8000), CTR_TX (0x0080): rc_w0 (0 clears, 1 keeps)
         *  - STAT_RX (0x3000), STAT_TX (0x0030), DTOG_RX (0x4000), DTOG_TX (0x0040): toggle on write 1
         *  - SETUP (0x0800): read-only
         *  - EP_TYPE (0x0600), EP_KIND (0x0100), EA (0x000F): R/W
         */
        uint16_t cur = s->usb_epr[idx];
        uint16_t rc_w0 = (uint16_t)(cur & (v | ~(EPR_CTR_RX | EPR_CTR_TX)) & (EPR_CTR_RX | EPR_CTR_TX));
        uint16_t tog_mask = EPR_STAT_RX_MASK | EPR_STAT_TX_MASK | EPR_DTOG_RX | EPR_DTOG_TX;
        uint16_t toggled = (uint16_t)((cur ^ (v & tog_mask)) & tog_mask);
        uint16_t rw_mask = EPR_EP_TYPE_MASK | EPR_EP_KIND | EPR_EA_MASK;
        uint16_t rw = (uint16_t)(v & rw_mask);
        uint16_t ro = (uint16_t)(cur & EPR_SETUP);
        if (!(rc_w0 & EPR_CTR_RX)) {
            ro = 0; /* Clear SETUP when CTR_RX is cleared */
        }
        s->usb_epr[idx] = (uint16_t)(rc_w0 | toggled | rw | ro);
        nv_usb_update_irq(s);
        timer_mod(s->usb_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 200000);
        return;
    }
    if (off == 0x40) { /* CNTR */
        s->usb_cntr = v;
        if (v & CNTR_FRES) {
            s->usb_enum_step = 0;
            timer_del(s->usb_sof_timer);
            memset(s->usb_epr, 0, sizeof(s->usb_epr));
        } else if (v & CNTR_CTRM) {
            timer_mod(s->usb_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000000);
        }
        nv_usb_update_irq(s);
    } else if (off == 0x44) { /* ISTR: rc_w0 */
        s->usb_istr &= (uint16_t)(v | ISTR_CTR | ISTR_DIR | 0x0Fu);
        nv_usb_update_irq(s);
    } else if (off == 0x4C) { /* DADDR */
        s->usb_daddr = v;
        if ((v & 0x7Fu) == 1 && s->usb_enum_step == 1) {
            timer_mod(s->usb_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 500000);
        }
    } else if (off == 0x50) { /* BTABLE */
        s->usb_btable = v & 0xFFF8u;
    }
}

static const MemoryRegionOps nv_usb_ops = {
    .read = nv_usb_read, .write = nv_usb_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* USB PMA (0x40006000, 1024-byte address window -> 256 x 16-bit halfwords at 32-bit stride) */
static uint64_t nv_usb_pma_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    return (idx < 256) ? s->usb_pma[idx] : 0;
}

static void nv_usb_pma_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < 256) s->usb_pma[idx] = (uint16_t)(val & 0xFFFFu);
}

static const MemoryRegionOps nv_usb_pma_ops = {
    .read = nv_usb_pma_read, .write = nv_usb_pma_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* USART1 (0x40013800): STM32F3 USARTv2 (ISR at +0x1C always TXE|TC) */
static uint64_t nv_usart1_read(void *opaque, hwaddr off, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx == 7) return (1u << 6) | (1u << 7); /* ISR: TC | TXE */
    return (idx < ARRAY_SIZE(s->usart1_regs)) ? s->usart1_regs[idx] : 0;
}

static void nv_usart1_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    NanoVnaSocState *s = opaque;
    uint32_t idx = (uint32_t)(off >> 2);
    if (idx < ARRAY_SIZE(s->usart1_regs)) s->usart1_regs[idx] = (uint32_t)val;
}

static const MemoryRegionOps nv_usart1_ops = {
    .read = nv_usart1_read, .write = nv_usart1_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ========================================================================= */
/* SoC Initialization & Machine Registration                                 */
/* ========================================================================= */
static void nanovna_soc_init(Object *obj)
{
    NanoVnaSocState *s = NANOVNA_H4_SOC(obj);
    object_initialize_child(obj, "armv7m", &s->armv7m, TYPE_ARMV7M);
    s->sysclk = qdev_init_clock_in(DEVICE(s), "sysclk", NULL, NULL, 0);
    s->refclk = qdev_init_clock_in(DEVICE(s), "refclk", NULL, NULL, 0);
}

static void nanovna_soc_realize(DeviceState *dev_soc, Error **errp)
{
    NanoVnaSocState *s = NANOVNA_H4_SOC(dev_soc);
    MemoryRegion *sysmem = get_system_memory();
    Error *err = NULL;

    clock_set_mul_div(s->refclk, 8, 1);
    clock_set_source(s->refclk, s->sysclk);

    /* Flash (RAM-backed initialized to 0xFF like erased STM32 flash, aliased at 0x0) */
    memory_region_init_ram(&s->flash, OBJECT(dev_soc), "nanovna.flash", NV_FLASH_SIZE, &err);
    if (err) { error_propagate(errp, err); return; }
    memset(memory_region_get_ram_ptr(&s->flash), 0xFF, NV_FLASH_SIZE);
    memory_region_init_alias(&s->flash_alias, OBJECT(dev_soc), "nanovna.flash.alias",
                             &s->flash, 0, NV_FLASH_SIZE);
    memory_region_add_subregion(sysmem, NV_FLASH_BASE, &s->flash);
    memory_region_add_subregion(sysmem, 0, &s->flash_alias);

    memory_region_init_ram(&s->sram, OBJECT(dev_soc), "nanovna.sram", NV_SRAM_SIZE, &err);
    if (err) { error_propagate(errp, err); return; }
    memory_region_add_subregion(sysmem, NV_SRAM_BASE, &s->sram);

    memory_region_init_ram(&s->ccm, OBJECT(dev_soc), "nanovna.ccm", NV_CCM_SIZE, &err);
    if (err) { error_propagate(errp, err); return; }
    memory_region_add_subregion(sysmem, NV_CCM_BASE, &s->ccm);

    /* System memory / STM32F303 UID at 0x1FFFF7AC..0x1FFFF7B7 */
    memory_region_init_ram(&s->sysmem, OBJECT(dev_soc), "nanovna.sysmem", NV_SYSMEM_SIZE, &err);
    if (err) { error_propagate(errp, err); return; }
    uint32_t *uid = (uint32_t *)((uint8_t *)memory_region_get_ram_ptr(&s->sysmem) + 0x7AC);
    uid[0] = 0x4E414E4Fu;
    uid[1] = 0x564E4148u;
    uid[2] = 0x00000004u;
    *(uint16_t *)((uint8_t *)memory_region_get_ram_ptr(&s->sysmem) + 0x7CC) = 256u;
    memory_region_add_subregion(sysmem, NV_SYSMEM_BASE, &s->sysmem);

    /* Cortex-M4F CPU + NVIC (96 IRQs) */
    DeviceState *armv7m = DEVICE(&s->armv7m);
    qdev_prop_set_uint32(armv7m, "num-irq", 96);
    qdev_prop_set_uint8(armv7m, "num-prio-bits", 4);
    qdev_prop_set_string(armv7m, "cpu-type", ARM_CPU_TYPE_NAME("cortex-m4"));
    qdev_prop_set_bit(armv7m, "enable-bitband", true);
    qdev_connect_clock_in(armv7m, "cpuclk", s->sysclk);
    qdev_connect_clock_in(armv7m, "refclk", s->refclk);
    object_property_set_link(OBJECT(&s->armv7m), "memory", OBJECT(sysmem), &error_abort);
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->armv7m), errp)) {
        return;
    }

    /* Reset peripheral state */
    s->rcc_regs[0] = 0x00000083u; /* HSION | HSIRDY */
    for (int p = 0; p < 6; ++p) s->gpio_ext_idr[p] = 0xFFFFu; /* pull-up inactive buttons */
    s->lcd_x0 = 0; s->lcd_x1 = NV_LCD_W - 1;
    s->lcd_y0 = 0; s->lcd_y1 = NV_LCD_H - 1;
    s->rf_freq_hz = 50000000.0;
    s->dut_mode = DUT_LOAD50;
    s->tim2_base_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    s->tim2_timer    = timer_new_ns(QEMU_CLOCK_VIRTUAL, nv_tim2_cb, s);
    s->i2s_timer     = timer_new_ns(QEMU_CLOCK_VIRTUAL, nv_i2s_dma_tick, s);
    s->usb_timer     = timer_new_ns(QEMU_CLOCK_VIRTUAL, nv_usb_service, s);
    s->usb_sof_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, nv_usb_sof_tick, s);

    /* Register STM32F303 peripheral MMIO windows */
    memory_region_init_io(&s->mmio_tim2, OBJECT(dev_soc), &nv_tim2_ops, s, "stm32f3.tim2", 0x400);
    memory_region_add_subregion(sysmem, 0x40000000, &s->mmio_tim2);

    memory_region_init_io(&s->mmio_tim3, OBJECT(dev_soc), &nv_tim3_ops, s, "stm32f3.tim3", 0x400);
    memory_region_add_subregion(sysmem, 0x40000400, &s->mmio_tim3);

    memory_region_init_io(&s->mmio_rtc, OBJECT(dev_soc), &nv_rtc_ops, s, "stm32f3.rtc", 0x400);
    memory_region_add_subregion(sysmem, 0x40002800, &s->mmio_rtc);

    memory_region_init_io(&s->mmio_spi2, OBJECT(dev_soc), &nv_spi2_ops, s, "stm32f3.spi2", 0x400);
    memory_region_add_subregion(sysmem, 0x40003800, &s->mmio_spi2);

    memory_region_init_io(&s->mmio_i2c1, OBJECT(dev_soc), &nv_i2c1_ops, s, "stm32f3.i2c1", 0x400);
    memory_region_add_subregion(sysmem, 0x40005400, &s->mmio_i2c1);

    memory_region_init_io(&s->mmio_usb, OBJECT(dev_soc), &nv_usb_ops, s, "stm32f3.usb", 0x400);
    memory_region_add_subregion(sysmem, 0x40005C00, &s->mmio_usb);

    memory_region_init_io(&s->mmio_usb_pma, OBJECT(dev_soc), &nv_usb_pma_ops, s, "stm32f3.usb_pma", 0x400);
    memory_region_add_subregion(sysmem, 0x40006000, &s->mmio_usb_pma);

    SimpleRegBank *pwr_b = g_new0(SimpleRegBank, 1);
    pwr_b->regs = s->pwr_regs; pwr_b->count = ARRAY_SIZE(s->pwr_regs);
    memory_region_init_io(&s->mmio_pwr, OBJECT(dev_soc), &nv_simple_ops, pwr_b, "stm32f3.pwr", 0x400);
    memory_region_add_subregion(sysmem, 0x40007000, &s->mmio_pwr);

    SimpleRegBank *dac_b = g_new0(SimpleRegBank, 1);
    dac_b->regs = s->dac_regs; dac_b->count = ARRAY_SIZE(s->dac_regs);
    memory_region_init_io(&s->mmio_dac, OBJECT(dev_soc), &nv_simple_ops, dac_b, "stm32f3.dac", 0x400);
    memory_region_add_subregion(sysmem, 0x40007400, &s->mmio_dac);

    SimpleRegBank *syscfg_b = g_new0(SimpleRegBank, 1);
    syscfg_b->regs = s->syscfg_regs; syscfg_b->count = ARRAY_SIZE(s->syscfg_regs);
    memory_region_init_io(&s->mmio_syscfg, OBJECT(dev_soc), &nv_simple_ops, syscfg_b, "stm32f3.syscfg", 0x400);
    memory_region_add_subregion(sysmem, 0x40010000, &s->mmio_syscfg);

    SimpleRegBank *exti_b = g_new0(SimpleRegBank, 1);
    exti_b->regs = s->exti_regs; exti_b->count = ARRAY_SIZE(s->exti_regs);
    memory_region_init_io(&s->mmio_exti, OBJECT(dev_soc), &nv_simple_ops, exti_b, "stm32f3.exti", 0x400);
    memory_region_add_subregion(sysmem, 0x40010400, &s->mmio_exti);

    memory_region_init_io(&s->mmio_spi1, OBJECT(dev_soc), &nv_spi1_ops, s, "stm32f3.spi1", 0x400);
    memory_region_add_subregion(sysmem, 0x40013000, &s->mmio_spi1);

    memory_region_init_io(&s->mmio_usart1, OBJECT(dev_soc), &nv_usart1_ops, s, "stm32f3.usart1", 0x400);
    memory_region_add_subregion(sysmem, 0x40013800, &s->mmio_usart1);

    memory_region_init_io(&s->mmio_dma1, OBJECT(dev_soc), &nv_dma1_ops, s, "stm32f3.dma1", 0x400);
    memory_region_add_subregion(sysmem, 0x40020000, &s->mmio_dma1);

    memory_region_init_io(&s->mmio_rcc, OBJECT(dev_soc), &nv_rcc_ops, s, "stm32f3.rcc", 0x400);
    memory_region_add_subregion(sysmem, 0x40021000, &s->mmio_rcc);

    memory_region_init_io(&s->mmio_flash_ctrl, OBJECT(dev_soc), &nv_flash_ops, s, "stm32f3.flash", 0x400);
    memory_region_add_subregion(sysmem, 0x40022000, &s->mmio_flash_ctrl);

    memory_region_init_io(&s->mmio_gpio, OBJECT(dev_soc), &nv_gpio_ops, s, "stm32f3.gpio", 0x1800);
    memory_region_add_subregion(sysmem, 0x48000000, &s->mmio_gpio);

    memory_region_init_io(&s->mmio_adc, OBJECT(dev_soc), &nv_adc_ops, s, "stm32f3.adc12", 0x400);
    memory_region_add_subregion(sysmem, 0x50000000, &s->mmio_adc);

    SimpleRegBank *dbg_b = g_new0(SimpleRegBank, 1);
    dbg_b->regs = s->dbgmcu_regs; dbg_b->count = ARRAY_SIZE(s->dbgmcu_regs);
    memory_region_init_io(&s->mmio_dbgmcu, OBJECT(dev_soc), &nv_simple_ops, dbg_b, "stm32f3.dbgmcu", 0x400);
    memory_region_add_subregion(sysmem, 0xE0042000, &s->mmio_dbgmcu);

    /* Attach chardevs if provided: vnacdc (USB CDC shell) & vnactl (control bridge) */
    Chardev *cdc = qemu_chr_find("vnacdc");
    if (cdc) {
        qemu_chr_fe_init(&s->cdc_chr, cdc, &error_abort);
        qemu_chr_fe_set_handlers(&s->cdc_chr, nv_cdc_can_receive, nv_cdc_receive, NULL, NULL, s, NULL, true);
    }
    Chardev *ctl = qemu_chr_find("vnactl");
    if (ctl) {
        qemu_chr_fe_init(&s->ctl_chr, ctl, &error_abort);
        qemu_chr_fe_set_handlers(&s->ctl_chr, nv_ctl_can_receive, nv_ctl_receive, NULL, NULL, s, NULL, true);
    }
}

static void nanovna_soc_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    dc->realize = nanovna_soc_realize;
}

static const TypeInfo nanovna_soc_info = {
    .name          = TYPE_NANOVNA_H4_SOC,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(NanoVnaSocState),
    .instance_init = nanovna_soc_init,
    .class_init    = nanovna_soc_class_init,
};

static void nanovna_h4_init(MachineState *machine)
{
    Clock *sysclk = clock_new(OBJECT(machine), "SYSCLK");
    clock_set_hz(sysclk, NV_SYSCLK_HZ);

    DeviceState *soc = qdev_new(TYPE_NANOVNA_H4_SOC);
    object_property_add_child(OBJECT(machine), "soc", OBJECT(soc));
    qdev_connect_clock_in(soc, "sysclk", sysclk);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(soc), &error_fatal);

    if (machine->kernel_filename) {
        armv7m_load_kernel(NANOVNA_H4_SOC(soc)->armv7m.cpu,
                           machine->kernel_filename,
                           0, NV_FLASH_SIZE);
    }
}

static void nanovna_h4_machine_init(MachineClass *mc)
{
    static const char * const valid_cpu_types[] = {
        ARM_CPU_TYPE_NAME("cortex-m4"),
        NULL
    };
    mc->desc = "NanoVNA-H4 (STM32F303CCT6 Cortex-M4F + ST7796S + Si5351A + TLV320AIC3204)";
    mc->init = nanovna_h4_init;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-m4");
    mc->valid_cpu_types = valid_cpu_types;
}

static void nanovna_h4_register_types(void)
{
    type_register_static(&nanovna_soc_info);
}

type_init(nanovna_h4_register_types)
DEFINE_MACHINE("nanovna-h4", nanovna_h4_machine_init)
