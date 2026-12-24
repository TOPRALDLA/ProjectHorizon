#include <ttos/cpu.h>
#include <ttos/lib.h>

enum { MSR_PAT = 0x277, MSR_EFER = 0xc0000080 };

struct cpu cpus[MAX_CPUS];
uint32_t cpu_count = 1;
uint32_t cpu_online_count = 1;
struct cpu_identity cpu_identity;

void cpu_identify(void)
{
    uint32_t r[4];
    cpuid(0, 0, r);
    uint32_t max_leaf = r[0];
    memcpy(cpu_identity.vendor, &r[1], 4);
    memcpy(cpu_identity.vendor + 4, &r[3], 4);
    memcpy(cpu_identity.vendor + 8, &r[2], 4);

    cpuid(1, 0, r);
    uint32_t family = (r[0] >> 8) & 15;
    cpu_identity.stepping = r[0] & 15;
    cpu_identity.model = (r[0] >> 4) & 15;
    if (family == 6 || family == 15) {
        cpu_identity.model |= ((r[0] >> 16) & 15) << 4;
    }
    if (family == 15) {
        family += (r[0] >> 20) & 255;
    }
    cpu_identity.family = family;
    if ((r[2] & (1U << 31)) != 0) {
        cpuid(0x40000000, 0, r);
        memcpy(cpu_identity.hypervisor, &r[1], 12);
    }

    cpu_identity.threads_per_core = 1;
    if (max_leaf >= 0xb) {
        cpuid(0xb, 0, r);
        if ((r[1] & 0xffff) != 0) {
            cpu_identity.threads_per_core = r[1] & 0xffff;
        }
    }

    cpuid(0x80000000, 0, r);
    uint32_t max_extended = r[0];
    cpuid(0x80000001, 0, r);
    cpu_identity.nx = (r[3] & (1U << 20)) != 0;
    if (max_extended >= 0x80000004) {
        char brand[49] = { 0 };
        for (uint32_t i = 0; i < 3; ++i) {
            cpuid(0x80000002 + i, 0, r);
            memcpy(brand + i * 16, r, 16);
        }
        size_t out = 0;
        for (size_t i = 0; brand[i] != '\0'; ++i) {
            if (brand[i] == ' ' && (out == 0 || cpu_identity.brand[out - 1] == ' ')) {
                continue;
            }
            cpu_identity.brand[out++] = brand[i];
        }
        while (out > 0 && cpu_identity.brand[out - 1] == ' ') {
            cpu_identity.brand[--out] = '\0';
        }
    }
    if (cpu_identity.brand[0] == '\0') {
        strlcpy(cpu_identity.brand, cpu_identity.vendor, sizeof(cpu_identity.brand));
    }
}

void cpu_enable_features(void)
{
    /* PAT 1. girdisi (PWT) write-combining olur; diğerleri varsayılanda kalır. */
    write_msr(MSR_PAT, 0x0007040600070106UL);
    if (cpu_identity.nx) {
        write_msr(MSR_EFER, read_msr(MSR_EFER) | (1UL << 11));
    }
    uint64_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    /* FPU/SSE durumu saklanmadığından kullanıcı programlarına kapalıdır (CR0.EM). */
    cr0 = (cr0 | (1UL << 16) | (1UL << 2)) & ~(1UL << 1);
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0));

    uint32_t r[4];
    uint64_t cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 &= ~((1UL << 9) | (1UL << 10) | (1UL << 16) | (1UL << 18) | (1UL << 21));
    cpuid(0, 0, r);
    if (r[0] >= 7) {
        cpuid(7, 0, r);
        /* SMEP: çekirdek, kullanıcı sayfasındaki kodu çalıştıramaz. */
        cr4 |= (r[1] & (1U << 7)) != 0 ? 1UL << 20 : 0;
    }
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4));
}
