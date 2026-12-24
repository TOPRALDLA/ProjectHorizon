#include <ttos/cpu.h>
#include <ttos/gui.h>
#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/memory.h>
#include <ttos/process.h>
#include <ttos/tty.h>

/*
 * Her süreç tek thread'dir ve kendi sayfa tablosuna sahiptir. Çekirdek eşlemesi
 * PML4'ün ilk yarısında bütün süreçlerce paylaşılır; kullanıcı belleği yalnız
 * 128. girdidedir. Süreç tek işlemcide çalıştığı ve yalnız kendi belleğini
 * değiştirdiği için başka işlemcilere TLB bildirimi gerekmez.
 */

#define PTE_PRESENT (1UL << 0)
#define PTE_WRITE (1UL << 1)
#define PTE_USER (1UL << 2)
#define PTE_SHARED (1UL << 9)
#define PTE_NX (1UL << 63)
#define PTE_ADDRESS 0x000ffffffffff000UL
#define USER_LIMIT (USER_BASE + (1UL << 39))
#define STACK_TOP (USER_BASE + 0x40000000UL)
#define HEAP_START (USER_BASE + 0x10000000UL)

enum { USER_SLOT = 128, USER_STACK_PAGES = 32, ARGUMENT_MAX = 32, MAX_IMAGE_PAGES = 16384 };

struct elf_header {
    uint8_t ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, program_offset, section_offset;
    uint32_t flags;
    uint16_t header_size, program_size, program_count, section_size, section_count, names;
};

struct elf_program {
    uint32_t type, flags;
    uint64_t offset, virtual, physical, file_size, memory_size, align;
};

_Noreturn void enter_user(uint64_t rip, uint64_t rsp, uint64_t argc, uint64_t argv);

static struct process table[PROCESS_MAX];
static uint32_t next_pid = 1;
static spinlock_t process_lock = SPINLOCK_INIT;

static uint64_t *page_entry(uint64_t root, uint64_t address, bool allocate)
{
    uint64_t *level = (uint64_t *)root;
    for (int shift = 39; shift > 12; shift -= 9) {
        uint64_t *entry = &level[(address >> shift) & 511];
        if ((*entry & PTE_PRESENT) == 0) {
            uint64_t *next = allocate ? pmm_alloc(1) : NULL;
            if (next == NULL) {
                return NULL;
            }
            memset(next, 0, PAGE_SIZE);
            *entry = (uint64_t)next | PTE_PRESENT | PTE_WRITE | PTE_USER;
        }
        level = (uint64_t *)(*entry & PTE_ADDRESS);
    }
    return &level[(address >> 12) & 511];
}

static uint64_t no_execute(void)
{
    return cpu_identity.nx ? PTE_NX : 0;
}

bool user_map(struct process *process, uint64_t address, uint64_t physical, uint64_t pages, bool shared)
{
    for (uint64_t i = 0; i < pages; ++i) {
        uint64_t *entry = page_entry(process->root, address + i * PAGE_SIZE, true);
        if (entry == NULL) {
            user_unmap(process, address, i);
            return false;
        }
        *entry = (physical + i * PAGE_SIZE) | PTE_PRESENT | PTE_WRITE | PTE_USER | no_execute()
               | (shared ? PTE_SHARED : 0);
    }
    return true;
}

void user_unmap(struct process *process, uint64_t address, uint64_t pages)
{
    for (uint64_t i = 0; i < pages; ++i) {
        uint64_t *entry = page_entry(process->root, address + i * PAGE_SIZE, false);
        if (entry != NULL) {
            *entry = 0;
            __asm__ volatile("invlpg (%0)" : : "r"(address + i * PAGE_SIZE) : "memory");
        }
    }
}

bool user_range(uint64_t address, uint64_t size, bool write)
{
    struct process *process = current_process();
    if (address < USER_BASE || size > USER_LIMIT - USER_BASE || address + size > USER_LIMIT) {
        return false;
    }
    uint64_t needed = PTE_PRESENT | PTE_USER | (write ? PTE_WRITE : 0);
    for (uint64_t page = ALIGN_DOWN(address, PAGE_SIZE); page < address + size; page += PAGE_SIZE) {
        const uint64_t *entry = page_entry(process->root, page, false);
        if (entry == NULL || (*entry & needed) != needed) {
            return false;
        }
    }
    return true;
}

