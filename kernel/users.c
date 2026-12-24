#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/mutex.h>
#include <ttos/platform.h>
#include <ttos/sha256.h>
#include <ttos/users.h>
#include <ttos/vfs.h>

enum { MAX_USERS = 16, SALT_SIZE = 16, HASH_ROUNDS = 20000, MIN_PASSWORD = 4, FIRST_UID = 1000 };

#define USERS_FILE "/etc/users"

struct account {
    struct tt_user user;
    char salt[SALT_SIZE * 2 + 1], hash[65];
};

static struct mutex users_mutex;
static struct account accounts[MAX_USERS];

void random_bytes(void *buffer, size_t size)
{
    static uint64_t counter;
    uint8_t *output = buffer, digest[32];
    uint32_t r[4];
    cpuid(1, 0, r);
    bool hardware = (r[2] & (1U << 30)) != 0;
    while (size != 0) {
        uint64_t seed[8] = { read_tsc(), time_ns(), kernel_ticks(),
                             __atomic_add_fetch(&counter, 1, __ATOMIC_RELAXED) };
        for (int i = 4; hardware && i < 8; ++i) {
            __asm__ volatile("rdrand %0" : "=r"(seed[i]) : : "cc");
        }
        struct sha256 hash;
        sha256_init(&hash);
        sha256_update(&hash, seed, sizeof(seed));
        sha256_final(&hash, digest);
        size_t part = size < 32 ? size : 32;
        memcpy(output, digest, part);
        output += part;
        size -= part;
    }
}

static void hash_password(const char *salt, const char *password, char output[65])
{
    uint8_t digest[32];
    struct sha256 hash;
    sha256_init(&hash);
    sha256_update(&hash, salt, strlen(salt));
    sha256_update(&hash, password, strlen(password));
    sha256_final(&hash, digest);
    for (int i = 0; i < HASH_ROUNDS; ++i) {
        sha256_init(&hash);
        sha256_update(&hash, digest, sizeof(digest));
        sha256_update(&hash, password, strlen(password));
        sha256_final(&hash, digest);
    }
    hex_encode(digest, 32, output);
}

static char *field(char **cursor)
{
    char *start = *cursor;
    while (**cursor != '\0' && **cursor != ':') {
        ++*cursor;
    }
    if (**cursor == ':') {
        *(*cursor)++ = '\0';
    }
    return start;
}

/* users_mutex tutulurken çağrılır. */
static size_t load(void)
{
    size_t count = 0;
    char *text = vfs_load(USERS_FILE, 0, NULL);
    for (char *line = text; line != NULL && *line != '\0' && count < MAX_USERS;) {
        char *end = line;
        while (*end != '\0' && *end != '\n') {
            ++end;
        }
        char *next = *end == '\n' ? end + 1 : end;
        *end = '\0';
        struct account *account = &accounts[count];
        memset(account, 0, sizeof(*account));
        uint64_t uid = 0;
        strlcpy(account->user.name, field(&line), sizeof(account->user.name));
        bool valid = parse_u64(field(&line), &uid) && uid >= FIRST_UID;
        account->user.uid = (uint32_t)uid;
        account->user.admin = strcmp(field(&line), "1") == 0;
        strlcpy(account->salt, field(&line), sizeof(account->salt));
        strlcpy(account->hash, field(&line), sizeof(account->hash));
        strlcpy(account->user.full_name, field(&line), sizeof(account->user.full_name));
        count += valid ? 1 : 0;
        line = next;
    }
    kfree(text);
    return count;
}

static int save(size_t count)
{
    size_t capacity = MAX_USERS * 256, length = 0;
    char *text = kmalloc(capacity);
    if (text == NULL) {
        return TT_ENOMEM;
    }
    text[0] = '\0';
    for (size_t i = 0; i < count; ++i) {
        const struct account *a = &accounts[i];
        length += (size_t)snprintf(text + length, capacity - length, "%s:%u:%u:%s:%s:%s\n",
                                   a->user.name, a->user.uid, a->user.admin, a->salt, a->hash,
                                   a->user.full_name);
    }
    int result = vfs_store(USERS_FILE, text, length, 0600, 0);
    kfree(text);
    return result;
}

