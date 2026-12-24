#include "pkg.h"
#include <ttos/sha256.h>

#define REPOSITORY "/repo"
#define DATABASE "/var/ttpkg"

enum { MAX_PACKAGES = 64, BLOCK = 512 };

static char *next_field(char **cursor, char separator)
{
    char *start = *cursor, *p = start;
    while (*p != '\0' && *p != separator) {
        ++p;
    }
    *cursor = *p != '\0' ? p + 1 : p;
    *p = '\0';
    return start;
}

static void read_installed(struct package *package)
{
    char path[TT_PATH_MAX];
    snprintf(path, sizeof(path), DATABASE "/%s/version", package->name);
    char *text = load_file(path, NULL);
    strlcpy(package->installed, text != NULL ? text : "", sizeof(package->installed));
    free(text);
}

/* Dizin satırı: ad|sürüm|boyut|sha256|bağımlılıklar|başlık|açıklama */
size_t pkg_list(struct package *packages, size_t capacity)
{
    char *text = load_file(REPOSITORY "/index", NULL), *cursor = text;
    size_t count = 0;
    while (text != NULL && *cursor != '\0' && count < capacity) {
        char *line = next_field(&cursor, '\n');
        struct package *p = &packages[count];
        memset(p, 0, sizeof(*p));
        strlcpy(p->name, next_field(&line, '|'), sizeof(p->name));
        strlcpy(p->version, next_field(&line, '|'), sizeof(p->version));
        parse_u64(next_field(&line, '|'), &p->size);
        strlcpy(p->digest, next_field(&line, '|'), sizeof(p->digest));
        strlcpy(p->depends, next_field(&line, '|'), sizeof(p->depends));
        strlcpy(p->title, next_field(&line, '|'), sizeof(p->title));
        strlcpy(p->description, line, sizeof(p->description));
        if (p->name[0] != '\0') {
            read_installed(p);
            ++count;
        }
    }
    free(text);
    return count;
}

bool pkg_find(const char *name, struct package *package)
{
    struct package *all = malloc(MAX_PACKAGES * sizeof(*all));
    size_t count = pkg_list(all, MAX_PACKAGES);
    bool found = false;
    for (size_t i = 0; i < count && !found; ++i) {
        if (strcmp(all[i].name, name) == 0) {
            *package = all[i];
            found = true;
        }
    }
    free(all);
    return found;
}

static bool verify(const char *data, size_t size, const char *expected)
{
    struct sha256 hash;
    uint8_t digest[32];
    char text[65];
    sha256_init(&hash);
    sha256_update(&hash, data, size);
    sha256_final(&hash, digest);
    for (size_t i = 0; i < 32; ++i) {
        snprintf(text + i * 2, 3, "%02x", digest[i]);
    }
    return strcmp(text, expected) == 0;
}

static uint64_t octal(const char *text, size_t length)
{
    uint64_t value = 0;
    for (size_t i = 0; i < length && text[i] >= '0' && text[i] <= '7'; ++i) {
        value = value * 8 + (uint64_t)(text[i] - '0');
    }
    return value;
}

/* Paketler yalnız /opt altına yazabilir. */
static bool safe_path(const char *path)
{
    if (strncmp(path, "opt/", 4) != 0) {
        return false;
    }
    for (const char *p = path; *p != '\0'; ++p) {
        if (p[0] == '.' && p[1] == '.') {
            return false;
        }
    }
    return true;
}

static void make_parents(const char *path)
{
    char folder[TT_PATH_MAX];
    strlcpy(folder, path, sizeof(folder));
    for (char *p = folder + 1; *p != '\0'; ++p) {
        if (*p == '/') {
            *p = '\0';
            SYS2(SYS_MKDIR, folder, 0755);
            *p = '/';
        }
    }
}

