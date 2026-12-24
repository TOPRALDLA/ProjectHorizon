#ifndef TTOS_SHA256_H
#define TTOS_SHA256_H

#include <stddef.h>
#include <stdint.h>

struct sha256 {
    uint32_t state[8];
    uint64_t length;
    uint8_t block[64];
};

void sha256_init(struct sha256 *context);
void sha256_update(struct sha256 *context, const void *data, size_t size);
void sha256_final(struct sha256 *context, uint8_t digest[32]);
void hex_encode(const uint8_t *data, size_t size, char *output);

#endif
