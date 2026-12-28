#pragma once
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef struct {
    u16 year, month, day, hour, minute, second;
    u32 microsecond;
} ScePspDateTime;
