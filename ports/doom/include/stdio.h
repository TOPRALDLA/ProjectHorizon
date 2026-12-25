#ifndef HORIZON_STDIO_H
#define HORIZON_STDIO_H
#include <stdarg.h>
#include <stddef.h>
typedef struct doom_file FILE;
extern FILE *const stdin, *const stdout, *const stderr;
enum { SEEK_SET, SEEK_CUR, SEEK_END, EOF = -1 };
FILE *fopen(const char *path, const char *mode);
int fclose(FILE *file);
int fflush(FILE *file);
int feof(FILE *file);
size_t fread(void *buffer, size_t size, size_t count, FILE *file);
size_t fwrite(const void *buffer, size_t size, size_t count, FILE *file);
int fseek(FILE *file, long offset, int origin);
long ftell(FILE *file);
int fprintf(FILE *file, const char *format, ...) __attribute__((format(printf, 2, 3)));
int vfprintf(FILE *file, const char *format, va_list arguments);
void printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
int snprintf(char *buffer, size_t size, const char *format, ...);
int vsnprintf(char *buffer, size_t size, const char *format, va_list arguments);
int sscanf(const char *text, const char *format, ...);
int puts(const char *text);
int putchar(int character);
int remove(const char *path);
int rename(const char *from, const char *to);
#endif
