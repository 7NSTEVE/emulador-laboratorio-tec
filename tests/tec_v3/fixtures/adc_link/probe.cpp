#include "adc_scale.h"
#include <cstdio>

int main() {
    uint32_t uv = 123;
    if (adc_microvolts(4096, 3300000, &uv) || uv != 123) return 1;
    if (adc_microvolts(100, 0, &uv) || uv != 123) return 2;
    if (adc_microvolts(100, 3300000, nullptr)) return 3;

    constexpr uint32_t refs[] = {1000000, 2500000, 3300000, 5000000};
    for (uint32_t ref : refs) {
        for (unsigned code = 0; code < 4096; ++code) {
            if (!adc_microvolts(static_cast<uint16_t>(code), ref, &uv)) return 4;
            std::printf("%lu %u %lu\n", static_cast<unsigned long>(ref), code,
                        static_cast<unsigned long>(uv));
        }
    }
}
