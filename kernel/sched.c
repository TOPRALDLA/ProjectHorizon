#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/platform.h>
#include <ttos/process.h>
#include <ttos/sched.h>

/*
 * Tüm işlemcilerin paylaştığı tek kuyruklu round-robin zamanlayıcı.
 * sched_lock, context_switch boyunca tutulur ve geçilen thread tarafından
 * bırakılır; böylece bir thread'in yığını iki işlemcide birden kullanılamaz.
 */

enum { STACK_PAGES = 8 };
#define STACK_CANARY 0x54544f535f53544bUL

void context_switch(uint64_t *old_rsp, uint64_t new_rsp);

static spinlock_t sched_lock = SPINLOCK_INIT;
static struct thread *run_head, *run_tail, *all_threads;
static uint32_t next_id = 1;

static void enqueue(struct thread *thread)
{
    thread->state = THREAD_READY;
    thread->run_next = NULL;
    if (thread->priority) {
        thread->run_next = run_head;
        run_head = thread;
        run_tail = run_tail == NULL ? thread : run_tail;
        return;
    }
    if (run_tail != NULL) {
        run_tail->run_next = thread;
    } else {
        run_head = thread;
    }
    run_tail = thread;
}

static struct thread *dequeue(void)
{
    struct thread *thread = run_head;
    if (thread != NULL) {
        run_head = thread->run_next;
        if (run_head == NULL) {
            run_tail = NULL;
        }
    }
    return thread;
}

static void kick_idle_cpu(void)
{
    /* Art arda uyanan işler aynı boş işlemciye yığılmasın diye sıra döner. */
    static uint32_t position;
    struct cpu *self = this_cpu();
    for (uint32_t i = 0; i < cpu_count; ++i) {
        position = position + 1 < cpu_count ? position + 1 : 0;
        struct cpu *cpu = &cpus[position];
        if (cpu != self && __atomic_load_n(&cpu->online, __ATOMIC_ACQUIRE)
            && cpu->current == cpu->idle) {
            apic_send_ipi(cpu->apic_id, 0x4000 | VECTOR_RESCHEDULE);
            return;
        }
    }
}

static void make_ready(struct thread *thread)
{
    enqueue(thread);
    if (this_cpu()->current != this_cpu()->idle) {
        kick_idle_cpu();
    }
}

/* sched_lock tutulurken ve kesmeler kapalıyken çağrılır. */
static void reschedule(void)
{
    struct cpu *cpu = this_cpu();
    struct thread *previous = cpu->current;
    if (previous->stack != NULL && *(uint64_t *)previous->stack != STACK_CANARY) {
        panic("stack overflow in thread %s", previous->name);
    }
    if (previous->state == THREAD_RUNNING && previous != cpu->idle) {
        enqueue(previous);
    }
    struct thread *next = dequeue();
    if (next == NULL) {
        next = cpu->idle;
    }
    next->state = THREAD_RUNNING;
    next->cpu = cpu->index;
    cpu->current = next;
    if (next != previous) {
        ++cpu->switches;
        if (next->stack != NULL) {
            cpu->tss.rsp[0] = (uint64_t)next->stack + STACK_PAGES * PAGE_SIZE;
        }
        uint64_t root = next->process != NULL ? next->process->root : paging_root(), active;
        __asm__ volatile("mov %%cr3, %0" : "=r"(active));
        if (active != root) {
            __asm__ volatile("mov %0, %%cr3" : : "r"(root) : "memory");
        }
        context_switch(&previous->rsp, next->rsp);
    }
}

void sched_init_cpu(struct cpu *cpu)
{
    struct thread *idle = kzalloc(sizeof(*idle));
    if (idle == NULL) {
        panic("no memory for the idle thread");
    }
    snprintf(idle->name, sizeof(idle->name), "idle/%u", cpu->index);
    idle->state = THREAD_RUNNING;
    idle->cpu = cpu->index;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    idle->all_next = all_threads;
    all_threads = idle;
    cpu->idle = idle;
    cpu->current = idle;
    spin_unlock_irqrestore(&sched_lock, flags);
}

