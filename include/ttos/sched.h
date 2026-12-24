#ifndef TTOS_SCHED_H
#define TTOS_SCHED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <ttos/cpu.h>
#include <ttos/spinlock.h>

enum thread_state { THREAD_READY, THREAD_RUNNING, THREAD_BLOCKED, THREAD_SLEEPING, THREAD_ZOMBIE };

struct process;

typedef void (*thread_function)(void *argument);

struct thread {
    uint64_t rsp;
    uint32_t id;
    enum thread_state state;
    char name[24];
    uint32_t cpu;
    uint64_t ticks;
    uint64_t wake_time;
    void *channel;
    void *stack;
    thread_function function;
    void *argument;
    struct process *process;
    bool interruptible, priority;
    struct thread *run_next;
    struct thread *all_next;
};

struct thread_info {
    uint32_t id, cpu;
    enum thread_state state;
    uint64_t ticks;
    char name[24];
};

struct wait_group {
    spinlock_t lock;
    uint32_t count;
};

void sched_init_cpu(struct cpu *cpu);
_Noreturn void sched_idle(void);
struct thread *thread_create(const char *name, thread_function function, void *argument);
_Noreturn void thread_exit(void);
void thread_yield(void);
void thread_sleep_ms(uint64_t milliseconds);
void sched_block(void *channel, spinlock_t *lock);
/* Süreç sonlandırılırsa uyanır; çağıran killed bayrağını denetlemelidir. 0 = süresiz. */
void sched_block_user(void *channel, spinlock_t *lock, uint64_t milliseconds);
void sched_block_timeout(void *channel, spinlock_t *lock, uint64_t milliseconds);
void thread_sleep_user(uint64_t milliseconds);
void thread_set_priority(void);
void sched_interrupt(struct thread *thread);
struct thread *thread_create_process(const char *name, thread_function function, void *argument,
                                     struct process *process);
void sched_wake(void *channel);
void sched_tick(void);
void sched_reschedule_interrupt(void);
size_t sched_snapshot(struct thread_info *output, size_t capacity);

void wait_group_init(struct wait_group *group, uint32_t count);
void wait_group_done(struct wait_group *group);
void wait_group_wait(struct wait_group *group);

#endif
