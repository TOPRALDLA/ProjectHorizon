#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/platform.h>
#include <ttos/sched.h>
#include <ttos/shell.h>
#include <ttos/tty.h>

enum {
    PRIME_LIMIT = 4000000, PRIME_COUNT = 283146, PRIME_CHUNK = 4096,
    COUNTER_THREADS = 32, COUNTER_ROUNDS = 20000, HEAP_BLOCKS = 64,
};

struct prime_job {
    uint32_t next;
    uint32_t found;
    struct wait_group group;
};

static uint32_t count_primes(uint32_t from, uint32_t to)
{
    uint32_t count = 0;
    for (uint32_t n = from < 2 ? 2 : from; n < to; ++n) {
        bool prime = n == 2 || (n & 1) != 0;
        for (uint32_t d = 3; prime && d * d <= n; d += 2) {
            prime = n % d != 0;
        }
        count += prime ? 1 : 0;
    }
    return count;
}

static void prime_worker(void *argument)
{
    struct prime_job *job = argument;
    for (;;) {
        uint32_t from = __atomic_fetch_add(&job->next, PRIME_CHUNK, __ATOMIC_RELAXED);
        if (from >= PRIME_LIMIT) {
            break;
        }
        uint32_t to = from + PRIME_CHUNK < PRIME_LIMIT ? from + PRIME_CHUNK : PRIME_LIMIT;
        __atomic_fetch_add(&job->found, count_primes(from, to), __ATOMIC_RELAXED);
    }
    wait_group_done(&job->group);
}

static uint64_t run_primes(uint32_t workers, uint32_t *found)
{
    struct prime_job job = { 0 };
    wait_group_init(&job.group, workers);
    uint64_t start = time_ns();
    for (uint32_t i = 0; i < workers; ++i) {
        if (thread_create("bench", prime_worker, &job) == NULL) {
            wait_group_done(&job.group);
        }
    }
    wait_group_wait(&job.group);
    *found = job.found;
    return (time_ns() - start) / 1000 + 1;
}

void bench_run(struct tty *tty)
{
    uint32_t single, parallel;
    tty_printf(tty, "Counting primes below %u...\n", PRIME_LIMIT);
    /* İlk tur işlemciyi hızlandırır; ölçüme katılırsa kazanç olduğundan büyük çıkar. */
    run_primes(1, &single);
    uint64_t one = run_primes(1, &single);
    tty_printf(tty, "  1 thread : %lu ms\n", one / 1000);
    uint64_t many = run_primes(cpu_online_count, &parallel);
    uint64_t ratio = one * 100 / many;
    tty_printf(tty, "  %u threads: %lu ms\n", cpu_online_count, many / 1000);
    tty_printf(tty, "Speedup: %lu.%02lux on %u CPUs, %u primes: %s\n", ratio / 100, ratio % 100,
               cpu_online_count, parallel,
               single == PRIME_COUNT && parallel == PRIME_COUNT ? "correct" : "WRONG");
}

struct counter_job {
    spinlock_t lock;
    uint64_t value;
    uint32_t cpus_seen[MAX_CPUS / 32];
    struct wait_group group;
};

static void counter_worker(void *argument)
{
    struct counter_job *job = argument;
    for (int i = 0; i < COUNTER_ROUNDS; ++i) {
        uint64_t flags = spin_lock_irqsave(&job->lock);
        ++job->value;
        uint32_t cpu = this_cpu()->index;
        job->cpus_seen[cpu / 32] |= 1U << (cpu % 32);
        spin_unlock_irqrestore(&job->lock, flags);
        if (i % 1000 == 0) {
            thread_yield();
        }
    }
    wait_group_done(&job->group);
}

