/*
 * Shared internal interface between the virtual PL FPGA devices of the
 * xilinx-zynq-gds1000b QEMU machine (native Windows x64 / cross-platform).
 */
#ifndef HW_MISC_GDS1000B_VM_H
#define HW_MISC_GDS1000B_VM_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define TYPE_GDS1000B_LCDC      "gds1000b-lcdc"
#define TYPE_GDS1000B_IOFPGA    "gds1000b-iofpga"
#define TYPE_GDS1000B_FPGA_CORE "gds1000b-fpga-core"

#define GDS_FB_WIDTH            800
#define GDS_FB_HEIGHT           480
#define GDS_FB_RGB_BYTES        (GDS_FB_WIDTH * GDS_FB_HEIGHT * 3)
#define GDS_MAX_CH              4
#define GDS_MAX_SCREEN_SAMPLES  4096

/* LCDC <-> IOFPGA / FPGA-core coordination */
void gds1000b_lcdc_set_shm_name(const char *name);
uint64_t gds1000b_lcdc_render_frame(void);
void gds1000b_lcdc_get_status(uint32_t *enable_out,
                              uint32_t *l0_out,
                              uint32_t *l1_out,
                              uint32_t *l2_out,
                              uint64_t *dma_count_out,
                              const char **shm_name_out);
bool gds1000b_lcdc_channel_visible(int ch);
uint32_t gds1000b_lcdc_ch_disp_mask(void);
void gds1000b_lcdc_set_waveform_overlay(bool enabled);

/* FPGA core waveform & frequency counter injection */
void gds1000b_fpga_set_screen(int ch, double freq_hz,
                              const uint8_t *samples, size_t count);
bool gds1000b_fpga_get_screen(int ch, uint8_t *out_buf, size_t max_len,
                              size_t *out_len, double *out_freq_hz);
uint32_t gds1000b_fpga_active_mask(void);
uint32_t gds1000b_fpga_screen_seq(int ch);
uint32_t gds1000b_fpga_version(void);
void gds1000b_fpga_sync_ddr(int ch);
void gds1000b_fpga_set_signed_adc(bool is_signed);
bool gds1000b_fpga_is_signed_adc(void);

#endif /* HW_MISC_GDS1000B_VM_H */
