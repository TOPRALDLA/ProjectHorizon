#ifndef TTOS_SPINLOCK_H
#define TTOS_SPINLOCK_H

#include <stdint.h>

/*
 * Sıralı (ticket) kilit bilerek kullanılmaz: sanal makinede sırası gelen
 * işlemci o an çalıştırılmıyorsa diğer bütün işlemciler onu bekler.
 */
typedef struct {
    uint32_t locked;
} spinlock_t;

#define SPINLOCK_INIT { 0 }

static inline uint64_t irq_save(void)
{
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void irq_restore(uint64_t flags)
{
    if ((flags & 0x200) != 0) {
        __asm__ volatile("sti" : : : "memory");
    }
}

static inline void spin_lock(spinlock_t *lock)
{
    while (__atomic_exchange_n(&lock->locked, 1, __ATOMIC_ACQUIRE) != 0) {
        while (__atomic_load_n(&lock->locked, __ATOMIC_RELAXED) != 0) {
            __builtin_ia32_pause();
        }
    }
}

static inline void spin_unlock(spinlock_t *lock)
{
    __atomic_store_n(&lock->locked, 0, __ATOMIC_RELEASE);
}

static inline uint64_t spin_lock_irqsave(spinlock_t *lock)
{
    uint64_t flags = irq_save();
    spin_lock(lock);
    return flags;
}

static inline void spin_unlock_irqrestore(spinlock_t *lock, uint64_t flags)
{
    spin_unlock(lock);
    irq_restore(flags);
}

#endif
