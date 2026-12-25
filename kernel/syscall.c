#include <ttos/cpu.h>
#include <ttos/gui.h>
#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/platform.h>
#include <ttos/process.h>
#include <ttos/shell.h>
#include <ttos/storage.h>
#include <ttos/tty.h>
#include <ttos/users.h>
#include <ttos/version.h>

/*
 * Sistem çağrıları: int 0x80; numara rax'ta, parametreler rdi, rsi, rdx, r10
 * ve r8'de, sonuç rax'ta. Kullanıcı adresleri kullanılmadan önce doğrulanır.
 */

enum { ARGUMENTS = 32, ARGUMENT_BYTES = 2800, MAX_IO = 1 << 26, HEAP_LIMIT = 0x20000000 };
#define HEAP_START (USER_BASE + 0x10000000UL)

static bool user_path(uint64_t address, char output[TT_PATH_MAX])
{
    char raw[TT_PATH_MAX];
    return user_string(address, raw, sizeof(raw))
        && vfs_normalize(current_process()->cwd, raw, output);
}

static int64_t sys_write(struct process *p, uint64_t fd, uint64_t buffer, uint64_t size)
{
    if (fd >= PROCESS_FILES || size > MAX_IO) {
        return TT_EINVAL;
    }
    if (!user_range(buffer, size, false)) {
        return TT_EFAULT;
    }
    if (p->files[fd] != NULL) {
        return vfs_write(p->files[fd], (const void *)buffer, size);
    }
    if (fd > 2 || p->tty == NULL) {
        return fd > 2 ? TT_EBADF : (int64_t)size;
    }
    for (uint64_t done = 0; done < size; done += 512) {
        uint64_t part = size - done < 512 ? size - done : 512;
        tty_write(p->tty, (const char *)buffer + done, part);
    }
    return (int64_t)size;
}

static int64_t sys_open(struct process *p, uint64_t address, uint32_t flags)
{
    char path[TT_PATH_MAX];
    struct vfs_file *file;
    if (!user_path(address, path)) {
        return TT_EFAULT;
    }
    for (int fd = 3; fd < PROCESS_FILES; ++fd) {
        if (p->files[fd] == NULL) {
            int result = vfs_open(path, flags, p->uid, &file);
            if (result == 0) {
                p->files[fd] = file;
            }
            return result == 0 ? fd : result;
        }
    }
    return TT_ENOMEM;
}

static int64_t sys_sbrk(struct process *p, uint64_t size)
{
    uint64_t old = p->heap_end, bytes = ALIGN_UP(size, PAGE_SIZE);
    if (size > HEAP_LIMIT || old + bytes > HEAP_START + HEAP_LIMIT) {
        return TT_ENOMEM;
    }
    for (uint64_t offset = 0; offset < bytes; offset += PAGE_SIZE) {
        void *page = pmm_alloc(1);
        if (page == NULL || !user_map(p, old + offset, (uint64_t)page, 1, false)) {
            pmm_free(page, 1);
            return TT_ENOMEM;
        }
        memset(page, 0, PAGE_SIZE);
        p->heap_end += PAGE_SIZE;
        ++p->pages;
    }
    return (int64_t)old;
}

static int64_t sys_spawn(struct process *p, uint64_t address)
{
    struct tt_spawn request;
    char path[TT_PATH_MAX];
    if (!user_range(address, sizeof(request), false)) {
        return TT_EFAULT;
    }
    memcpy(&request, (const void *)address, sizeof(request));
    if (!user_path((uint64_t)request.path, path)) {
        return TT_EFAULT;
    }
    struct process_options options = { .path = path, .cwd = p->cwd, .uid = p->uid,
                                       .login_uid = p->login_uid, .tty = p->tty, .parent = p,
                                       .detached = (request.flags & TT_SPAWN_DETACHED) != 0 };
    if (request.pty >= 0 && (options.tty = tty_pty((uint32_t)request.pty, p->pid)) == NULL) {
        return TT_EBADF;
    }
    if (request.output >= 0) {
        if (request.output >= PROCESS_FILES || p->files[request.output] == NULL) {
            return TT_EBADF;
        }
        options.output = p->files[request.output];
    }
    char *text = kmalloc(ARGUMENT_BYTES);
    const char *argv[ARGUMENTS + 1];
    size_t used = 0, count = 0;
    int64_t result = text == NULL ? TT_ENOMEM : 0;
    for (; result == 0; ++count) {
        uint64_t slot = (uint64_t)&request.argv[count];
        if (!user_range(slot, 8, false)) {
            result = TT_EFAULT;
        } else if (request.argv[count] == NULL) {
            break;
        } else if (count == ARGUMENTS || used >= ARGUMENT_BYTES
                   || !user_string((uint64_t)request.argv[count], text + used, ARGUMENT_BYTES - used)) {
            result = TT_EINVAL;
        } else {
            argv[count] = text + used;
            used += strlen(text + used) + 1;
        }
    }
    if (result == 0) {
        argv[count] = NULL;
        options.argv = argv;
        result = process_spawn(&options);
    }
    kfree(text);
    return result;
}

