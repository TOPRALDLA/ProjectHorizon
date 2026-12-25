#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/memory.h>
#include <ttos/platform.h>
#include <ttos/sched.h>
#include <ttos/shell.h>
#include <ttos/storage.h>
#include <ttos/tty.h>
#include <ttos/usb.h>
#include <ttos/version.h>

/* Userspace gelene kadar çekirdek içinde çalışan komut satırı. */

enum { LINE_SIZE = 128, HISTORY_SIZE = 16, MAX_ARGUMENTS = 16 };

struct shell {
    struct tty *tty;
    uint16_t line[LINE_SIZE], history[HISTORY_SIZE][LINE_SIZE];
    size_t length, cursor, history_length[HISTORY_SIZE], history_count;
};

struct command {
    const char *name, *help;
    void (*run)(struct shell *shell, int count, char **arguments);
};

static const struct command commands[];
static const size_t command_count;

static void command_help(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    for (size_t i = 0; i < command_count; ++i) {
        tty_printf(shell->tty, "  \033[1;36m%-10s\033[0m %s\n", commands[i].name, commands[i].help);
    }
    if (tty_get(0) != NULL) {
        tty_printf(shell->tty, "\nAlt+F1..F%u: switch tty   Shift+PgUp/PgDn: scroll   Tab: complete\n",
                   TTY_COUNT);
    }
}

static void command_hfetch(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    hfetch(shell->tty);
}

static void command_credits(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    credits(shell->tty);
}

static void command_clear(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    tty_printf(shell->tty, "\033[2J\033[H");
}

static void command_echo(struct shell *shell, int count, char **arguments)
{
    for (int i = 1; i < count; ++i) {
        tty_printf(shell->tty, "%s%s", i > 1 ? " " : "", arguments[i]);
    }
    tty_printf(shell->tty, "\n");
}

static void command_uname(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    tty_printf(shell->tty, "%s %s x86_64 (%s)\n", TTOS_KERNEL_NAME, TTOS_VERSION, TTOS_CODENAME);
}

static void command_cpus(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    tty_printf(shell->tty, "%s, %u thread(s) per core\n", cpu_identity.brand,
               cpu_identity.threads_per_core);
    tty_printf(shell->tty, "\033[1m%4s %6s %-8s %6s %10s\033[0m\n",
               "CPU", "APIC", "STATE", "BUSY", "SWITCHES");
    for (uint32_t i = 0; i < cpu_count; ++i) {
        const struct cpu *cpu = &cpus[i];
        uint64_t busy = cpu->ticks != 0 ? (cpu->ticks - cpu->idle_ticks) * 100 / cpu->ticks : 0;
        tty_printf(shell->tty, "%4u %6u %-8s %5lu%% %10lu\n", i, cpu->apic_id,
                   cpu->online ? "online" : "offline", busy, cpu->switches);
    }
}

static void command_free(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    struct memory_stats stats;
    memory_get_stats(&stats);
    tty_printf(shell->tty, "Total %lu KiB, used %lu KiB, free %lu KiB, heap %lu KiB\n",
               stats.total_pages * 4, (stats.total_pages - stats.free_pages) * 4,
               stats.free_pages * 4, stats.heap_bytes / 1024);
}

static void command_ps(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    static const char *const states[] = { "ready", "running", "blocked", "sleeping", "zombie" };
    size_t capacity = sched_snapshot(NULL, 0) + 16;
    struct thread_info *threads = kmalloc(capacity * sizeof(*threads));
    if (threads == NULL) {
        tty_printf(shell->tty, "ps: out of memory\n");
        return;
    }
    size_t total = sched_snapshot(threads, capacity);
    total = total < capacity ? total : capacity;
    tty_printf(shell->tty, "\033[1m%5s %4s %-9s %8s  %s\033[0m\n", "ID", "CPU", "STATE", "TIME", "NAME");
    for (size_t i = total; i-- > 0;) {
        uint64_t centiseconds = threads[i].ticks * 100 / TIMER_HZ;
        tty_printf(shell->tty, "%5u %4u %-9s %5lu.%02lu  %s\n", threads[i].id, threads[i].cpu,
                   states[threads[i].state], centiseconds / 100, centiseconds % 100, threads[i].name);
    }
    kfree(threads);
}

