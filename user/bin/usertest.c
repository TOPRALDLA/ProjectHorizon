#include "../lib/tt.h"

/* Kullanıcı modunun sınırlarını dener: çekirdek her hatalı isteği reddetmelidir. */

static int failures, checks;

static void check(const char *name, bool passed)
{
    ++checks;
    failures += passed ? 0 : 1;
    printf("  %s  %s\n", passed ? "\033[1;32mOK\033[0m  " : "\033[1;31mFAIL\033[0m", name);
}

static int child(const char *mode)
{
    const char *const argv[] = { "usertest", mode, NULL };
    return run("/bin/usertest", argv, -1, true);
}

static void misbehave(const char *mode)
{
    int *volatile nothing = NULL;
    volatile uint64_t *kernel = (volatile uint64_t *)0x100000;
    if (strcmp(mode, "null") == 0) {
        *nothing = 1;
    } else if (strcmp(mode, "read") == 0) {
        exit((int)(*kernel & 1));
    } else if (strcmp(mode, "write") == 0) {
        *kernel = 0;
    } else if (strcmp(mode, "cli") == 0) {
        __asm__ volatile("cli");
    } else if (strcmp(mode, "port") == 0) {
        __asm__ volatile("outb %%al, $0x64" : : "a"(0xfe));
    } else if (strcmp(mode, "sse") == 0) {
        __asm__ volatile(".byte 0x0f, 0x57, 0xc0");
    } else if (strcmp(mode, "stack") == 0) {
        __asm__ volatile("1: pushq $0; jmp 1b");
    } else if (strcmp(mode, "text") == 0) {
        *(volatile uint8_t *)USER_BASE = 0;
    } else if (strcmp(mode, "nx") == 0) {
        static uint8_t code[] = { 0xc3 };
        ((void (*)(void))(uintptr_t)code)();
    } else if (strcmp(mode, "loop") == 0) {
        for (;;) {
        }
    }
    exit(0);
}

int main(int argc, char **argv)
{
    static const char *const crimes[] = { "null", "read", "write", "cli", "port", "sse", "stack", "text", "nx" };
    char name[48], path[TT_PATH_MAX], buffer[64];
    struct tt_identity me;
    struct tt_sysinfo before, after;
    if (argc > 1) {
        misbehave(argv[1]);
    }
    SYS1(SYS_IDENTITY, &me);
    for (size_t i = 0; i < ARRAY_SIZE(crimes); ++i) {
        snprintf(name, sizeof(name), "crash is contained: %s", crimes[i]);
        check(name, child(crimes[i]) == 139);
    }
    check("bad pointer: null", SYS3(SYS_WRITE, 1, 0, 16) == TT_EFAULT);
    check("bad pointer: kernel", SYS3(SYS_WRITE, 1, 0x100000, 16) == TT_EFAULT);
    check("bad pointer: wraps around", SYS3(SYS_WRITE, 1, USER_BASE, ~0UL) < 0);
    check("bad pointer: read into code", SYS1(SYS_SYSINFO, USER_BASE) == TT_EFAULT);
    check("unknown system call", SYS0(9999) == TT_EINVAL && SYS0(-1) == TT_EINVAL);
    check("bad descriptor", SYS1(SYS_CLOSE, 99) == TT_EBADF && SYS3(SYS_READ, 15, buffer, 8) == TT_EBADF);
    check("waiting for a stranger fails", SYS1(SYS_WAIT, 1) == TT_ENOENT);
    if (me.uid != 0) {
        check("password file is private", SYS2(SYS_OPEN, "/etc/users", TT_READ) == TT_EACCES);
        check("system files are read only", SYS2(SYS_OPEN, "/bin/sh", TT_WRITE) == TT_EACCES
              && SYS1(SYS_UNLINK, "/bin/sh") == TT_EACCES && SYS2(SYS_CHMOD, "/bin/sh", 0777) < 0);
        check("root calls are refused", SYS1(SYS_SETUID, 0) == TT_EPERM && SYS4(SYS_USER_ADD, "x", "x", "xxxx", 1) == TT_EPERM
              && SYS1(SYS_ELEVATE, "wrong password") == TT_EPERM);
        check("cannot kill root processes", SYS1(SYS_KILL, 1) != 0);
    }
    home_path(path, sizeof(path));
    size_t length = strlen(path);
    strlcpy(path + length, "/.usertest", sizeof(path) - length);
    char *data = malloc(300000);
    for (int i = 0; i < 300000; ++i) {
        data[i] = (char)(i * 7);
    }
    size_t size = 0;
    bool stored = store_file(path, data, 300000, TT_TRUNCATE) == 0;
    char *loaded = load_file(path, &size);
    check("files keep their content", stored && loaded != NULL && size == 300000 && memcmp(data, loaded, size) == 0);
    free(data);
    free(loaded);
    check("file is removed", SYS1(SYS_UNLINK, path) == 0 && SYS2(SYS_OPEN, path, TT_READ) == TT_ENOENT);
    const char *const loop[] = { "usertest", "loop", NULL };
    struct tt_spawn request = { "/bin/usertest", loop, -1, -1, 0 };
    int64_t pid = SYS1(SYS_SPAWN, &request);
    SYS1(SYS_SLEEP, 50);
    check("busy process can be killed", SYS1(SYS_KILL, pid) == 0 && SYS1(SYS_WAIT, pid) == 137);
    child("exit");
    SYS1(SYS_SYSINFO, &before);
    bool started = true;
    for (int i = 0; i < 300; ++i) {
        started = started && child("exit") == 0;
    }
    SYS1(SYS_SLEEP, 100);
    SYS1(SYS_SYSINFO, &after);
    check("300 processes ran", started);
    check("memory is returned", after.memory_used <= before.memory_used + 512 * 1024);
    printf("User test: %d run, %d failed\n", checks, failures);
    return failures != 0;
}
