#include <stddef.h>
#include <stdint.h>
#include "nt/config.h"
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    nt_config c;
    if (nt_config_init(&c) < 0) return 0;
    nt_config_parse(&c, (const char *)data, size, NULL, NULL);
    char out[1200];
    for (size_t i = 0; i < nt_settings_count; i++) nt_config_format(&c, i, out, sizeof out);
    nt_config_free(&c);
    return 0;
}