static void command_uptime(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    uint64_t seconds = time_ns() / 1000000000;
    tty_printf(shell->tty, "up %02lu:%02lu:%02lu, %lu kernel ticks, IRQs via %s\n", seconds / 3600,
               seconds / 60 % 60, seconds % 60, kernel_ticks(), irq_controller_name());
}

static void command_date(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    struct rtc_time t;
    rtc_read(&t);
    tty_printf(shell->tty, "%04u-%02u-%02u %02u:%02u:%02u (hardware clock)\n",
               t.year, t.month, t.day, t.hour, t.minute, t.second);
}

static void print_pci(const struct pci_device *d, void *context)
{
    tty_printf(context, "%02x:%02x.%x %-22s %s [%04x:%04x]\n", d->bus, d->slot, d->function,
               pci_class_name(d->class_code, d->subclass), pci_vendor_name(d->vendor),
               d->vendor, d->device);
}

static void command_lspci(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    pci_enumerate(print_pci, shell->tty);
}

static void command_dmesg(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    log_dump(shell->tty);
}

static void command_keymap(struct shell *shell, int count, char **arguments)
{
    if (count > 1 && !keyboard_set_layout(arguments[1])) {
        tty_printf(shell->tty, "keymap: unknown layout '%s' (tr, us)\n", arguments[1]);
        return;
    }
    tty_printf(shell->tty, "keymap: %s\n", keyboard_layout());
}

static void command_sleep(struct shell *shell, int count, char **arguments)
{
    uint64_t seconds;
    if (count != 2 || !parse_u64(arguments[1], &seconds) || seconds > 86400) {
        tty_printf(shell->tty, "usage: sleep SECONDS\n");
        return;
    }
    thread_sleep_ms(seconds * 1000);
}

static void command_bench(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    bench_run(shell->tty);
}

static void command_selftest(struct shell *shell, int count, char **arguments)
{
    (void)count;
    (void)arguments;
    selftest_run(shell->tty);
}

static void command_crash(struct shell *shell, int count, char **arguments)
{
    if (count == 2 && strcmp(arguments[1], "null") == 0) {
        volatile uint64_t *pointer = NULL;
        __asm__ volatile("" : "+r"(pointer));
        *pointer = 1;
    } else if (count == 2 && strcmp(arguments[1], "opcode") == 0) {
        __asm__ volatile("ud2");
    } else if (count == 2 && strcmp(arguments[1], "panic") == 0) {
        panic("requested from the shell");
    } else {
        tty_printf(shell->tty, "usage: crash null|opcode|panic  (halts the system)\n");
    }
}

static void command_reboot(struct shell *shell, int count, char **arguments)
{
    (void)shell;
    (void)count;
    (void)arguments;
    kprintf("Rebooting...\n");
    storage_sync();
    power_reboot();
}

static void command_poweroff(struct shell *shell, int count, char **arguments)
{
    (void)shell;
    (void)count;
    (void)arguments;
    kprintf("Powering off...\n");
    storage_sync();
    power_off();
}

static void command_lsusb(struct shell *shell, int count, char **arguments)
{
    static const char *const speeds[] = { "?", "12M", "1.5M", "480M", "5G", "10G" };
    struct usb_info devices[32];
    size_t found = usb_snapshot(devices, ARRAY_SIZE(devices));
    (void)count;
    (void)arguments;
    for (size_t i = 0; i < found; ++i) {
        const struct usb_info *d = &devices[i];
        tty_printf(shell->tty, "Bus %u Port %u.%u  %04x:%04x  %-5s %s\n", d->bus, d->port, d->hub_port,
                   d->vendor, d->product, d->speed < ARRAY_SIZE(speeds) ? speeds[d->speed] : "?", d->kind);
    }
    if (found == 0) {
        tty_printf(shell->tty, "No USB devices\n");
    }
}