bool user_string(uint64_t address, char *output, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        if ((i == 0 || ((address + i) & (PAGE_SIZE - 1)) == 0) && !user_range(address + i, 1, false)) {
            return false;
        }
        output[i] = *(const char *)(address + i);
        if (output[i] == '\0') {
            return true;
        }
    }
    return false;
}

static void free_tables(uint64_t table_entry, int level)
{
    uint64_t *entries = (uint64_t *)(table_entry & PTE_ADDRESS);
    for (int i = 0; i < 512; ++i) {
        if ((entries[i] & PTE_PRESENT) == 0) {
            continue;
        }
        if (level > 1) {
            free_tables(entries[i], level - 1);
        } else if ((entries[i] & PTE_SHARED) == 0) {
            pmm_free((void *)(entries[i] & PTE_ADDRESS), 1);
        }
    }
    pmm_free(entries, 1);
}

static void free_address_space(uint64_t root)
{
    if (root == 0) {
        return;
    }
    uint64_t entry = ((uint64_t *)root)[USER_SLOT];
    if ((entry & PTE_PRESENT) != 0) {
        free_tables(entry, 3);
    }
    pmm_free((void *)root, 1);
}

static uint64_t new_address_space(void)
{
    uint64_t *root = pmm_alloc(1);
    if (root != NULL) {
        memcpy(root, (const void *)paging_root(), PAGE_SIZE);
        root[USER_SLOT] = 0;
    }
    return (uint64_t)root;
}

static bool add_page(struct process *process, uint64_t address, uint64_t bits, uint8_t **page)
{
    uint64_t *entry = page_entry(process->root, address, true);
    if (entry == NULL) {
        return false;
    }
    if ((*entry & PTE_PRESENT) == 0) {
        void *memory = pmm_alloc(1);
        if (memory == NULL) {
            return false;
        }
        memset(memory, 0, PAGE_SIZE);
        *entry = (uint64_t)memory;
        ++process->pages;
    }
    *entry |= bits | PTE_PRESENT | PTE_USER;
    *page = (uint8_t *)(*entry & PTE_ADDRESS);
    return true;
}

static int load_image(struct process *process, const char *image, size_t size)
{
    const struct elf_header *header = (const struct elf_header *)image;
    if (size < sizeof(*header) || memcmp(header->ident, "\177ELF\2\1", 6) != 0 || header->type != 2
        || header->machine != 62 || header->program_size != sizeof(struct elf_program)
        || header->program_offset > size
        || header->program_count * sizeof(struct elf_program) > size - header->program_offset) {
        return TT_ENOEXEC;
    }
    const struct elf_program *program = (const struct elf_program *)(image + header->program_offset);
    for (uint16_t i = 0; i < header->program_count; ++i, ++program) {
        if (program->type != 1 || program->memory_size == 0) {
            continue;
        }
        if (program->virtual < USER_BASE || program->memory_size > HEAP_START - USER_BASE
            || program->virtual + program->memory_size > HEAP_START
            || program->file_size > program->memory_size || program->offset > size
            || program->file_size > size - program->offset || (program->flags & 3) == 3) {
            return TT_ENOEXEC;
        }
        uint64_t bits = ((program->flags & 2) != 0 ? PTE_WRITE : 0)
                      | ((program->flags & 1) == 0 ? no_execute() : 0);
        uint64_t end = program->virtual + program->memory_size;
        for (uint64_t a = ALIGN_DOWN(program->virtual, PAGE_SIZE); a < end; a += PAGE_SIZE) {
            uint8_t *page;
            if (process->pages > MAX_IMAGE_PAGES || !add_page(process, a, bits, &page)) {
                return TT_ENOMEM;
            }
            uint64_t from = a > program->virtual ? a : program->virtual;
            uint64_t file_end = program->virtual + program->file_size;
            uint64_t to = a + PAGE_SIZE < file_end ? a + PAGE_SIZE : file_end;
            if (from < to) {
                memcpy(page + (from - a), image + program->offset + (from - program->virtual), to - from);
            }
        }
    }
    process->entry = header->entry;
    return 0;
}

