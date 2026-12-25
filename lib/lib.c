#include <ttos/lib.h>

void *memset(void *destination, int value, size_t size)
{
    void *result = destination;
    __asm__ volatile("rep stosb" : "+D"(destination), "+c"(size) : "a"(value) : "memory");
    return result;
}

void *memcpy(void *destination, const void *source, size_t size)
{
    void *result = destination;
    __asm__ volatile("rep movsb" : "+D"(destination), "+S"(source), "+c"(size) : : "memory");
    return result;
}

void *memmove(void *destination, const void *source, size_t size)
{
    if ((uintptr_t)destination - (uintptr_t)source >= size) {
        return memcpy(destination, source, size);
    }
    void *d = (char *)destination + size - 1;
    const void *s = (const char *)source + size - 1;
    __asm__ volatile("std; rep movsb; cld" : "+D"(d), "+S"(s), "+c"(size) : : "memory");
    return destination;
}

int memcmp(const void *left, const void *right, size_t size)
{
    const uint8_t *a = left, *b = right;
    for (size_t i = 0; i < size; ++i) {
        if (a[i] != b[i]) {
            return a[i] - b[i];
        }
    }
    return 0;
}

size_t strlen(const char *text)
{
    size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    return length;
}

int strcmp(const char *left, const char *right)
{
    while (*left != '\0' && *left == *right) {
        ++left;
        ++right;
    }
    return (uint8_t)*left - (uint8_t)*right;
}

int strncmp(const char *left, const char *right, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        if (left[i] != right[i] || left[i] == '\0') {
            return (uint8_t)left[i] - (uint8_t)right[i];
        }
    }
    return 0;
}

void strlcpy(char *destination, const char *source, size_t size)
{
    size_t i = 0;
    for (; i + 1 < size && source[i] != '\0'; ++i) {
        destination[i] = source[i];
    }
    if (size != 0) {
        destination[i] = '\0';
    }
}

bool parse_u64(const char *text, uint64_t *value)
{
    uint64_t result = 0;
    if (*text == '\0') {
        return false;
    }
    for (; *text != '\0'; ++text) {
        if (*text < '0' || *text > '9' || result > UINT64_MAX / 10 - 1) {
            return false;
        }
        result = result * 10 + (uint64_t)(*text - '0');
    }
    *value = result;
    return true;
}

struct output {
    char *buffer;
    size_t size, length;
};

static void emit(struct output *out, char character)
{
    if (out->length + 1 < out->size) {
        out->buffer[out->length] = character;
    }
    ++out->length;
}

static void emit_padded(struct output *out, const char *text, size_t length,
                        size_t width, bool left, char pad)
{
    size_t padding = width > length ? width - length : 0;
    for (size_t i = 0; !left && i < padding; ++i) {
        emit(out, pad);
    }
    for (size_t i = 0; i < length; ++i) {
        emit(out, text[i]);
    }
    for (size_t i = 0; left && i < padding; ++i) {
        emit(out, ' ');
    }
}

static void emit_number(struct output *out, uint64_t value, unsigned int base, bool negative,
                        bool prefix, size_t width, bool left, bool zero)
{
    char digits[24];
    size_t position = sizeof(digits);
    do {
        digits[--position] = "0123456789abcdef"[value % base];
        value /= base;
    } while (value != 0);
    if (negative) {
        digits[--position] = '-';
    }
    if (prefix) {
        digits[--position] = 'x';
        digits[--position] = '0';
    }
    emit_padded(out, digits + position, sizeof(digits) - position, width, left, zero ? '0' : ' ');
}