static int find(size_t count, const char *name)
{
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(accounts[i].user.name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

size_t users_list(struct tt_user *users, size_t capacity)
{
    mutex_lock(&users_mutex);
    size_t count = load();
    for (size_t i = 0; i < count && i < capacity; ++i) {
        users[i] = accounts[i].user;
    }
    mutex_unlock(&users_mutex);
    return count;
}

bool users_find(uint32_t uid, struct tt_user *user)
{
    bool found = false;
    mutex_lock(&users_mutex);
    size_t count = load();
    for (size_t i = 0; i < count && !found; ++i) {
        if (accounts[i].user.uid == uid) {
            *user = accounts[i].user;
            found = true;
        }
    }
    mutex_unlock(&users_mutex);
    return found;
}

bool users_authenticate(const char *name, const char *password, struct tt_user *user)
{
    char salt[SALT_SIZE * 2 + 1] = "0", expected[65] = "", actual[65];
    struct tt_user candidate = { 0 };
    mutex_lock(&users_mutex);
    int index = find(load(), name);
    if (index >= 0) {
        memcpy(salt, accounts[index].salt, sizeof(salt));
        memcpy(expected, accounts[index].hash, sizeof(expected));
        candidate = accounts[index].user;
    }
    mutex_unlock(&users_mutex);
    hash_password(salt, password, actual);
    uint8_t difference = index >= 0 ? 0 : 1;
    for (size_t i = 0; i < 64; ++i) {
        difference |= (uint8_t)(actual[i] ^ expected[i]);
    }
    if (difference != 0) {
        thread_sleep_ms(1000);
        return false;
    }
    if (user != NULL) {
        *user = candidate;
    }
    return true;
}

static bool valid_name(const char *name)
{
    size_t length = strlen(name);
    if (length == 0 || length >= sizeof(((struct tt_user *)0)->name) || name[0] == '-') {
        return false;
    }
    for (; *name != '\0'; ++name) {
        if (!((*name >= 'a' && *name <= 'z') || (*name >= '0' && *name <= '9') || *name == '-'
              || *name == '_')) {
            return false;
        }
    }
    return true;
}

static void set_secret(struct account *account, const char *password)
{
    uint8_t salt[SALT_SIZE];
    random_bytes(salt, sizeof(salt));
    hex_encode(salt, sizeof(salt), account->salt);
    hash_password(account->salt, password, account->hash);
}

int users_add(const char *name, const char *full_name, const char *password, bool admin)
{
    if (!valid_name(name) || strcmp(name, "root") == 0 || strlen(password) < MIN_PASSWORD) {
        return TT_EINVAL;
    }
    mutex_lock(&users_mutex);
    size_t count = load();
    int result = find(count, name) >= 0 ? TT_EEXIST : count == MAX_USERS ? TT_ENOSPC : 0;
    if (result == 0) {
        struct account *account = &accounts[count];
        memset(account, 0, sizeof(*account));
        uint32_t uid = FIRST_UID;
        for (size_t i = 0; i < count; ++i) {
            uid = accounts[i].user.uid >= uid ? accounts[i].user.uid + 1 : uid;
        }
        account->user.uid = uid;
        account->user.admin = admin;
        strlcpy(account->user.name, name, sizeof(account->user.name));
        strlcpy(account->user.full_name, full_name[0] != '\0' ? full_name : name,
                sizeof(account->user.full_name));
        for (char *p = account->user.full_name; *p != '\0'; ++p) {
            if (*p == ':' || (uint8_t)*p < 32) {
                *p = ' ';
            }
        }
        set_secret(account, password);
        result = save(count + 1);
        if (result == 0) {
            static const char *const folders[] = { "", "/Belgeler", "/Resimler", "/.config" };
            for (size_t i = 0; i < ARRAY_SIZE(folders); ++i) {
                char path[TT_PATH_MAX];
                snprintf(path, sizeof(path), "/home/%s%s", name, folders[i]);
                vfs_mkdir(path, 0700, 0);
                vfs_chown(path, uid, 0);
            }
        }
    }
    mutex_unlock(&users_mutex);
    return result;
}

int users_remove(const char *name)
{
    mutex_lock(&users_mutex);
    size_t count = load(), admins = 0;
    int index = find(count, name), result = TT_ENOENT;
    for (size_t i = 0; i < count; ++i) {
        admins += accounts[i].user.admin != 0 ? 1 : 0;
    }
    if (index >= 0) {
        result = accounts[index].user.admin && admins == 1 ? TT_EPERM : 0;
    }
    if (result == 0) {
        memmove(&accounts[index], &accounts[index + 1],
                (count - (size_t)index - 1) * sizeof(accounts[0]));
        result = save(count - 1);
    }
    mutex_unlock(&users_mutex);
    return result;
}

int users_set_password(const char *name, const char *password)
{
    if (strlen(password) < MIN_PASSWORD) {
        return TT_EINVAL;
    }
    mutex_lock(&users_mutex);
    size_t count = load();
    int index = find(count, name), result = TT_ENOENT;
    if (index >= 0) {
        set_secret(&accounts[index], password);
        result = save(count);
    }
    mutex_unlock(&users_mutex);
    return result;
}