_Noreturn void sched_idle(void)
{
    for (;;) {
        __asm__ volatile("cli");
        if (__atomic_load_n(&run_head, __ATOMIC_ACQUIRE) != NULL) {
            spin_lock(&sched_lock);
            reschedule();
            spin_unlock(&sched_lock);
        }
        /* sti'den sonraki komut kesilmez; arada gelen kesme hlt'yi uyandırır. */
        __asm__ volatile("sti; hlt");
    }
}

static void thread_start(void)
{
    spin_unlock(&sched_lock);
    __asm__ volatile("sti");
    struct thread *self = this_cpu()->current;
    self->function(self->argument);
    thread_exit();
}

static struct thread *collect_zombies(void)
{
    struct thread *zombies = NULL;
    for (struct thread **link = &all_threads; *link != NULL;) {
        struct thread *thread = *link;
        if (thread->state == THREAD_ZOMBIE) {
            *link = thread->all_next;
            thread->all_next = zombies;
            zombies = thread;
        } else {
            link = &thread->all_next;
        }
    }
    return zombies;
}

struct thread *thread_create(const char *name, thread_function function, void *argument)
{
    return thread_create_process(name, function, argument, NULL);
}

struct thread *thread_create_process(const char *name, thread_function function, void *argument,
                                     struct process *process)
{
    struct thread *thread = kzalloc(sizeof(*thread));
    uint64_t *stack = pmm_alloc(STACK_PAGES);
    if (thread == NULL || stack == NULL) {
        kfree(thread);
        pmm_free(stack, STACK_PAGES);
        return NULL;
    }
    stack[0] = STACK_CANARY;
    uint64_t *top = stack + STACK_PAGES * PAGE_SIZE / sizeof(uint64_t);
    top[-1] = 0;
    top[-2] = (uint64_t)thread_start;
    memset(top - 8, 0, 6 * sizeof(uint64_t));
    thread->rsp = (uint64_t)(top - 8);
    thread->stack = stack;
    thread->function = function;
    thread->argument = argument;
    thread->process = process;
    if (process != NULL) {
        process->thread = thread;
    }
    strlcpy(thread->name, name, sizeof(thread->name));

    uint64_t flags = spin_lock_irqsave(&sched_lock);
    struct thread *zombies = collect_zombies();
    thread->id = next_id++;
    thread->all_next = all_threads;
    all_threads = thread;
    make_ready(thread);
    spin_unlock_irqrestore(&sched_lock, flags);

    while (zombies != NULL) {
        struct thread *next = zombies->all_next;
        pmm_free(zombies->stack, STACK_PAGES);
        kfree(zombies);
        zombies = next;
    }
    return thread;
}

_Noreturn void thread_exit(void)
{
    __asm__ volatile("cli");
    spin_lock(&sched_lock);
    this_cpu()->current->state = THREAD_ZOMBIE;
    reschedule();
    __builtin_unreachable();
}

void thread_yield(void)
{
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    reschedule();
    spin_unlock_irqrestore(&sched_lock, flags);
}

void thread_sleep_ms(uint64_t milliseconds)
{
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    struct thread *self = this_cpu()->current;
    self->wake_time = time_ns() + milliseconds * 1000000;
    self->state = THREAD_SLEEPING;
    reschedule();
    spin_unlock_irqrestore(&sched_lock, flags);
}

/* lock tutularak ve kesmeler kapalı çağrılır; dönüşte lock yine tutulur. */
static void block(void *channel, spinlock_t *lock, uint64_t milliseconds, bool interruptible)
{
    spin_lock(&sched_lock);
    spin_unlock(lock);
    struct thread *self = this_cpu()->current;
    if (!interruptible || self->process == NULL || !self->process->killed) {
        self->channel = channel;
        self->wake_time = milliseconds != 0 ? time_ns() + milliseconds * 1000000 : 0;
        self->interruptible = interruptible;
        self->state = THREAD_BLOCKED;
        reschedule();
    }
    spin_unlock(&sched_lock);
    spin_lock(lock);
}

