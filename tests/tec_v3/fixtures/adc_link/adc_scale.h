#ifndef TEC_TEST_ADC_SCALE_H
#define TEC_TEST_ADC_SCALE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Ideal 12-bit endpoint scaling (0..4095), not the transfer curve of a board.
// Return 1 on success. On invalid input leave the destination unmodified.
int adc_microvolts(uint16_t code, uint32_t reference_uv, uint32_t *out_uv);

#ifdef __cplusplus
}
#endif

#endif
