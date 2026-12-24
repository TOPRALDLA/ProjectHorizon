#include "tt.h"

void _start(int argc, char **argv);
void _start(int argc, char **argv)
{
    exit(main(argc, argv));
}

_Noreturn void exit(int code)
{
    for (;;) {
        SYS1(SYS_EXIT, code);
    }
}

/* İlk uyan boş bloğu veren basit yığın. */
struct block {
    size_t size;
    struct block *next;
    bool used;
    uint64_t reserved;
};

static struct block *blocks;

void *malloc(size_t size)
{
    size = ALIGN_UP(size == 0 ? 16 : size, 16);
    struct block *last = NULL;
    for (struct block *b = blocks; b != NULL; last = b, b = b->next) {
        if (!b->used && b->next != NULL && !b->next->used
            && (uint8_t *)(b + 1) + b->size == (uint8_t *)b->next) {
            b->size += sizeof(*b) + b->next->size;
            b->next = b->next->next;
        }
        if (b->used || b->size < size) {
            continue;
        }
        if (b->size >= size + sizeof(*b) + 64) {
            struct block *rest = (struct block *)((uint8_t *)(b + 1) + size);
            *rest = (struct block){ b->size - size - sizeof(*b), b->next, false, 0 };
            b->size = size;
            b->next = rest;
        }
        b->used = true;
        return b + 1;
    }
    size_t need = ALIGN_UP(size + sizeof(struct block), 65536);
    int64_t address = SYS1(SYS_SBRK, need);
    if (address < 0) {
        return NULL;
    }
    struct block *b = (struct block *)address;
    *b = (struct block){ need - sizeof(*b), NULL, false, 0 };
    if (last == NULL) {
        blocks = b;
    } else {
        last->next = b;
    }
    return malloc(size);
}

void free(void *pointer)
{
    if (pointer != NULL) {
        ((struct block *)pointer - 1)->used = false;
    }
}

void *calloc(size_t count, size_t size)
{
    void *memory = malloc(count * size);
    if (memory != NULL) {
        memset(memory, 0, count * size);
    }
    return memory;
}

void *realloc(void *pointer, size_t size)
{
    void *memory = malloc(size);
    if (memory != NULL && pointer != NULL) {
        size_t old = ((struct block *)pointer - 1)->size;
        memcpy(memory, pointer, old < size ? old : size);
        free(pointer);
    }
    return memory;
}

void print(const char *text)
{
    SYS3(SYS_WRITE, 1, text, strlen(text));
}

void printf(const char *format, ...)
{
    char buffer[1024];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    print(buffer);
}

const char *error_text(int64_t error)
{
    switch (error) {
    case TT_EPERM: return "buna iznin yok";
    case TT_ENOENT: return "bulunamadı";
    case TT_EIO: return "okuma ya da yazma hatası";
    case TT_ENOMEM: return "bellek yetersiz";
    case TT_EACCES: return "erişim izni yok";
    case TT_EEXIST: return "zaten var";
    case TT_ENOTDIR: return "klasör değil";
    case TT_EISDIR: return "bu bir klasör";
    case TT_EINVAL: return "geçersiz değer";
    case TT_ENOSPC: return "yer kalmadı";
    case TT_ENOTEMPTY: return "klasör boş değil";
    case TT_ENOEXEC: return "çalıştırılabilir bir program değil";
    default: return "beklenmeyen hata";
    }
}

int fail(const char *what, int64_t error)
{
    printf("%s: %s\n", what, error_text(error));
    return 1;
}

char *load_file(const char *path, size_t *size)
{
    struct tt_stat stat;
    int64_t result = SYS2(SYS_STAT, path, &stat);
    if (result != 0 || stat.type != TT_FILE) {
        return NULL;
    }
    int64_t fd = SYS2(SYS_OPEN, path, TT_READ);
    char *data = fd >= 0 ? malloc(stat.size + 1) : NULL;
    int64_t length = data != NULL ? SYS3(SYS_READ, fd, data, stat.size) : -1;
    if (fd >= 0) {
        SYS1(SYS_CLOSE, fd);
    }
    if (length < 0) {
        free(data);
        return NULL;
    }
    data[length] = '\0';
    if (size != NULL) {
        *size = (size_t)length;
    }
    return data;
}

int64_t store_file(const char *path, const void *data, size_t size, uint32_t flags)
{
    int64_t fd = SYS2(SYS_OPEN, path, TT_WRITE | TT_CREATE | flags);
    if (fd < 0) {
        return fd;
    }
    int64_t written = SYS3(SYS_WRITE, fd, data, size);
    SYS1(SYS_CLOSE, fd);
    return written < 0 ? written : (size_t)written == size ? 0 : TT_ENOSPC;
}

const char *base_name(const char *path)
{
    const char *name = path;
    for (; *path != '\0'; ++path) {
        name = *path == '/' ? path + 1 : name;
    }
    return name;
}

void join_path(char *output, size_t size, const char *directory, const char *name)
{
    size_t length = strlen(directory);
    snprintf(output, size, "%s%s%s", directory, length != 0 && directory[length - 1] == '/' ? "" : "/", name);
}

void home_path(char *output, size_t size)
{
    struct tt_identity me;
    SYS1(SYS_IDENTITY, &me);
    if (me.session != 0) {
        snprintf(output, size, "/home/%s", me.name);
    } else {
        strlcpy(output, "/", size);
    }
}

int read_line(const char *prompt, char *line, size_t size, bool secret)
{
    size_t length = 0;
    print(prompt);
    for (;;) {
        int64_t key = SYS1(SYS_GETKEY, 0);
        char text[5] = { 0 };
        if (key == '\r' || key == '\n') {
            break;
        }
        if (key <= 0 || key == 3 || (key == 4 && length == 0)) {
            print("\n");
            return -1;
        }
        if ((key == '\b' || key == 127) && length != 0) {
            while (length != 0 && ((uint8_t)line[--length] & 0xc0) == 0x80) {
            }
            if (!secret) {
                print("\b \b");
            }
        } else if (key >= 32 && key != 127 && key < 0xe000 && length + 4 < size) {
            size_t bytes = utf8_encode((uint32_t)key, text);
            memcpy(line + length, text, bytes);
            length += bytes;
            if (!secret) {
                print(text);
            }
        }
    }
    line[length] = '\0';
    print("\n");
    return (int)length;
}

int run(const char *path, const char *const *argv, int output, bool wait)
{
    struct tt_spawn request = { path, argv, output, -1, wait ? 0 : TT_SPAWN_DETACHED };
    int64_t pid = SYS1(SYS_SPAWN, &request);
    return pid < 0 || !wait ? (int)pid : (int)SYS1(SYS_WAIT, pid);
}

bool find_command(const char *name, char *path, size_t size)
{
    static const char *const folders[] = { "/bin", "/opt/bin" };
    struct tt_stat stat;
    for (const char *p = name; *p != '\0'; ++p) {
        if (*p == '/') {
            strlcpy(path, name, size);
            return SYS2(SYS_STAT, path, &stat) == 0 && stat.type == TT_FILE;
        }
    }
    for (size_t i = 0; i < ARRAY_SIZE(folders) && name[0] != '\0'; ++i) {
        join_path(path, size, folders[i], name);
        if (SYS2(SYS_STAT, path, &stat) == 0 && stat.type == TT_FILE) {
            return true;
        }
    }
    return false;
}

uint32_t random_number(uint32_t limit)
{
    uint32_t value = 0;
    SYS2(SYS_RANDOM, &value, sizeof(value));
    return limit != 0 ? value % limit : value;
}