void sched_block(void *channel, spinlock_t *lock)
{
    block(channel, lock, 0, false);
}

void sched_block_user(void *channel, spinlock_t *lock, uint64_t milliseconds)
{
    block(channel, lock, milliseconds, true);
}

void sched_block_timeout(void *channel, spinlock_t *lock, uint64_t milliseconds)
{
    block(channel, lock, milliseconds, false);
}

void thread_sleep_user(uint64_t milliseconds)
{
    spinlock_t lock = SPINLOCK_INIT;
    uint64_t flags = spin_lock_irqsave(&lock);
    if (milliseconds != 0) {
        block(&lock, &lock, milliseconds, true);
    }
    spin_unlock_irqrestore(&lock, flags);
}

void thread_set_priority(void)
{
    uint64_t flags = irq_save();
    this_cpu()->current->priority = true;
    irq_restore(flags);
}

void sched_interrupt(struct thread *thread)
{
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    if (thread->state == THREAD_BLOCKED && thread->interruptible) {
        thread->channel = NULL;
        make_ready(thread);
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}

void sched_wake(void *channel)
{
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    for (struct thread *thread = all_threads; thread != NULL; thread = thread->all_next) {
        if (thread->state == THREAD_BLOCKED && thread->channel == channel) {
            thread->channel = NULL;
            make_ready(thread);
        }
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}

void sched_tick(void)
{
    struct cpu *cpu = this_cpu();
    if (cpu->current == NULL) {
        return;
    }
    ++cpu->ticks;
    ++cpu->current->ticks;
    if (cpu->current == cpu->idle) {
        ++cpu->idle_ticks;
    }
    spin_lock(&sched_lock);
    if (cpu->index == 0) {
        uint64_t now = time_ns();
        for (struct thread *thread = all_threads; thread != NULL; thread = thread->all_next) {
            bool timed = thread->state == THREAD_SLEEPING
                      || (thread->state == THREAD_BLOCKED && thread->wake_time != 0);
            if (timed && thread->wake_time <= now) {
                thread->channel = NULL;
                make_ready(thread);
            }
        }
    }
    if (run_head != NULL) {
        reschedule();
    }
    spin_unlock(&sched_lock);
}

void sched_reschedule_interrupt(void)
{
    struct cpu *cpu = this_cpu();
    if (cpu->current == NULL || cpu->current != cpu->idle) {
        return;
    }
    spin_lock(&sched_lock);
    if (run_head != NULL) {
        reschedule();
    }
    spin_unlock(&sched_lock);
}

size_t sched_snapshot(struct thread_info *output, size_t capacity)
{
    size_t count = 0;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    for (struct thread *t = all_threads; t != NULL; t = t->all_next) {
        if (t->state == THREAD_ZOMBIE) {
            continue;
        }
        if (count < capacity) {
            output[count].id = t->id;
            output[count].cpu = t->cpu;
            output[count].state = t->state;
            output[count].ticks = t->ticks;
            strlcpy(output[count].name, t->name, sizeof(output[count].name));
        }
        ++count;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return count;
}

void wait_group_init(struct wait_group *group, uint32_t count)
{
    group->lock = (spinlock_t)SPINLOCK_INIT;
    group->count = count;
}

void wait_group_done(struct wait_group *group)
{
    uint64_t flags = spin_lock_irqsave(&group->lock);
    if (--group->count == 0) {
        sched_wake(group);
    }
    spin_unlock_irqrestore(&group->lock, flags);
}

void wait_group_wait(struct wait_group *group)
{
    uint64_t flags = spin_lock_irqsave(&group->lock);
    while (group->count != 0) {
        sched_block(group, &group->lock);
    }
    spin_unlock_irqrestore(&group->lock, flags);
}