static int64_t sys_identity(struct process *p, uint64_t address)
{
    struct tt_identity identity = { .uid = p->uid, .pid = p->pid };
    struct tt_user user;
    if (!user_range(address, sizeof(identity), true)) {
        return TT_EFAULT;
    }
    strlcpy(identity.name, "root", sizeof(identity.name));
    strlcpy(identity.full_name, "Sistem yöneticisi", sizeof(identity.full_name));
    if (users_find(p->login_uid, &user)) {
        identity.admin = user.admin;
        identity.session = user.uid;
        strlcpy(identity.name, user.name, sizeof(identity.name));
        strlcpy(identity.full_name, user.full_name, sizeof(identity.full_name));
    }
    memcpy((void *)address, &identity, sizeof(identity));
    return 0;
}

static int64_t sys_elevate(struct process *p, uint64_t password_address)
{
    char password[128];
    struct tt_user user;
    if (!user_string(password_address, password, sizeof(password))) {
        return TT_EFAULT;
    }
    bool allowed = users_find(p->login_uid, &user) && user.admin
                && users_authenticate(user.name, password, &user);
    memset(password, 0, sizeof(password));
    if (!allowed) {
        return TT_EPERM;
    }
    p->uid = 0;
    return 0;
}

static int64_t sys_user_add(struct process *p, uint64_t name, uint64_t full, uint64_t secret, bool admin)
{
    char texts[3][128];
    if (p->uid != 0) {
        return TT_EPERM;
    }
    if (!user_string(name, texts[0], 128) || !user_string(full, texts[1], 128)
        || !user_string(secret, texts[2], 128)) {
        return TT_EFAULT;
    }
    int result = users_add(texts[0], texts[1], texts[2], admin);
    memset(texts, 0, sizeof(texts));
    return result;
}

/* Kullanıcı kendi parolasını eski parolasıyla, root herkesinkini değiştirir. */
static int64_t sys_user_password(struct process *p, uint64_t name, uint64_t old, uint64_t new)
{
    char texts[3][128];
    struct tt_user user;
    if (!user_string(name, texts[0], 128) || !user_string(old, texts[1], 128)
        || !user_string(new, texts[2], 128)) {
        return TT_EFAULT;
    }
    if (p->uid != 0) {
        bool own = users_find(p->login_uid, &user) && strcmp(user.name, texts[0]) == 0;
        if (!own || !users_authenticate(texts[0], texts[1], NULL)) {
            return TT_EPERM;
        }
    }
    int result = users_set_password(texts[0], texts[2]);
    memset(texts, 0, sizeof(texts));
    return result;
}

static int64_t sys_sysinfo(uint64_t address)
{
    struct tt_sysinfo info = { .uptime_ms = time_ns() / 1000000, .cpu_count = cpu_online_count,
                               .processes = (uint32_t)process_snapshot(NULL, 0) };
    struct memory_stats stats;
    if (!user_range(address, sizeof(info), true)) {
        return TT_EFAULT;
    }
    memory_get_stats(&stats);
    info.memory_total = stats.total_pages * PAGE_SIZE;
    info.memory_used = (stats.total_pages - stats.free_pages) * PAGE_SIZE;
    strlcpy(info.version, TTOS_VERSION, sizeof(info.version));
    strlcpy(info.cpu, cpu_identity.brand, sizeof(info.cpu));
    storage_describe(info.disk, sizeof(info.disk));
    memcpy((void *)address, &info, sizeof(info));
    return 0;
}

static int64_t list_copy(uint64_t address, uint64_t capacity, size_t item, bool processes)
{
    capacity = capacity < PROCESS_MAX ? capacity : PROCESS_MAX;
    if (!user_range(address, capacity * item, true)) {
        return TT_EFAULT;
    }
    void *items = kzalloc(PROCESS_MAX * item);
    if (items == NULL) {
        return TT_ENOMEM;
    }
    size_t count = processes ? process_snapshot(items, capacity) : users_list(items, capacity);
    count = count < capacity ? count : capacity;
    memcpy((void *)address, items, count * item);
    kfree(items);
    return (int64_t)count;
}

