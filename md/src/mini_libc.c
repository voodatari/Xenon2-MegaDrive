// Lo mínimo que gcc puede llamar por su cuenta (copias y rellenos de estructuras).
#include <stdint.h>

typedef unsigned long size_t;

void* memcpy(void* dst, const void* src, size_t n) {
    uint8_t* d = dst;
    const uint8_t* s = src;
    while (n--) *d++ = *s++;
    return dst;
}

void* memset(void* dst, int c, size_t n) {
    uint8_t* d = dst;
    while (n--) *d++ = (uint8_t)c;
    return dst;
}
