#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/mutex.h>
#include <ttos/platform.h>
#include <ttos/vfs.h>

/*
 * Bellekte duran ağaç yapılı dosya sistemi. Temel sistem ISO'daki tar
 * arşivinden gelir; kalıcı dizinleri storage.c diske yazar.
 */

enum { MAX_FILE = 256 * 1024 * 1024, EXPORT_END = 0 };

struct vfs_node {
    char name[TT_NAME_MAX];
    uint32_t type, mode, uid, references;
    uint64_t size, capacity, modified;
    uint8_t *data;
    bool linked;
    struct vfs_node *parent, *children, *next;
};

struct export_entry {
    uint32_t type, mode, uid, path_length;
    uint64_t size, modified;
};

static struct vfs_node root = { .type = TT_DIRECTORY, .mode = 0755, .linked = true, .parent = &root };
static struct mutex vfs_mutex;
static uint64_t generation;
static uint64_t boot_seconds;

static uint64_t now(void)
{
    return boot_seconds + time_ns() / 1000000000;
}

static uint64_t rtc_seconds(void)
{
    struct rtc_time t;
    rtc_read(&t);
    uint64_t y = t.month <= 2 ? t.year - 1 : t.year, m = t.month <= 2 ? t.month + 9 : t.month - 3;
    uint64_t days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + t.day - 1 - 719468;
    return days * 86400 + t.hour * 3600UL + t.minute * 60UL + t.second;
}

bool vfs_normalize(const char *cwd, const char *path, char output[TT_PATH_MAX])
{
    size_t length = 0;
    const char *parts[2] = { path[0] == '/' ? "" : cwd, path };
    output[0] = '\0';
    for (int part = 0; part < 2; ++part) {
        const char *p = parts[part];
        while (*p != '\0') {
            while (*p == '/') {
                ++p;
            }
            size_t size = 0;
            while (p[size] != '\0' && p[size] != '/') {
                ++size;
            }
            if (size == 2 && p[0] == '.' && p[1] == '.') {
                while (length > 0 && output[--length] != '/') {
                }
            } else if (size != 0 && !(size == 1 && p[0] == '.')) {
                if (size >= TT_NAME_MAX || length + size + 2 > TT_PATH_MAX) {
                    return false;
                }
                output[length++] = '/';
                memcpy(output + length, p, size);
                length += size;
            }
            output[length] = '\0';
            p += size;
        }
    }
    if (length == 0) {
        strlcpy(output, "/", TT_PATH_MAX);
    }
    return true;
}

static bool allowed(const struct vfs_node *node, uint32_t uid, uint32_t bit)
{
    return uid == 0 || (node->mode & (node->uid == uid ? bit << 6 : bit)) != 0;
}

static struct vfs_node *child(struct vfs_node *directory, const char *name, size_t length)
{
    for (struct vfs_node *n = directory->children; n != NULL; n = n->next) {
        if (strncmp(n->name, name, length) == 0 && n->name[length] == '\0') {
            return n;
        }
    }
    return NULL;
}

/* parent verilirse son parça bulunmasa da üst dizin döner. */
static int lookup(const char *path, uint32_t uid, struct vfs_node **node, struct vfs_node **parent,
                  const char **leaf)
{
    struct vfs_node *current = &root;
    if (parent != NULL) {
        *parent = NULL;
    }
    while (*path == '/') {
        ++path;
    }
    while (*path != '\0') {
        size_t length = 0;
        while (path[length] != '\0' && path[length] != '/') {
            ++length;
        }
        if (current->type != TT_DIRECTORY) {
            return TT_ENOTDIR;
        }
        if (!allowed(current, uid, 1)) {
            return TT_EACCES;
        }
        struct vfs_node *next = child(current, path, length);
        if (path[length] == '\0' && parent != NULL) {
            *parent = current;
            *leaf = path;
        }
        if (next == NULL) {
            return TT_ENOENT;
        }
        current = next;
        path += length;
        while (*path == '/') {
            ++path;
        }
    }
    *node = current;
    return 0;
}

