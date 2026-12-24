#include <ttos/cpu.h>
#include <ttos/io.h>
#include <ttos/log.h>
#include <ttos/platform.h>

uint64_t time_lapic_hz;
static uint64_t tsc_khz;
static uint64_t boot_tsc;

enum { CALIBRATION_MS = 50, PM_TIMER_HZ = 3579545, PIT_HZ = 1193182 };

static bool wait_pm_timer(void)
{
    uint16_t port = (uint16_t)acpi_info.pm_timer_port;
    if (port == 0) {
        return false;
    }
    uint32_t target = PM_TIMER_HZ / 1000 * CALIBRATION_MS;
    uint32_t start = in_long(port) & 0xffffff;
    uint32_t last = start;
    uint32_t stuck = 0;
    for (;;) {
        uint32_t now = in_long(port) & 0xffffff;
        if (((now - start) & 0xffffff) >= target) {
            return true;
        }
        stuck = now == last ? stuck + 1 : 0;
        if (stuck > 100000) {
            return false;
        }
        last = now;
    }
}

static bool wait_pit(void)
{
    uint16_t count = PIT_HZ / 1000 * CALIBRATION_MS;
    uint8_t control = in_byte(0x61);
    out_byte(0x61, (control & ~2) & ~1);
    out_byte(0x43, 0xb0);
    out_byte(0x42, (uint8_t)count);
    out_byte(0x42, (uint8_t)(count >> 8));
    out_byte(0x61, (control & ~2) | 1);
    for (uint32_t i = 0; i < 10000000; ++i) {
        if ((in_byte(0x61) & 0x20) != 0) {
            out_byte(0x61, control);
            return true;
        }
    }
    out_byte(0x61, control);
    return false;
}

static bool calibrate(bool (*wait)(void))
{
    apic_timer_set(0xffffffff);
    uint64_t start = read_tsc();
    bool success = wait();
    uint64_t elapsed = read_tsc() - start;
    uint32_t remaining = apic_timer_read();
    apic_timer_set(0);
    if (!success || elapsed < 1000) {
        return false;
    }
    tsc_khz = elapsed / CALIBRATION_MS;
    time_lapic_hz = (uint64_t)(0xffffffff - remaining) * 1000 / CALIBRATION_MS;
    return time_lapic_hz > TIMER_HZ;
}

void time_init(void)
{
    const char *source = "ACPI PM timer";
    if (!calibrate(wait_pm_timer)) {
        source = "PIT";
        if (!calibrate(wait_pit)) {
            panic("no usable timer for calibration");
        }
    }
    kprintf("Time: TSC %lu MHz, calibrated with %s\n", tsc_khz / 1000, source);
}

uint64_t time_ns(void)
{
    if (tsc_khz == 0) {
        return 0;
    }
    if (boot_tsc == 0) {
        boot_tsc = read_tsc();
    }
    uint64_t now = read_tsc();
    uint64_t delta = now > boot_tsc ? now - boot_tsc : 0;
    return delta / tsc_khz * 1000000 + delta % tsc_khz * 1000000 / tsc_khz;
}

uint64_t time_tsc_khz(void)
{
    return tsc_khz;
}

void time_delay_us(uint64_t microseconds)
{
    if (tsc_khz == 0) {
        return;
    }
    uint64_t end = read_tsc() + microseconds * tsc_khz / 1000;
    while (read_tsc() < end) {
        __builtin_ia32_pause();
    }
}

static uint8_t cmos_read(uint8_t reg)
{
    out_byte(0x70, 0x80 | reg);
    return in_byte(0x71);
}

static void rtc_sample(uint8_t values[6])
{
    static const uint8_t registers[6] = { 0, 2, 4, 7, 8, 9 };
    for (int i = 0; i < 100000 && (cmos_read(0x0a) & 0x80) != 0; ++i) {
        __builtin_ia32_pause();
    }
    for (int i = 0; i < 6; ++i) {
        values[i] = cmos_read(registers[i]);
    }
}

void rtc_read(struct rtc_time *time)
{
    uint8_t v[6], previous[6];
    rtc_sample(v);
    for (int attempt = 0; attempt < 5; ++attempt) {
        bool same = true;
        for (int i = 0; i < 6; ++i) {
            previous[i] = v[i];
        }
        rtc_sample(v);
        for (int i = 0; i < 6; ++i) {
            same = same && previous[i] == v[i];
        }
        if (same) {
            break;
        }
    }
    uint8_t format = cmos_read(0x0b);
    bool afternoon = (v[2] & 0x80) != 0;
    v[2] &= 0x7f;
    if ((format & 4) == 0) {
        for (int i = 0; i < 6; ++i) {
            v[i] = (uint8_t)((v[i] >> 4) * 10 + (v[i] & 15));
        }
    }
    if ((format & 2) == 0) {
        v[2] = (uint8_t)(v[2] % 12 + (afternoon ? 12 : 0));
    }
    *time = (struct rtc_time){ 2000U + v[5], v[4], v[3], v[2], v[1], v[0] };
}
