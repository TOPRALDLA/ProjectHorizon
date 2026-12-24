#ifndef TTOS_PROCESS_H
#define TTOS_PROCESS_H

#include <ttos/abi.h>
#include <ttos/sched.h>
#include <ttos/vfs.h>

enum { PROCESS_FILES = 16, PROCESS_MAX = 128 };

struct tty;

struct process {
    bool used, exited, detached;
    volatile bool killed;
    uint32_t pid, parent;
    uint32_t uid, login_uid;    /* sudo uid'i 0 yapar; login_uid değişmez. */
    int exit_code;
    char name[24], cwd[TT_PATH_MAX];
    uint64_t root, heap_end, pages, entry, stack, argument_count, arguments;
    struct thread *thread;
    struct tty *tty;
    struct vfs_file *files[PROCESS_FILES];
};

struct process_options {
    const char *path;
    const char *const *argv;
    const char *cwd;
    uint32_t uid, login_uid;
    struct tty *tty;
    struct vfs_file *output;
    struct process *parent;
    bool detached;
};

static inline struct process *current_process(void)
{
    uint64_t flags = irq_save();
    struct process *process = this_cpu()->current->process;
    irq_restore(flags);
    return process;
}

int process_spawn(const struct process_options *options);
_Noreturn void process_exit(int code);
int process_wait(uint32_t pid);
bool process_kill(uint32_t pid);
void process_kill_session(uint32_t login_uid);
void process_kill_tty(const struct tty *tty);
bool process_tty_in_use(const struct tty *tty);
uint32_t process_owner(uint32_t pid, bool *found);
size_t process_snapshot(struct tt_process *output, size_t capacity);
void process_check_killed(void);
_Noreturn void process_fault(const char *reason, uint64_t rip);

bool user_range(uint64_t address, uint64_t size, bool write);
bool user_string(uint64_t address, char *output, size_t size);
bool user_map(struct process *process, uint64_t address, uint64_t physical, uint64_t pages, bool shared);
void user_unmap(struct process *process, uint64_t address, uint64_t pages);

struct interrupt_frame;
void syscall_handle(struct interrupt_frame *frame);

#endif