int vsnprintf(char *buffer, size_t size, const char *format, va_list arguments)
{
    struct output out = { buffer, size, 0 };
    for (; *format != '\0'; ++format) {
        if (*format != '%') {
            emit(&out, *format);
            continue;
        }
        ++format;
        bool left = false, zero = false, prefix = false, wide = false;
        for (;; ++format) {
            if (*format == '-') {
                left = true;
            } else if (*format == '0') {
                zero = true;
            } else if (*format == '#') {
                prefix = true;
            } else {
                break;
            }
        }
        size_t width = 0, precision = SIZE_MAX;
        if (*format == '*') {
            width = (size_t)va_arg(arguments, int);
            ++format;
        }
        while (*format >= '0' && *format <= '9') {
            width = width * 10 + (size_t)(*format++ - '0');
        }
        if (*format == '.') {
            ++format;
            precision = 0;
            if (*format == '*') {
                precision = (size_t)va_arg(arguments, int);
                ++format;
            }
            while (*format >= '0' && *format <= '9') {
                precision = precision * 10 + (size_t)(*format++ - '0');
            }
        }
        while (*format == 'l' || *format == 'z') {
            wide = true;
            ++format;
        }
        if (precision != SIZE_MAX && (*format == 'd' || *format == 'i' || *format == 'u' || *format == 'x')) {
            width = precision > width ? precision : width;
            zero = true;
        }
        switch (*format) {
        case 'i':
        case 'd': {
            int64_t value = wide ? va_arg(arguments, int64_t) : va_arg(arguments, int);
            uint64_t magnitude = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
            emit_number(&out, magnitude, 10, value < 0, false, width, left, zero);
            break;
        }
        case 'u':
        case 'x': {
            uint64_t value = wide ? va_arg(arguments, uint64_t) : va_arg(arguments, uint32_t);
            emit_number(&out, value, *format == 'u' ? 10 : 16, false, prefix, width, left, zero);
            break;
        }
        case 'p':
            emit_number(&out, (uint64_t)va_arg(arguments, void *), 16, false, true, width, left, zero);
            break;
        case 'c': {
            char character = (char)va_arg(arguments, int);
            emit_padded(&out, &character, 1, width, left, ' ');
            break;
        }
        case 's': {
            const char *text = va_arg(arguments, const char *);
            size_t length = 0;
            while (length < precision && text[length] != '\0') {
                ++length;
            }
            emit_padded(&out, text, length, width, left, ' ');
            break;
        }
        case '\0':
            --format;
            break;
        default:
            emit(&out, *format);
            break;
        }
    }
    if (size != 0) {
        buffer[out.length < size ? out.length : size - 1] = '\0';
    }
    return (int)out.length;
}

int snprintf(char *buffer, size_t size, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    int length = vsnprintf(buffer, size, format, arguments);
    va_end(arguments);
    return length;
}

size_t utf8_encode(uint32_t codepoint, char output[4])
{
    if (codepoint < 0x80) {
        output[0] = (char)codepoint;
        return 1;
    }
    if (codepoint < 0x800) {
        output[0] = (char)(0xc0 | (codepoint >> 6));
        output[1] = (char)(0x80 | (codepoint & 63));
        return 2;
    }
    output[0] = (char)(0xe0 | (codepoint >> 12));
    output[1] = (char)(0x80 | ((codepoint >> 6) & 63));
    output[2] = (char)(0x80 | (codepoint & 63));
    return 3;
}

bool utf8_decode(struct utf8_decoder *decoder, uint8_t byte, uint32_t *codepoint)
{
    if ((byte & 0xc0) == 0x80 && decoder->remaining != 0) {
        decoder->codepoint = (decoder->codepoint << 6) | (byte & 63);
        if (--decoder->remaining != 0) {
            return false;
        }
        *codepoint = decoder->codepoint < 0x10000 ? decoder->codepoint : '?';
        return true;
    }
    decoder->remaining = 0;
    if (byte < 0x80) {
        *codepoint = byte;
        return true;
    }
    if ((byte & 0xe0) == 0xc0) {
        decoder->codepoint = byte & 31;
        decoder->remaining = 1;
    } else if ((byte & 0xf0) == 0xe0) {
        decoder->codepoint = byte & 15;
        decoder->remaining = 2;
    } else if ((byte & 0xf8) == 0xf0) {
        decoder->codepoint = byte & 7;
        decoder->remaining = 3;
    } else {
        *codepoint = '?';
        return true;
    }
    return false;
}