static bool test_spinlock(void)
{
    struct counter_job *job = kzalloc(sizeof(*job));
    if (job == NULL) {
        return false;
    }
    wait_group_init(&job->group, COUNTER_THREADS);
    uint32_t created = 0;
    for (int i = 0; i < COUNTER_THREADS; ++i) {
        if (thread_create("counter", counter_worker, job) != NULL) {
            ++created;
        } else {
            wait_group_done(&job->group);
        }
    }
    wait_group_wait(&job->group);
    bool passed = created == COUNTER_THREADS
               && job->value == (uint64_t)COUNTER_THREADS * COUNTER_ROUNDS;
    uint32_t seen = 0;
    for (size_t i = 0; i < ARRAY_SIZE(job->cpus_seen); ++i) {
        for (uint32_t bits = job->cpus_seen[i]; bits != 0; bits &= bits - 1) {
            ++seen;
        }
    }
    passed = passed && (cpu_online_count == 1 || seen > 1);
    kfree(job);
    return passed;
}

static bool test_pages(void)
{
    struct memory_stats before, after;
    memory_get_stats(&before);
    uint64_t *a = pmm_alloc(1), *b = pmm_alloc(8);
    if (a == NULL || b == NULL || a == b) {
        return false;
    }
    memset(a, 0x5a, PAGE_SIZE);
    memset(b, 0xa5, 8 * PAGE_SIZE);
    bool passed = a[511] == 0x5a5a5a5a5a5a5a5aUL && b[4095] == 0xa5a5a5a5a5a5a5a5UL;
    pmm_free(a, 1);
    pmm_free(b, 8);
    memory_get_stats(&after);
    return passed && before.free_pages == after.free_pages
        && pmm_alloc(before.total_pages + 1) == NULL;
}

static bool test_heap(void)
{
    uint8_t *blocks[HEAP_BLOCKS];
    uint64_t before = heap_bytes_used();
    bool passed = true;
    for (size_t i = 0; i < HEAP_BLOCKS; ++i) {
        size_t size = 1 + i * 137 % 5000;
        blocks[i] = kmalloc(size);
        if (blocks[i] == NULL) {
            return false;
        }
        memset(blocks[i], (int)i, size);
    }
    for (size_t step = 0; step < 2; ++step) {
        for (size_t i = step; i < HEAP_BLOCKS; i += 2) {
            size_t size = 1 + i * 137 % 5000;
            passed = passed && blocks[i][0] == i && blocks[i][size - 1] == i;
            kfree(blocks[i]);
        }
    }
    return passed && heap_bytes_used() == before;
}

static bool test_breakpoint(void)
{
    uint64_t before = breakpoint_count;
    __asm__ volatile("int3");
    return breakpoint_count == before + 1;
}

static bool test_ticks(void)
{
    uint64_t before = kernel_ticks(), start = time_ns();
    thread_sleep_ms(500);
    uint64_t ticks = kernel_ticks() - before, elapsed = (time_ns() - start) / 1000000;
    uint64_t expected = elapsed * pit_frequency() / 1000;
    return elapsed >= 500 && elapsed < 700 && ticks + 5 >= expected && ticks <= expected + 5;
}

static bool test_descriptors(void)
{
    uint64_t flags = irq_save();
    bool passed = gdt_validate() && idt_validate();
    irq_restore(flags);
    return passed;
}

void selftest_run(struct tty *tty)
{
    static const struct {
        const char *name;
        bool (*run)(void);
    } tests[] = {
        { "GDT and IDT", test_descriptors },
        { "breakpoint exception", test_breakpoint },
        { "timer ticks and sleep", test_ticks },
        { "page allocator", test_pages },
        { "kernel heap", test_heap },
        { "SMP spinlock and threads", test_spinlock },
    };
    unsigned int failed = 0;
    for (size_t i = 0; i < ARRAY_SIZE(tests); ++i) {
        bool passed = tests[i].run();
        failed += passed ? 0 : 1;
        tty_printf(tty, "  %-26s %s\033[0m\n", tests[i].name,
                   passed ? "\033[32mPASS" : "\033[31mFAIL");
    }
    tty_printf(tty, "Self-test: %zu run, %u failed\n", ARRAY_SIZE(tests), failed);
}