static bool persistent(const struct vfs_node *node)
{
    while (node->parent != &root && node != &root) {
        node = node->parent;
    }
    return strcmp(node->name, "home") == 0 || strcmp(node->name, "etc") == 0
        || strcmp(node->name, "opt") == 0 || strcmp(node->name, "var") == 0;
}

static void changed(const struct vfs_node *node)
{
    if (persistent(node)) {
        __atomic_fetch_add(&generation, 1, __ATOMIC_RELAXED);
    }
}

static struct vfs_node *create(struct vfs_node *parent, const char *name, uint32_t type,
                               uint32_t mode, uint32_t uid)
{
    struct vfs_node *node = kzalloc(sizeof(*node));
    if (node == NULL) {
        return NULL;
    }
    strlcpy(node->name, name, sizeof(node->name));
    node->type = type;
    node->mode = mode;
    node->uid = uid;
    node->linked = true;
    node->modified = now();
    node->parent = parent;
    struct vfs_node **link = &parent->children;
    while (*link != NULL && strcmp((*link)->name, name) < 0) {
        link = &(*link)->next;
    }
    node->next = *link;
    *link = node;
    changed(node);
    return node;
}

static void release(struct vfs_node *node)
{
    if (!node->linked && node->references == 0) {
        if (node->capacity != 0) {
            kfree(node->data);
        }
        kfree(node);
    }
}

static void detach(struct vfs_node *node)
{
    changed(node);
    for (struct vfs_node **link = &node->parent->children; *link != NULL; link = &(*link)->next) {
        if (*link == node) {
            *link = node->next;
            break;
        }
    }
}

static int reserve(struct vfs_node *node, uint64_t size)
{
    if (size <= node->capacity) {
        return 0;
    }
    if (size > MAX_FILE) {
        return TT_ENOSPC;
    }
    uint64_t capacity = node->capacity * 2 > size ? node->capacity * 2 : size;
    uint8_t *data = kmalloc(capacity);
    if (data == NULL) {
        return TT_ENOSPC;
    }
    memcpy(data, node->data, node->size);
    if (node->capacity != 0) {
        kfree(node->data);
    }
    node->data = data;
    node->capacity = capacity;
    return 0;
}

static void truncate(struct vfs_node *node)
{
    if (node->capacity != 0) {
        kfree(node->data);
    }
    node->data = NULL;
    node->capacity = node->size = 0;
    node->modified = now();
    changed(node);
}