static int64_t sys_kill(struct process *p, uint32_t pid)
{
    bool found;
    uint32_t owner = process_owner(pid, &found);
    if (!found) {
        return TT_ENOENT;
    }
    if (p->uid != 0 && owner != p->uid) {
        return TT_EPERM;
    }
    return process_kill(pid) ? 0 : TT_ENOENT;
}

static int64_t sys_path(struct process *p, uint64_t number, uint64_t a, uint64_t b, uint64_t c)
{
    char path[TT_PATH_MAX], other[TT_PATH_MAX];
    struct tt_stat stat;
    int result;
    if (!user_path(a, path)) {
        return TT_EFAULT;
    }
    switch (number) {
    case SYS_STAT:
    case SYS_READDIR:
        if (!user_range(number == SYS_STAT ? b : c, sizeof(stat), true)) {
            return TT_EFAULT;
        }
        result = number == SYS_STAT ? vfs_stat(path, p->uid, &stat)
                                    : vfs_readdir(path, (uint32_t)b, p->uid, &stat);
        if (result == (number == SYS_STAT ? 0 : 1)) {
            memcpy((void *)(number == SYS_STAT ? b : c), &stat, sizeof(stat));
        }
        return result;
    case SYS_MKDIR: return vfs_mkdir(path, (uint32_t)b, p->uid);
    case SYS_UNLINK: return vfs_unlink(path, p->uid);
    case SYS_RENAME: return user_path(b, other) ? vfs_rename(path, other, p->uid) : TT_EFAULT;
    case SYS_CHMOD: return vfs_chmod(path, (uint32_t)b, p->uid);
    case SYS_CHOWN: return vfs_chown(path, (uint32_t)b, p->uid);
    case SYS_CHDIR:
        result = vfs_readdir(path, UINT32_MAX, p->uid, &stat);
        if (result == 0) {
            strlcpy(p->cwd, path, sizeof(p->cwd));
        }
        return result;
    default: return TT_EINVAL;
    }
}

