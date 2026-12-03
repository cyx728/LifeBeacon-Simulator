#pragma once
#include <stdint.h>
static inline int esp_efuse_mac_get_default(uint8_t mac[6])
{
    const uint8_t example[] = {0x02,0x4c,0x42,0x48,0x54,0x4d};
    for (int i=0;i<6;++i) mac[i]=example[i];
    return 0;
}