#ifndef TT_H
#define TT_H

#include <ttos/abi.h>
#include <ttos/lib.h>

/* Horizon programlarının temel kitaplığı. */

static inline int64_t syscall(int64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    register uint64_t r10 __asm__("r10") = d;
    __asm__ volatile("int $0x80" : "+a"(number) : "D"(a), "S"(b), "d"(c), "r"(r10) : "memory");
    return number;
}
#define SYS4(n, a, b, c, d) syscall(n, (uint64_t)(a), (uint64_t)(b), (uint64_t)(c), (uint64_t)(d))
#define SYS3(n, a, b, c) SYS4(n, a, b, c, 0)
#define SYS2(n, a, b) SYS4(n, a, b, 0, 0)
#define SYS1(n, a) SYS4(n, a, 0, 0, 0)
#define SYS0(n) SYS4(n, 0, 0, 0, 0)

_Noreturn void exit(int code);
void *malloc(size_t size);
void *calloc(size_t count, size_t size);
void free(void *pointer);
void *realloc(void *pointer, size_t size);

void print(const char *text);
void printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
const char *error_text(int64_t error);
int fail(const char *what, int64_t error);

char *load_file(const char *path, size_t *size);
int64_t store_file(const char *path, const void *data, size_t size, uint32_t flags);
const char *base_name(const char *path);
void join_path(char *output, size_t size, const char *directory, const char *name);
void home_path(char *output, size_t size);

/* Boş satırda Ctrl+D ya da Ctrl+C -1 döndürür. */
int read_line(const char *prompt, char *line, size_t size, bool secret);
int run(const char *path, const char *const *argv, int output, bool wait);
bool find_command(const char *name, char *path, size_t size);
uint32_t random_number(uint32_t limit);

int main(int argc, char **argv);

#endif