int vfs_open(const char *path, uint32_t flags, uint32_t uid, struct vfs_file **output)
{
    struct vfs_node *node = NULL, *parent = NULL;
    const char *leaf = NULL;
    mutex_lock(&vfs_mutex);
    int result = lookup(path, uid, &node, &parent, &leaf);
    if (result == TT_ENOENT && parent != NULL && (flags & TT_CREATE) != 0) {
        result = !allowed(parent, uid, 2) ? TT_EACCES : 0;
        if (result == 0 && (node = create(parent, leaf, TT_FILE, 0644, uid)) == NULL) {
            result = TT_ENOMEM;
        }
    } else if (result == 0) {
        if (node->type != TT_FILE) {
            result = TT_EISDIR;
        } else if (((flags & TT_READ) != 0 && !allowed(node, uid, 4))
                   || ((flags & TT_WRITE) != 0 && !allowed(node, uid, 2))) {
            result = TT_EACCES;
        } else if ((flags & (TT_WRITE | TT_TRUNCATE)) == (TT_WRITE | TT_TRUNCATE)) {
            truncate(node);
        }
    }
    struct vfs_file *file = result == 0 ? kzalloc(sizeof(*file)) : NULL;
    if (result == 0 && file == NULL) {
        result = TT_ENOMEM;
    }
    if (result == 0) {
        file->node = node;
        file->flags = flags;
        file->references = 1;
        ++node->references;
        *output = file;
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

void vfs_retain(struct vfs_file *file)
{
    __atomic_fetch_add(&file->references, 1, __ATOMIC_RELAXED);
}

void vfs_close(struct vfs_file *file)
{
    if (file == NULL || __atomic_sub_fetch(&file->references, 1, __ATOMIC_ACQ_REL) != 0) {
        return;
    }
    mutex_lock(&vfs_mutex);
    --file->node->references;
    release(file->node);
    mutex_unlock(&vfs_mutex);
    kfree(file);
}

int64_t vfs_read(struct vfs_file *file, void *buffer, size_t size)
{
    if ((file->flags & TT_READ) == 0) {
        return TT_EBADF;
    }
    mutex_lock(&vfs_mutex);
    const struct vfs_node *node = file->node;
    uint64_t left = file->offset < node->size ? node->size - file->offset : 0;
    size = size < left ? size : left;
    memcpy(buffer, node->data + file->offset, size);
    file->offset += size;
    mutex_unlock(&vfs_mutex);
    return (int64_t)size;
}

int64_t vfs_write(struct vfs_file *file, const void *buffer, size_t size)
{
    if ((file->flags & TT_WRITE) == 0) {
        return TT_EBADF;
    }
    if (size > MAX_FILE) {
        return TT_ENOSPC;
    }
    mutex_lock(&vfs_mutex);
    struct vfs_node *node = file->node;
    if ((file->flags & TT_APPEND) != 0) {
        file->offset = node->size;
    }
    uint64_t end = file->offset + size;
    int64_t result = file->offset > node->size ? TT_EINVAL : reserve(node, end);
    if (result == 0) {
        memcpy(node->data + file->offset, buffer, size);
        file->offset = end;
        node->size = end > node->size ? end : node->size;
        node->modified = now();
        if (node->linked) {
            changed(node);
        }
        result = (int64_t)size;
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

static void fill_stat(const struct vfs_node *node, struct tt_stat *stat)
{
    *stat = (struct tt_stat){ node->type, node->mode, node->uid, 0, node->size, node->modified, "" };
    strlcpy(stat->name, node->name, sizeof(stat->name));
}

int vfs_stat(const char *path, uint32_t uid, struct tt_stat *stat)
{
    struct vfs_node *node;
    mutex_lock(&vfs_mutex);
    int result = lookup(path, uid, &node, NULL, NULL);
    if (result == 0) {
        fill_stat(node, stat);
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

int vfs_readdir(const char *path, uint32_t index, uint32_t uid, struct tt_stat *stat)
{
    struct vfs_node *node;
    mutex_lock(&vfs_mutex);
    int result = lookup(path, uid, &node, NULL, NULL);
    if (result == 0) {
        result = node->type != TT_DIRECTORY ? TT_ENOTDIR : !allowed(node, uid, 4) ? TT_EACCES : 0;
    }
    if (result == 0) {
        struct vfs_node *entry = node->children;
        while (entry != NULL && index-- != 0) {
            entry = entry->next;
        }
        if (entry != NULL) {
            fill_stat(entry, stat);
            result = 1;
        }
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

int vfs_mkdir(const char *path, uint32_t mode, uint32_t uid)
{
    struct vfs_node *node, *parent;
    const char *leaf;
    mutex_lock(&vfs_mutex);
    int result = lookup(path, uid, &node, &parent, &leaf);
    if (result == 0) {
        result = TT_EEXIST;
    } else if (result == TT_ENOENT && parent != NULL) {
        result = !allowed(parent, uid, 2) ? TT_EACCES
               : create(parent, leaf, TT_DIRECTORY, mode & 0777, uid) == NULL ? TT_ENOMEM : 0;
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

int vfs_unlink(const char *path, uint32_t uid)
{
    struct vfs_node *node;
    mutex_lock(&vfs_mutex);
    int result = lookup(path, uid, &node, NULL, NULL);
    if (result == 0) {
        if (node == &root || !allowed(node->parent, uid, 2)) {
            result = TT_EACCES;
        } else if (node->children != NULL) {
            result = TT_ENOTEMPTY;
        } else {
            detach(node);
            node->linked = false;
            release(node);
        }
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

int vfs_rename(const char *from, const char *to, uint32_t uid)
{
    struct vfs_node *node, *target, *parent;
    const char *leaf;
    mutex_lock(&vfs_mutex);
    int result = lookup(from, uid, &node, NULL, NULL);
    if (result == 0) {
        result = lookup(to, uid, &target, &parent, &leaf);
        if (result == 0 && target != node && target->type == TT_FILE && node->type == TT_FILE
            && allowed(target->parent, uid, 2)) {
            detach(target);
            target->linked = false;
            release(target);
            result = TT_ENOENT;
        } else if (result == 0) {
            result = TT_EEXIST;
        }
        if (result == TT_ENOENT && parent != NULL) {
            result = node != &root && allowed(node->parent, uid, 2) && allowed(parent, uid, 2)
                   ? 0 : TT_EACCES;
            for (struct vfs_node *n = parent; result == 0 && n != &root; n = n->parent) {
                if (n == node) {
                    result = TT_EINVAL;
                }
            }
        }
    }
    if (result == 0) {
        detach(node);
        strlcpy(node->name, leaf, sizeof(node->name));
        node->parent = parent;
        struct vfs_node **link = &parent->children;
        while (*link != NULL && strcmp((*link)->name, node->name) < 0) {
            link = &(*link)->next;
        }
        node->next = *link;
        *link = node;
        changed(node);
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

int vfs_chmod(const char *path, uint32_t mode, uint32_t uid)
{
    struct vfs_node *node;
    mutex_lock(&vfs_mutex);
    int result = lookup(path, uid, &node, NULL, NULL);
    if (result == 0 && uid != 0 && node->uid != uid) {
        result = TT_EPERM;
    }
    if (result == 0) {
        node->mode = mode & 0777;
        changed(node);
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

int vfs_chown(const char *path, uint32_t owner, uint32_t uid)
{
    struct vfs_node *node;
    mutex_lock(&vfs_mutex);
    int result = uid != 0 ? TT_EPERM : lookup(path, uid, &node, NULL, NULL);
    if (result == 0) {
        node->uid = owner;
        changed(node);
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

int vfs_access_execute(const char *path, uint32_t uid)
{
    struct vfs_node *node;
    mutex_lock(&vfs_mutex);
    int result = lookup(path, uid, &node, NULL, NULL);
    if (result == 0 && (node->type != TT_FILE || !allowed(node, uid, 1) || (node->mode & 0111) == 0)) {
        result = TT_EACCES;
    }
    mutex_unlock(&vfs_mutex);
    return result;
}

char *vfs_load(const char *path, uint32_t uid, size_t *size)
{
    struct vfs_file *file;
    struct tt_stat stat;
    if (vfs_stat(path, uid, &stat) != 0 || vfs_open(path, TT_READ, uid, &file) != 0) {
        return NULL;
    }
    char *data = kmalloc(stat.size + 1);
    if (data != NULL) {
        int64_t length = vfs_read(file, data, stat.size);
        data[length] = '\0';
        if (size != NULL) {
            *size = (size_t)length;
        }
    }
    vfs_close(file);
    return data;
}

int vfs_store(const char *path, const void *data, size_t size, uint32_t mode, uint32_t owner)
{
    struct vfs_file *file;
    int result = vfs_open(path, TT_WRITE | TT_CREATE | TT_TRUNCATE, 0, &file);
    if (result != 0) {
        return result;
    }
    int64_t written = vfs_write(file, data, size);
    vfs_close(file);
    vfs_chmod(path, mode, 0);
    vfs_chown(path, owner, 0);
    return written == (int64_t)size ? 0 : TT_ENOSPC;
}

static uint64_t octal(const char *text, size_t size)
{
    uint64_t value = 0;
    for (size_t i = 0; i < size && text[i] >= '0' && text[i] <= '7'; ++i) {
        value = value * 8 + (uint64_t)(text[i] - '0');
    }
    return value;
}

/* Dosya içerikleri kopyalanmaz; capacity 0, verinin arşivde durduğunu belirtir. */
void vfs_unpack_tar(const void *archive, size_t size)
{
    const char *p = archive, *end = p + size;
    mutex_lock(&vfs_mutex);
    while (p + 512 <= end && p[0] != '\0') {
        uint64_t length = octal(p + 124, 12);
        char raw[TT_PATH_MAX], path[TT_PATH_MAX];
        snprintf(raw, sizeof(raw), "%.155s/%.100s", p + 345, p);
        bool directory = p[156] == '5';
        if (length > (uint64_t)(end - p) - 512) {
            break;
        }
        struct vfs_node *node, *parent;
        const char *leaf;
        if ((directory || p[156] == '0') && vfs_normalize("/", raw, path)
            && lookup(path, 0, &node, &parent, &leaf) == TT_ENOENT && parent != NULL) {
            node = create(parent, leaf, directory ? TT_DIRECTORY : TT_FILE,
                          (uint32_t)octal(p + 100, 8) & 0777, 0);
            if (node != NULL && !directory) {
                node->data = (uint8_t *)(uintptr_t)(p + 512);
                node->size = length;
            }
        }
        p += 512 + ALIGN_UP(length, 512);
    }
    mutex_unlock(&vfs_mutex);
}

void vfs_init(void)
{
    static const char *const directories[] = {
        "/bin", "/etc", "/home", "/opt", "/opt/bin", "/opt/apps", "/var", "/var/ttpkg", "/tmp",
    };
    boot_seconds = rtc_seconds() - time_ns() / 1000000000;
    for (size_t i = 0; i < ARRAY_SIZE(directories); ++i) {
        vfs_mkdir(directories[i], strcmp(directories[i], "/tmp") == 0 ? 0777 : 0755, 0);
    }
}

static bool export_tree(struct vfs_node *node, char *path, size_t length, vfs_sink sink, void *context)
{
    size_t name = strlen(node->name);
    if (length + name + 2 > TT_PATH_MAX) {
        return false;
    }
    path[length] = '/';
    memcpy(path + length + 1, node->name, name + 1);
    length += name + 1;
    struct export_entry entry = { node->type, node->mode, node->uid, (uint32_t)length,
                                  node->size, node->modified };
    if (!sink(context, &entry, sizeof(entry)) || !sink(context, path, length)
        || (node->size != 0 && !sink(context, node->data, node->size))) {
        return false;
    }
    for (struct vfs_node *n = node->children; n != NULL; n = n->next) {
        if (!export_tree(n, path, length, sink, context)) {
            return false;
        }
    }
    path[length] = '\0';
    return true;
}

bool vfs_export(vfs_sink sink, void *context)
{
    static char path[TT_PATH_MAX];
    struct export_entry end = { .type = EXPORT_END };
    bool success = true;
    mutex_lock(&vfs_mutex);
    for (struct vfs_node *n = root.children; success && n != NULL; n = n->next) {
        if (persistent(n)) {
            success = export_tree(n, path, 0, sink, context);
        }
    }
    success = success && sink(context, &end, sizeof(end));
    mutex_unlock(&vfs_mutex);
    return success;
}

bool vfs_import(const uint8_t *p, size_t size)
{
    const uint8_t *limit = p + size;
    while ((size_t)(limit - p) >= sizeof(struct export_entry)) {
        struct export_entry entry;
        memcpy(&entry, p, sizeof(entry));
        p += sizeof(entry);
        if (entry.type == EXPORT_END) {
            return true;
        }
        if (entry.path_length >= TT_PATH_MAX || entry.size > MAX_FILE
            || (uint64_t)(limit - p) < entry.path_length + entry.size) {
            return false;
        }
        char path[TT_PATH_MAX];
        memcpy(path, p, entry.path_length);
        path[entry.path_length] = '\0';
        p += entry.path_length;
        if (entry.type == TT_DIRECTORY) {
            vfs_mkdir(path, entry.mode, 0);
            vfs_chmod(path, entry.mode, 0);
            vfs_chown(path, entry.uid, 0);
        } else if (vfs_store(path, p, entry.size, entry.mode, entry.uid) != 0) {
            return false;
        }
        struct vfs_node *node;
        mutex_lock(&vfs_mutex);
        if (lookup(path, 0, &node, NULL, NULL) == 0) {
            node->modified = entry.modified;
        }
        mutex_unlock(&vfs_mutex);
        p += entry.size;
    }
    return false;
}

uint64_t vfs_generation(void)
{
    return __atomic_load_n(&generation, __ATOMIC_RELAXED);
}
