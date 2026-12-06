#include <stddef.h>
#include <stdint.h>
#include "air/config.h"
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    air_config c;
    if (air_config_init(&c) < 0) return 0;
    air_config_parse(&c, (const char *)data, size, NULL, NULL);
    char out[1200];
    for (size_t i = 0; i < air_settings_count; i++) air_config_format(&c, i, out, sizeof out);
    air_config_free(&c);
    return 0;
}