static int64_t dispatch(struct process *p, uint64_t number, uint64_t a, uint64_t b, uint64_t c,
                        uint64_t d)
{
    char text[TT_PATH_MAX];
    switch (number) {
    case SYS_EXIT: process_exit((int)a);
    case SYS_WRITE: return sys_write(p, a, b, c);
    case SYS_READ:
        if (a >= PROCESS_FILES || p->files[a] == NULL) {
            return TT_EBADF;
        }
        return c <= MAX_IO && user_range(b, c, true) ? vfs_read(p->files[a], (void *)b, c) : TT_EFAULT;
    case SYS_OPEN: return sys_open(p, a, (uint32_t)b);
    case SYS_CLOSE:
        if (a >= PROCESS_FILES || p->files[a] == NULL) {
            return TT_EBADF;
        }
        vfs_close(p->files[a]);
        p->files[a] = NULL;
        return 0;
    case SYS_STAT: case SYS_READDIR: case SYS_MKDIR: case SYS_UNLINK: case SYS_RENAME:
    case SYS_CHMOD: case SYS_CHOWN: case SYS_CHDIR:
        return sys_path(p, number, a, b, c);
    case SYS_GETCWD:
        if (b < strlen(p->cwd) + 1 || !user_range(a, strlen(p->cwd) + 1, true)) {
            return TT_EFAULT;
        }
        memcpy((void *)a, p->cwd, strlen(p->cwd) + 1);
        return 0;
    case SYS_SBRK: return sys_sbrk(p, a);
    case SYS_SLEEP: thread_sleep_user(a < 86400000 ? a : 86400000); return 0;
    case SYS_UPTIME: return (int64_t)(time_ns() / 1000000);
    case SYS_DATE: {
        struct rtc_time t;
        if (!user_range(a, sizeof(struct tt_date), true)) {
            return TT_EFAULT;
        }
        rtc_read(&t);
        *(struct tt_date *)a = (struct tt_date){ t.year, t.month, t.day, t.hour, t.minute, t.second };
        return 0;
    }
    case SYS_SPAWN: return sys_spawn(p, a);
    case SYS_WAIT: return process_wait((uint32_t)a);
    case SYS_KILL: return sys_kill(p, (uint32_t)a);
    case SYS_PROCESSES: return list_copy(a, b, sizeof(struct tt_process), true);
    case SYS_GETKEY: return p->tty == NULL ? TT_EBADF : (int64_t)tty_read_key_user(p->tty, a);
    case SYS_IDENTITY: return sys_identity(p, a);
    case SYS_LOGIN: {
        char password[128];
        struct tt_user user;
        if (p->uid != 0 || !user_string(a, text, sizeof(text)) || !user_string(b, password, 128)) {
            return TT_EPERM;
        }
        bool valid = users_authenticate(text, password, &user);
        memset(password, 0, sizeof(password));
        if (!valid) {
            return TT_EPERM;
        }
        p->uid = p->login_uid = user.uid;
        return (int64_t)user.uid;
    }
    case SYS_ELEVATE: return sys_elevate(p, a);
    case SYS_SETUID:
        if (p->uid != 0) {
            return TT_EPERM;
        }
        p->uid = (uint32_t)a;
        return 0;
    case SYS_USER_ADD: return sys_user_add(p, a, b, c, d != 0);
    case SYS_USER_REMOVE:
        return p->uid != 0 ? TT_EPERM : !user_string(a, text, sizeof(text)) ? TT_EFAULT : users_remove(text);
    case SYS_USER_PASSWORD: return sys_user_password(p, a, b, c);
    case SYS_USER_LIST: return list_copy(a, b, sizeof(struct tt_user), false);
    case SYS_SYSINFO: return sys_sysinfo(a);
    case SYS_KERNEL_COMMAND:
        if (p->tty == NULL || !user_string(a, text, sizeof(text))) {
            return TT_EFAULT;
        }
        return shell_run_command(p->tty, text, p->uid == 0) ? 0 : TT_ENOENT;
    case SYS_SYNC: return storage_sync() ? 0 : TT_EIO;
    case SYS_WINDOW_CREATE:
        return user_range(a, sizeof(struct tt_window), true) ? gui_window_create(p, (struct tt_window *)a)
                                                             : TT_EFAULT;
    case SYS_WINDOW_EVENT:
        return user_range(b, sizeof(struct tt_event), true)
             ? gui_window_event(p, (int)a, (struct tt_event *)b, c) : TT_EFAULT;
    case SYS_WINDOW_PRESENT: return gui_window_present(p, (int)a);
    case SYS_WINDOW_RESIZE:
        return user_range(b, sizeof(struct tt_window), true)
             ? gui_window_resize(p, (int)a, (struct tt_window *)b) : TT_EFAULT;
    case SYS_WINDOW_TITLE:
        return user_string(b, text, sizeof(text)) ? gui_window_title(p, (int)a, text) : TT_EFAULT;
    case SYS_THEME_GET:
        if (!user_range(a, sizeof(struct tt_theme), true)) {
            return TT_EFAULT;
        }
        gui_theme((struct tt_theme *)a);
        return 0;
    case SYS_THEME_SET: return gui_theme_set(p, a != 0, (uint32_t)b & 0xffffff);
    case SYS_NOTIFY:
        if (!user_string(a, text, sizeof(text))) {
            return TT_EFAULT;
        }
        gui_notify(text);
        return 0;
    case SYS_PTY_OPEN: return tty_pty_open(p->pid, (uint32_t)a, (uint32_t)b, (uint32_t)c);
    case SYS_PTY_CELLS: {
        struct tty *pty = tty_pty((uint32_t)a, p->pid);
        unsigned int cells = pty != NULL ? tty_columns(pty) * tty_rows(pty) : 0;
        if (pty == NULL || !user_range(b, cells * 4UL, true)
            || !user_range(c, sizeof(struct tt_pty_state), true)) {
            return TT_EFAULT;
        }
        tty_pty_cells(pty, (uint32_t *)b, (struct tt_pty_state *)c, (int)d);
        return 0;
    }
    case SYS_PTY_INPUT: {
        struct tty *pty = tty_pty((uint32_t)a, p->pid);
        if (pty == NULL) {
            return TT_EBADF;
        }
        tty_input(pty, (uint32_t)b);
        return 0;
    }
    case SYS_RELOAD_APPS: gui_reload_apps(); return 0;
    case SYS_RANDOM:
        if (b > 4096 || !user_range(a, b, true)) {
            return TT_EFAULT;
        }
        random_bytes((void *)a, b);
        return 0;
    case SYS_WINDOW_KEYS: return gui_window_keys(p, (int)a, b != 0);
    default: return TT_EINVAL;
    }
}

void syscall_handle(struct interrupt_frame *f)
{
    struct process *process = this_cpu()->current->process;
    __asm__ volatile("sti");
    f->rax = (uint64_t)dispatch(process, f->rax, f->rdi, f->rsi, f->rdx, f->r10);
}