/* Argümanlar yığının en üst sayfasına yerleşir: önce metinler, altında argv dizisi. */
static int build_stack(struct process *process, const char *const *argv)
{
    uint8_t *page = NULL;
    for (int i = USER_STACK_PAGES; i > 0; --i) {
        if (!add_page(process, STACK_TOP - (uint64_t)i * PAGE_SIZE, PTE_WRITE | no_execute(), &page)) {
            return TT_ENOMEM;
        }
    }
    uint64_t pointers[ARGUMENT_MAX + 1], base = STACK_TOP - PAGE_SIZE;
    size_t used = PAGE_SIZE, count = 0;
    for (; argv != NULL && argv[count] != NULL; ++count) {
        size_t length = strlen(argv[count]) + 1;
        if (count == ARGUMENT_MAX || length + 1024 > used) {
            return TT_EINVAL;
        }
        used -= length;
        memcpy(page + used, argv[count], length);
        pointers[count] = base + used;
    }
    pointers[count] = 0;
    used = ALIGN_DOWN(used, 16) - ALIGN_UP((count + 1) * 8, 16);
    memcpy(page + used, pointers, (count + 1) * 8);
    process->argument_count = count;
    process->arguments = base + used;
    process->stack = base + used - 8;
    return 0;
}

static void process_thread(void *argument)
{
    struct process *process = argument;
    enter_user(process->entry, process->stack, process->argument_count, process->arguments);
}

int process_spawn(const struct process_options *o)
{
    size_t size;
    int result = vfs_access_execute(o->path, o->uid);
    if (result != 0) {
        return result;
    }
    char *image = vfs_load(o->path, 0, &size);
    if (image == NULL) {
        return TT_ENOMEM;
    }
    struct process *process = NULL;
    uint64_t flags = spin_lock_irqsave(&process_lock);
    for (size_t i = 0; i < PROCESS_MAX; ++i) {
        if (!table[i].used) {
            process = &table[i];
            memset(process, 0, sizeof(*process));
            process->used = true;
            process->pid = next_pid++;
            break;
        }
    }
    spin_unlock_irqrestore(&process_lock, flags);
    if (process == NULL) {
        kfree(image);
        return TT_ENOMEM;
    }
    const char *name = o->path;
    for (const char *p = o->path; *p != '\0'; ++p) {
        name = *p == '/' ? p + 1 : name;
    }
    strlcpy(process->name, name, sizeof(process->name));
    strlcpy(process->cwd, o->cwd, sizeof(process->cwd));
    process->parent = o->parent != NULL ? o->parent->pid : 0;
    process->detached = o->detached;
    process->uid = o->uid;
    process->login_uid = o->login_uid;
    process->tty = o->tty;
    process->heap_end = HEAP_START;
    process->root = new_address_space();
    result = process->root == 0 ? TT_ENOMEM : load_image(process, image, size);
    kfree(image);
    if (result == 0) {
        result = build_stack(process, o->argv);
    }
    if (result == 0) {
        uint32_t pid = process->pid;
        if (o->output != NULL) {
            vfs_retain(o->output);
            process->files[1] = o->output;
        }
        if (thread_create_process(process->name, process_thread, process, process)) {
            return (int)pid;
        }
        vfs_close(process->files[1]);
        result = TT_ENOMEM;
    }
    free_address_space(process->root);
    process->used = false;
    return result;
}

_Noreturn void process_exit(int code)
{
    struct process *process = current_process();
    gui_process_exit(process);
    for (size_t i = 0; i < PROCESS_FILES; ++i) {
        vfs_close(process->files[i]);
        process->files[i] = NULL;
    }
    uint64_t root = process->root;
    __asm__ volatile("cli");
    this_cpu()->current->process = NULL;
    __asm__ volatile("mov %0, %%cr3" : : "r"(paging_root()) : "memory");
    __asm__ volatile("sti");
    free_address_space(root);

    uint64_t flags = spin_lock_irqsave(&process_lock);
    bool has_parent = false;
    for (size_t i = 0; i < PROCESS_MAX; ++i) {
        struct process *p = &table[i];
        if (p->used && p->parent == process->pid) {
            p->parent = 0;
            p->detached = true;
            p->used = !p->exited;
        }
        has_parent = has_parent || (p->used && !p->exited && p->pid == process->parent);
    }
    process->thread = NULL;
    process->exit_code = code;
    process->exited = true;
    process->used = !process->detached && has_parent;
    sched_wake(table);
    spin_unlock_irqrestore(&process_lock, flags);
    thread_exit();
}

