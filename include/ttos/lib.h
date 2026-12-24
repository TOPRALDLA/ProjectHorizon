#ifndef TTOS_LIB_H
#define TTOS_LIB_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ALIGN_UP(v, a) (((v) + (a) - 1) & ~((uint64_t)(a) - 1))
#define ALIGN_DOWN(v, a) ((v) & ~((uint64_t)(a) - 1))

void *memset(void *destination, int value, size_t size);
void *memcpy(void *destination, const void *source, size_t size);
void *memmove(void *destination, const void *source, size_t size);
int memcmp(const void *left, const void *right, size_t size);
size_t strlen(const char *text);
int strcmp(const char *left, const char *right);
int strncmp(const char *left, const char *right, size_t size);
void strlcpy(char *destination, const char *source, size_t size);
bool parse_u64(const char *text, uint64_t *value);

int vsnprintf(char *buffer, size_t size, const char *format, va_list arguments);
int snprintf(char *buffer, size_t size, const char *format, ...)
    __attribute__((format(printf, 3, 4)));

size_t utf8_encode(uint32_t codepoint, char output[4]);

struct utf8_decoder {
    uint32_t codepoint;
    unsigned int remaining;
};
bool utf8_decode(struct utf8_decoder *decoder, uint8_t byte, uint32_t *codepoint);

#endif