static const struct command commands[] = {
    { "help", "list commands", command_help },
    { "hfetch", "show system information", command_hfetch },
    { "credits", "show the people behind Project Horizon", command_credits },
    { "cpus", "show processors and their load", command_cpus },
    { "bench", "compare one CPU with all CPUs", command_bench },
    { "ps", "list kernel threads", command_ps },
    { "free", "show memory usage", command_free },
    { "uptime", "show time since boot", command_uptime },
    { "date", "read the hardware clock", command_date },
    { "lspci", "list PCI devices", command_lspci },
    { "lsusb", "list USB devices", command_lsusb },
    { "dmesg", "show the kernel log", command_dmesg },
    { "uname", "show the kernel version", command_uname },
    { "keymap", "show or set the layout (tr, us)", command_keymap },
    { "echo", "print text", command_echo },
    { "sleep", "wait for some seconds", command_sleep },
    { "clear", "clear the screen", command_clear },
    { "selftest", "test kernel subsystems", command_selftest },
    { "crash", "test the panic screen", command_crash },
    { "reboot", "restart the computer", command_reboot },
    { "poweroff", "turn off the computer", command_poweroff },
};
static const size_t command_count = ARRAY_SIZE(commands);

static size_t encode_line(const uint16_t *line, size_t length, char *output)
{
    size_t size = 0;
    for (size_t i = 0; i < length; ++i) {
        size += utf8_encode(line[i], output + size);
    }
    output[size] = '\0';
    return size;
}

static void redraw(struct shell *shell)
{
    char text[LINE_SIZE * 3 + 1];
    encode_line(shell->line, shell->length, text);
    tty_printf(shell->tty, "\r\033[1;32m%s\033[0m:\033[1;34m%s\033[0m> %s\033[K",
               TTOS_HOSTNAME, tty_name(shell->tty), text);
    if (shell->cursor < shell->length) {
        tty_printf(shell->tty, "\033[%zuD", shell->length - shell->cursor);
    }
}

static void complete(struct shell *shell)
{
    char prefix[LINE_SIZE * 3 + 1];
    size_t length = encode_line(shell->line, shell->length, prefix), matches = 0;
    const char *match = NULL;
    for (size_t i = 0; i < command_count; ++i) {
        if (strncmp(commands[i].name, prefix, length) == 0) {
            match = commands[i].name;
            ++matches;
        }
    }
    if (length == 0 || matches == 0) {
        return;
    }
    if (matches == 1) {
        shell->length = 0;
        for (; *match != '\0'; ++match) {
            shell->line[shell->length++] = (uint8_t)*match;
        }
        shell->line[shell->length++] = ' ';
        shell->cursor = shell->length;
        return;
    }
    tty_printf(shell->tty, "\n");
    for (size_t i = 0; i < command_count; ++i) {
        if (strncmp(commands[i].name, prefix, length) == 0) {
            tty_printf(shell->tty, "%s  ", commands[i].name);
        }
    }
    tty_printf(shell->tty, "\n");
}

static void remove_at_cursor(struct shell *shell)
{
    if (shell->cursor < shell->length) {
        memmove(&shell->line[shell->cursor], &shell->line[shell->cursor + 1],
                (shell->length - shell->cursor - 1) * sizeof(shell->line[0]));
        --shell->length;
    }
}

static void recall(struct shell *shell, size_t position)
{
    shell->length = 0;
    if (position < shell->history_count) {
        size_t slot = position % HISTORY_SIZE;
        shell->length = shell->history_length[slot];
        memcpy(shell->line, shell->history[slot], sizeof(shell->line));
    }
    shell->cursor = shell->length;
}