/* Bekleyen terminalin Ctrl+C hedefi, beklenen süreçtir. */
int process_wait(uint32_t pid)
{
    struct process *self = current_process();
    int result = TT_ENOENT;
    if (self->tty != NULL) {
        tty_set_foreground(self->tty, pid);
    }
    uint64_t flags = spin_lock_irqsave(&process_lock);
    for (;;) {
        struct process *child = NULL;
        for (size_t i = 0; i < PROCESS_MAX; ++i) {
            if (table[i].used && table[i].pid == pid && table[i].parent == self->pid) {
                child = &table[i];
            }
        }
        if (child == NULL) {
            break;
        }
        if (child->exited) {
            result = child->exit_code & 0xff;
            child->used = false;
            break;
        }
        if (self->killed) {
            result = TT_EINTR;
            break;
        }
        sched_block_user(table, &process_lock, 0);
    }
    spin_unlock_irqrestore(&process_lock, flags);
    if (self->tty != NULL) {
        tty_set_foreground(self->tty, 0);
    }
    return result;
}

static void kill_locked(struct process *process)
{
    process->killed = true;
    if (process->thread != NULL) {
        sched_interrupt(process->thread);
    }
}

bool process_kill(uint32_t pid)
{
    bool found = false;
    uint64_t flags = spin_lock_irqsave(&process_lock);
    for (size_t i = 0; i < PROCESS_MAX; ++i) {
        if (table[i].used && !table[i].exited && table[i].pid == pid) {
            kill_locked(&table[i]);
            found = true;
        }
    }
    spin_unlock_irqrestore(&process_lock, flags);
    return found;
}

void process_kill_session(uint32_t login_uid)
{
    uint64_t flags = spin_lock_irqsave(&process_lock);
    for (size_t i = 0; i < PROCESS_MAX; ++i) {
        struct process *p = &table[i];
        if (p->used && !p->exited && p->login_uid == login_uid && gui_owns_process(p)) {
            kill_locked(p);
        }
    }
    spin_unlock_irqrestore(&process_lock, flags);
}

void process_kill_tty(const struct tty *tty)
{
    uint64_t flags = spin_lock_irqsave(&process_lock);
    for (size_t i = 0; i < PROCESS_MAX; ++i) {
        if (table[i].used && !table[i].exited && table[i].tty == tty) {
            kill_locked(&table[i]);
        }
    }
    spin_unlock_irqrestore(&process_lock, flags);
}

bool process_tty_in_use(const struct tty *tty)
{
    bool used = false;
    uint64_t flags = spin_lock_irqsave(&process_lock);
    for (size_t i = 0; i < PROCESS_MAX; ++i) {
        used = used || (table[i].used && !table[i].exited && table[i].tty == tty);
    }
    spin_unlock_irqrestore(&process_lock, flags);
    return used;
}

uint32_t process_owner(uint32_t pid, bool *found)
{
    uint32_t uid = 0;
    *found = false;
    uint64_t flags = spin_lock_irqsave(&process_lock);
    for (size_t i = 0; i < PROCESS_MAX; ++i) {
        if (table[i].used && !table[i].exited && table[i].pid == pid) {
            uid = table[i].uid;
            *found = true;
        }
    }
    spin_unlock_irqrestore(&process_lock, flags);
    return uid;
}

size_t process_snapshot(struct tt_process *output, size_t capacity)
{
    size_t count = 0;
    uint64_t flags = spin_lock_irqsave(&process_lock);
    for (size_t i = 0; i < PROCESS_MAX; ++i) {
        const struct process *p = &table[i];
        if (!p->used || p->exited || p->thread == NULL) {
            continue;
        }
        if (count < capacity) {
            output[count] = (struct tt_process){ p->pid, p->uid, p->thread->ticks * 10,
                                                 p->pages * PAGE_SIZE, "" };
            strlcpy(output[count].name, p->name, sizeof(output[count].name));
        }
        ++count;
    }
    spin_unlock_irqrestore(&process_lock, flags);
    return count;
}

void process_check_killed(void)
{
    struct process *process = current_process();
    if (process != NULL && process->killed) {
        __asm__ volatile("sti");
        process_exit(137);
    }
}

_Noreturn void process_fault(const char *reason, uint64_t rip)
{
    struct process *process = current_process();
    char message[128];
    __asm__ volatile("sti");
    kprintf("Process %s (%u) crashed: %s at %#lx\n", process->name, process->pid, reason, rip);
    snprintf(message, sizeof(message), "%s beklenmedik şekilde kapandı", process->name);
    gui_notify(message);
    if (process->tty != NULL) {
        tty_printf(process->tty, "\n%s: çöktü (%s)\n", process->name, reason);
    }
    process_exit(139);
}
