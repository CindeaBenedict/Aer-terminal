#include <stddef.h>
#include <stdint.h>
#include "aer/config.h"
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    aer_config c;
    if (aer_config_init(&c) < 0) return 0;
    aer_config_parse(&c, (const char *)data, size, NULL, NULL);
    char out[1200];
    for (size_t i = 0; i < aer_settings_count; i++) aer_config_format(&c, i, out, sizeof out);
    aer_config_free(&c);
    return 0;
}
