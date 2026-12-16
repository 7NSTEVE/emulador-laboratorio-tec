#include "adc_scale.h"

int adc_microvolts(uint16_t code, uint32_t reference_uv, uint32_t *out_uv) {
    if (code > 4095 || !reference_uv || !out_uv)
        return 0;

    // Round to nearest uV. The 64-bit product avoids intermediate overflow.
    *out_uv = (uint32_t)(((uint64_t)code * reference_uv + 2047) / 4095);
    return 1;
}
