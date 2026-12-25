#include "../../user/lib/tt.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

struct doom_file {
    char path[TT_PATH_MAX];
    uint8_t *data;
    size_t size, capacity, position;
    bool console, writing, failed;
};

static FILE console = { .console = true };
FILE *const stdin = &console, *const stdout = &console, *const stderr = &console;
int errno;

FILE *fopen(const char *path, const char *mode)
{
    FILE *file = calloc(1, sizeof(*file));
    if (file == NULL) {
        return NULL;
    }
    strlcpy(file->path, path, sizeof(file->path));
    file->writing = mode[0] == 'w';
    int64_t result = 0;
    if (file->writing) {
        result = store_file(path, "", 0, TT_TRUNCATE);
    } else {
        file->data = (uint8_t *)load_file(path, &file->size);
        result = file->data == NULL ? TT_ENOENT : 0;
    }
    if (result != 0) {
        struct tt_stat stat;
        bool folder = SYS2(SYS_STAT, path, &stat) == 0 && stat.type == TT_DIRECTORY;
        errno = folder ? EISDIR : ENOENT;
        free(file);
        return NULL;
    }
    return file;
}

int fflush(FILE *file)
{
    (void)file;
    return 0;
}

int fclose(FILE *file)
{
    if (file->console) {
        return 0;
    }
    int result = file->failed ? EOF : 0;
    if (file->writing && store_file(file->path, file->data, file->size, TT_TRUNCATE) != 0) {
        result = EOF;
    }
    free(file->data);
    free(file);
    return result;
}

int feof(FILE *file)
{
    return file->position >= file->size;
}

size_t fread(void *buffer, size_t size, size_t count, FILE *file)
{
    if (size == 0 || file->console) {
        return 0;
    }
    size_t items = (file->size - file->position) / size;
    items = items < count ? items : count;
    memcpy(buffer, file->data + file->position, items * size);
    file->position += items * size;
    return items;
}

size_t fwrite(const void *buffer, size_t size, size_t count, FILE *file)
{
    size_t bytes = size * count, end = file->position + bytes;
    if (file->console) {
        SYS3(SYS_WRITE, 1, buffer, bytes);
        return count;
    }
    if (!file->writing) {
        return 0;
    }
    if (end > file->capacity) {
        size_t capacity = end * 2 + 4096;
        uint8_t *data = realloc(file->data, capacity);
        if (data == NULL) {
            file->failed = true;
            return 0;
        }
        file->data = data;
        file->capacity = capacity;
    }
    memcpy(file->data + file->position, buffer, bytes);
    file->position = end;
    file->size = end > file->size ? end : file->size;
    return count;
}

int fseek(FILE *file, long offset, int origin)
{
    long base = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? (long)file->position : (long)file->size;
    if (base + offset < 0 || base + offset > (long)file->size) {
        return -1;
    }
    file->position = (size_t)(base + offset);
    return 0;
}

long ftell(FILE *file)
{
    return (long)file->position;
}

int vfprintf(FILE *file, const char *format, va_list arguments)
{
    char text[1024];
    int length = vsnprintf(text, sizeof(text), format, arguments);
    fwrite(text, 1, strlen(text), file);
    return length;
}

int fprintf(FILE *file, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    int length = vfprintf(file, format, arguments);
    va_end(arguments);
    return length;
}

int puts(const char *text)
{
    print(text);
    print("\n");
    return 0;
}

int putchar(int character)
{
    char text[2] = { (char)character, '\0' };
    print(text);
    return character;
}

int remove(const char *path)
{
    return SYS1(SYS_UNLINK, path) == 0 ? 0 : -1;
}

int rename(const char *from, const char *to)
{
    return SYS2(SYS_RENAME, from, to) == 0 ? 0 : -1;
}

int mkdir(const char *path, unsigned int mode)
{
    return SYS2(SYS_MKDIR, path, mode) == 0 ? 0 : -1;
}

int toupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
int isprint(int c) { return c >= 32 && c < 127; }
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isalpha(int c) { return tolower(c) >= 'a' && tolower(c) <= 'z'; }

int strncasecmp(const char *left, const char *right, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        int a = tolower((uint8_t)left[i]), b = tolower((uint8_t)right[i]);
        if (a != b || a == 0) {
            return a - b;
        }
    }
    return 0;
}

int strcasecmp(const char *left, const char *right)
{
    return strncasecmp(left, right, SIZE_MAX);
}

char *strcpy(char *destination, const char *source)
{
    return memcpy(destination, source, strlen(source) + 1);
}

char *strncpy(char *destination, const char *source, size_t size)
{
    size_t i = 0;
    for (; i < size && source[i] != '\0'; ++i) {
        destination[i] = source[i];
    }
    for (; i < size; ++i) {
        destination[i] = '\0';
    }
    return destination;
}

char *strcat(char *destination, const char *source)
{
    strcpy(destination + strlen(destination), source);
    return destination;
}

char *strchr(const char *text, int character)
{
    for (;; ++text) {
        if (*text == (char)character) {
            return (char *)(uintptr_t)text;
        }
        if (*text == '\0') {
            return NULL;
        }
    }
}

char *strrchr(const char *text, int character)
{
    char *found = NULL;
    for (;; ++text) {
        if (*text == (char)character) {
            found = (char *)(uintptr_t)text;
        }
        if (*text == '\0') {
            return found;
        }
    }
}

char *strstr(const char *text, const char *wanted)
{
    size_t length = strlen(wanted);
    for (; *text != '\0' || length == 0; ++text) {
        if (strncmp(text, wanted, length) == 0) {
            return (char *)(uintptr_t)text;
        }
    }
    return NULL;
}

char *strdup(const char *text)
{
    char *copy = malloc(strlen(text) + 1);
    return copy != NULL ? strcpy(copy, text) : NULL;
}

int abs(int value)
{
    return value < 0 ? -value : value;
}

char *getenv(const char *name)
{
    (void)name;
    return NULL;
}

static bool scan_number(const char **text, int base, int *value)
{
    const char *p = *text;
    bool negative = *p == '-', any = false;
    unsigned int result = 0;
    p += *p == '-' || *p == '+' ? 1 : 0;
    if (base == 0) {
        base = p[0] == '0' ? tolower(p[1]) == 'x' ? 16 : 8 : 10;
        p += base == 16 ? 2 : 0;
    }
    for (;; ++p) {
        int digit = isdigit(*p) ? *p - '0' : isalpha(*p) ? tolower(*p) - 'a' + 10 : 99;
        if (digit >= base) {
            break;
        }
        result = result * (unsigned int)base + (unsigned int)digit;
        any = true;
    }
    if (any) {
        *value = negative ? -(int)result : (int)result;
        *text = p;
    }
    return any;
}

int atoi(const char *text)
{
    int value = 0;
    while (isspace(*text)) {
        ++text;
    }
    scan_number(&text, 10, &value);
    return value;
}

int sscanf(const char *text, const char *format, ...)
{
    int count = 0;
    va_list arguments;
    va_start(arguments, format);
    for (; *format != '\0'; ++format) {
        if (isspace(*format)) {
            while (isspace(*text)) {
                ++text;
            }
        } else if (*format == '%') {
            ++format;
            int base = *format == 'x' ? 16 : *format == 'o' ? 8 : *format == 'i' ? 0 : 10;
            while (isspace(*text)) {
                ++text;
            }
            if (!scan_number(&text, base, va_arg(arguments, int *))) {
                break;
            }
            ++count;
        } else if (*text++ != *format) {
            break;
        }
    }
    va_end(arguments);
    return count;
}