static int64_t unpack(const char *data, size_t size, char *files, size_t files_size)
{
    size_t used = 0;
    for (size_t offset = 0; offset + BLOCK <= size && data[offset] != '\0';) {
        const char *header = data + offset;
        char name[101], path[TT_PATH_MAX];
        uint64_t length = octal(header + 124, 11);
        strlcpy(name, header, sizeof(name));
        offset += BLOCK;
        if (length > size - offset) {
            return TT_EIO;
        }
        if (header[156] == '0' && strcmp(name, "control") != 0) {
            if (!safe_path(name) || used + strlen(name) + 3 > files_size) {
                return TT_EPERM;
            }
            snprintf(path, sizeof(path), "/%s", name);
            make_parents(path);
            int64_t result = store_file(path, data + offset, length, TT_TRUNCATE);
            if (result < 0) {
                return result;
            }
            SYS2(SYS_CHMOD, path, octal(header + 100, 7) & 0755);
            used += (size_t)snprintf(files + used, files_size - used, "%s\n", path);
        }
        offset += ALIGN_UP(length, BLOCK);
    }
    return 0;
}

static void remove_files(char *files)
{
    while (*files != '\0') {
        SYS1(SYS_UNLINK, next_field(&files, '\n'));
    }
}

static bool install(const char *name, char *message, size_t size, int depth)
{
    struct package package;
    char path[TT_PATH_MAX], files[2048] = "";
    size_t length;
    if (depth > 8 || !pkg_find(name, &package)) {
        snprintf(message, size, "%s adlı paket bulunamadı", name);
        return false;
    }
    if (strcmp(package.installed, package.version) == 0) {
        snprintf(message, size, "%s zaten kurulu", package.title);
        return true;
    }
    char *depends = package.depends;
    while (*depends != '\0') {
        if (!install(next_field(&depends, ','), message, size, depth + 1)) {
            return false;
        }
    }
    snprintf(path, sizeof(path), REPOSITORY "/%s.ttp", name);
    char *data = load_file(path, &length);
    if (data == NULL || !verify(data, length, package.digest)) {
        free(data);
        snprintf(message, size, "%s paketi bozuk, kurulmadı", name);
        return false;
    }
    int64_t result = unpack(data, length, files, sizeof(files));
    free(data);
    if (result == 0) {
        snprintf(path, sizeof(path), DATABASE "/%s/files", name);
        make_parents(path);
        result = store_file(path, files, strlen(files), TT_TRUNCATE);
        snprintf(path, sizeof(path), DATABASE "/%s/version", name);
        result = result != 0 ? result : store_file(path, package.version, strlen(package.version), TT_TRUNCATE);
    }
    if (result != 0) {
        remove_files(files);
        snprintf(message, size, "%s kurulamadı: %s", package.title, error_text(result));
        return false;
    }
    snprintf(message, size, "%s %s kuruldu", package.title, package.version);
    return true;
}

bool pkg_install(const char *name, char *message, size_t size)
{
    bool result = install(name, message, size, 0);
    SYS0(SYS_RELOAD_APPS);
    SYS0(SYS_SYNC);
    return result;
}

bool pkg_remove(const char *name, char *message, size_t size)
{
    char path[TT_PATH_MAX];
    struct package *all = malloc(MAX_PACKAGES * sizeof(*all));
    size_t count = pkg_list(all, MAX_PACKAGES);
    for (size_t i = 0; i < count; ++i) {
        char *depends = all[i].depends;
        while (all[i].installed[0] != '\0' && *depends != '\0') {
            if (strcmp(next_field(&depends, ','), name) == 0) {
                snprintf(message, size, "Önce %s kaldırılmalı", all[i].title);
                free(all);
                return false;
            }
        }
    }
    free(all);
    for (const char *p = name; *p != '\0'; ++p) {
        if (*p == '/' || *p == '.') {
            snprintf(message, size, "Geçersiz paket adı");
            return false;
        }
    }
    snprintf(path, sizeof(path), DATABASE "/%s/files", name);
    char *files = load_file(path, NULL);
    if (files == NULL) {
        snprintf(message, size, "%s kurulu değil", name);
        return false;
    }
    int64_t result = SYS1(SYS_UNLINK, path);
    if (result < 0) {
        snprintf(message, size, "%s kaldırılamadı: %s", name, error_text(result));
        free(files);
        return false;
    }
    remove_files(files);
    free(files);
    snprintf(path, sizeof(path), DATABASE "/%s/version", name);
    SYS1(SYS_UNLINK, path);
    snprintf(path, sizeof(path), DATABASE "/%s", name);
    SYS1(SYS_UNLINK, path);
    SYS0(SYS_RELOAD_APPS);
    SYS0(SYS_SYNC);
    snprintf(message, size, "%s kaldırıldı", name);
    return true;
}
