#ifndef TTOS_MUTEX_H
#define TTOS_MUTEX_H

#include <ttos/sched.h>

struct mutex {
    spinlock_t lock;
    bool held;
};

static inline void mutex_lock(struct mutex *mutex)
{
    uint64_t flags = spin_lock_irqsave(&mutex->lock);
    while (mutex->held) {
        sched_block(mutex, &mutex->lock);
    }
    mutex->held = true;
    spin_unlock_irqrestore(&mutex->lock, flags);
}

static inline void mutex_unlock(struct mutex *mutex)
{
    uint64_t flags = spin_lock_irqsave(&mutex->lock);
    mutex->held = false;
    sched_wake(mutex);
    spin_unlock_irqrestore(&mutex->lock, flags);
}

#endif