static void read_line(struct shell *shell)
{
    size_t position = shell->history_count;
    size_t limit = tty_columns(shell->tty) - 16;
    limit = limit < LINE_SIZE - 1 ? limit : LINE_SIZE - 1;
    shell->length = shell->cursor = 0;
    for (;;) {
        redraw(shell);
        uint32_t key = tty_read_key(shell->tty);
        size_t oldest = shell->history_count > HISTORY_SIZE ? shell->history_count - HISTORY_SIZE : 0;
        switch (key) {
        case '\n':
            shell->cursor = shell->length;
            redraw(shell);
            tty_printf(shell->tty, "\n");
            return;
        case '\b':
            if (shell->cursor != 0) {
                --shell->cursor;
                remove_at_cursor(shell);
            }
            break;
        case KEY_DELETE: remove_at_cursor(shell); break;
        case '\t': complete(shell); break;
        case 3:
            tty_printf(shell->tty, "^C\n");
            shell->length = shell->cursor = 0;
            break;
        case 12: tty_printf(shell->tty, "\033[2J\033[H"); break;
        case 21: shell->length = shell->cursor = 0; break;
        case KEY_LEFT: shell->cursor -= shell->cursor != 0 ? 1 : 0; break;
        case KEY_RIGHT: shell->cursor += shell->cursor < shell->length ? 1 : 0; break;
        case KEY_HOME: shell->cursor = 0; break;
        case KEY_END: shell->cursor = shell->length; break;
        case KEY_UP:
            if (position > oldest) {
                recall(shell, --position);
            }
            break;
        case KEY_DOWN:
            if (position < shell->history_count) {
                recall(shell, ++position);
            }
            break;
        default:
            if (key >= 32 && key < 0xe000 && shell->length < limit) {
                memmove(&shell->line[shell->cursor + 1], &shell->line[shell->cursor],
                        (shell->length - shell->cursor) * sizeof(shell->line[0]));
                shell->line[shell->cursor++] = (uint16_t)key;
                ++shell->length;
            }
            break;
        }
    }
}

static int split(char *text, char **arguments)
{
    int count = 0;
    for (char *p = text; *p != '\0' && count < MAX_ARGUMENTS;) {
        while (*p == ' ') {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        arguments[count++] = p;
        while (*p != '\0' && *p != ' ') {
            ++p;
        }
    }
    return count;
}

/* Kullanıcı kabuğunun bulamadığı komutlar buraya düşer; bazıları yönetici ister. */
bool shell_run_command(struct tty *tty, char *line, bool administrator)
{
    static const char *const restricted[] = { "crash", "selftest", "bench" };
    char *arguments[MAX_ARGUMENTS];
    int count = split(line, arguments);
    if (count == 0 || strcmp(arguments[0], "help") == 0) {
        return count == 0;
    }
    for (size_t i = 0; i < ARRAY_SIZE(restricted) && !administrator; ++i) {
        if (strcmp(arguments[0], restricted[i]) == 0) {
            tty_printf(tty, "%s: yönetici izni gerekir (sudo %s)\n", arguments[0], arguments[0]);
            return true;
        }
    }
    for (size_t i = 0; i < command_count; ++i) {
        if (strcmp(commands[i].name, arguments[0]) == 0) {
            struct shell *shell = kzalloc(sizeof(*shell));
            if (shell != NULL) {
                shell->tty = tty;
                commands[i].run(shell, count, arguments);
                kfree(shell);
            }
            return true;
        }
    }
    return false;
}

static void execute(struct shell *shell)
{
    char text[LINE_SIZE * 3 + 1];
    char *arguments[MAX_ARGUMENTS];
    encode_line(shell->line, shell->length, text);
    int count = split(text, arguments);
    if (count == 0) {
        return;
    }
    size_t slot = shell->history_count++ % HISTORY_SIZE;
    memcpy(shell->history[slot], shell->line, sizeof(shell->line));
    shell->history_length[slot] = shell->length;
    for (size_t i = 0; i < command_count; ++i) {
        if (strcmp(commands[i].name, arguments[0]) == 0) {
            commands[i].run(shell, count, arguments);
            return;
        }
    }
    tty_printf(shell->tty, "%s: command not found, try 'help'\n", arguments[0]);
}

void shell_thread(void *argument)
{
    struct shell *shell = kzalloc(sizeof(*shell));
    if (shell == NULL) {
        return;
    }
    shell->tty = argument;
    tty_printf(shell->tty, "\n\033[1;36m%s\033[0m %s %s\nType 'help' or 'hfetch' to begin.\n\n",
               TTOS_NAME, TTOS_VERSION, tty_name(shell->tty));
    for (;;) {
        read_line(shell);
        execute(shell);
    }
}
