#ifndef TTOS_ABI_H
#define TTOS_ABI_H

/* Çekirdek ile kullanıcı programlarının paylaştığı sistem çağrısı arayüzü. */

#include <stdint.h>

#define USER_BASE 0x400000000000UL
#define TT_NAME_MAX 64
#define TT_PATH_MAX 256
#define TT_NO_WAIT UINT64_MAX

enum tt_syscall {
    SYS_EXIT, SYS_WRITE, SYS_READ, SYS_OPEN, SYS_CLOSE, SYS_STAT, SYS_READDIR, SYS_MKDIR,
    SYS_UNLINK, SYS_RENAME, SYS_CHMOD, SYS_CHOWN, SYS_CHDIR, SYS_GETCWD, SYS_SBRK, SYS_SLEEP,
    SYS_UPTIME, SYS_DATE, SYS_SPAWN, SYS_WAIT, SYS_KILL, SYS_PROCESSES, SYS_GETKEY,
    SYS_IDENTITY, SYS_LOGIN, SYS_ELEVATE, SYS_SETUID, SYS_USER_ADD, SYS_USER_REMOVE,
    SYS_USER_PASSWORD, SYS_USER_LIST, SYS_SYSINFO, SYS_KERNEL_COMMAND, SYS_SYNC,
    SYS_WINDOW_CREATE, SYS_WINDOW_EVENT, SYS_WINDOW_PRESENT, SYS_WINDOW_RESIZE,
    SYS_WINDOW_TITLE, SYS_THEME_GET, SYS_THEME_SET, SYS_NOTIFY, SYS_PTY_OPEN, SYS_PTY_CELLS,
    SYS_PTY_INPUT, SYS_RELOAD_APPS, SYS_RANDOM, SYS_WINDOW_KEYS, SYS_COUNT,
};

enum tt_error {
    TT_EPERM = -1, TT_ENOENT = -2, TT_EIO = -5, TT_EBADF = -9, TT_ENOMEM = -12,
    TT_EACCES = -13, TT_EFAULT = -14, TT_EEXIST = -17, TT_ENOTDIR = -20, TT_EISDIR = -21,
    TT_EINVAL = -22, TT_ENOSPC = -28, TT_ENOTEMPTY = -39, TT_EINTR = -4, TT_ENOEXEC = -8,
};

enum tt_open { TT_READ = 1, TT_WRITE = 2, TT_CREATE = 4, TT_TRUNCATE = 8, TT_APPEND = 16 };
enum tt_type { TT_FILE = 1, TT_DIRECTORY = 2 };

struct tt_stat {
    uint32_t type, mode, uid, reserved;
    uint64_t size, modified;
    char name[TT_NAME_MAX];
};

struct tt_date {
    uint32_t year, month, day, hour, minute, second;
};

enum tt_spawn_flags { TT_SPAWN_DETACHED = 1 };

struct tt_spawn {
    const char *path;
    const char *const *argv;
    int32_t output;     /* Yönlendirilecek dosya; yoksa -1. */
    int32_t pty;        /* Yeni süreç için terminal; yoksa -1. */
    uint32_t flags;
};

struct tt_process {
    uint32_t pid, uid;
    uint64_t cpu_ms, memory;
    char name[24];
};

struct tt_identity {
    uint32_t uid, admin, pid, session;
    char name[32], full_name[48];
};

struct tt_user {
    uint32_t uid, admin;
    char name[32], full_name[48];
};

struct tt_sysinfo {
    uint64_t memory_total, memory_used, uptime_ms;
    uint32_t cpu_count, processes;
    char version[32], cpu[64], disk[64];
};

struct tt_theme {
    uint32_t dark, accent, accent_text, base, surface, raised, hover, text, muted, border, danger,
        success;
};

enum tt_event_type {
    TT_EVENT_NONE, TT_EVENT_MOVE, TT_EVENT_DOWN, TT_EVENT_UP, TT_EVENT_WHEEL, TT_EVENT_KEY,
    TT_EVENT_CLOSE, TT_EVENT_RESIZE, TT_EVENT_PTY, TT_EVENT_THEME, TT_EVENT_FOCUS,
    TT_EVENT_SCANCODE,
};

struct tt_event {
    uint32_t type, key, button;
    int32_t x, y;
};

struct tt_window {
    char title[TT_NAME_MAX];
    int32_t width, height, min_width, min_height;
    uint32_t resizable;
    uint32_t *pixels;
};

struct tt_pty_state {
    uint32_t columns, rows, cursor_x, cursor_y;
};

enum tt_key {
    KEY_UP = 0xe000, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END,
    KEY_PAGE_UP, KEY_PAGE_DOWN, KEY_DELETE, KEY_ESCAPE, KEY_SUPER, KEY_ALT_TAB, KEY_ALT_F4,
};

#endif
