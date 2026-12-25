#include <ttos/cpu.h>
#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/multiboot.h>
#include <ttos/platform.h>
#include <ttos/process.h>
#include <ttos/sched.h>
#include <ttos/shell.h>
#include <ttos/tty.h>
#include <ttos/users.h>
#include <ttos/version.h>

enum { LOGO_LINES = 6, INFO_LINES = 20, INFO_SIZE = 160 };

struct logo {
    unsigned int width;
    const char *lines[LOGO_LINES];
};

static const struct logo wide_logo = { 55, {
    "██╗  ██╗ ██████╗ ██████╗ ██╗███████╗ ██████╗ ███╗   ██╗",
    "██║  ██║██╔═══██╗██╔══██╗██║╚══███╔╝██╔═══██╗████╗  ██║",
    "███████║██║   ██║██████╔╝██║  ███╔╝ ██║   ██║██╔██╗ ██║",
    "██╔══██║██║   ██║██╔══██╗██║ ███╔╝  ██║   ██║██║╚██╗██║",
    "██║  ██║╚██████╔╝██║  ██║██║███████╗╚██████╔╝██║ ╚████║",
    "╚═╝  ╚═╝ ╚═════╝ ╚═╝  ╚═╝╚═╝╚══════╝ ╚═════╝ ╚═╝  ╚═══╝",
} };

static const struct logo narrow_logo = { 19, {
    "      ███████      ",
    "    ███████████    ",
    "   █████████████   ",
    "═══════════════════",
    "   ═════════════   ",
    "      ═══════      ",
} };

struct info {
    char labels[INFO_LINES][12];
    char values[INFO_LINES][INFO_SIZE];
    unsigned int count;
};

__attribute__((format(printf, 3, 4)))
static void add(struct info *info, const char *label, const char *format, ...)
{
    if (info->count == INFO_LINES) {
        return;
    }
    va_list arguments;
    va_start(arguments, format);
    strlcpy(info->labels[info->count], label, sizeof(info->labels[0]));
    vsnprintf(info->values[info->count++], INFO_SIZE, format, arguments);
    va_end(arguments);
}

static void add_gpu(const struct pci_device *device, void *context)
{
    if (device->class_code == 3) {
        add(context, "GPU", "%s [%04x:%04x]", pci_vendor_name(device->vendor),
            device->vendor, device->device);
    }
}

static const char *hypervisor_name(void)
{
    static const char *const names[][2] = {
        { "KVMKVMKVM", "KVM" }, { "TCGTCGTCGTCG", "QEMU TCG" }, { "VBoxVBoxVBox", "VirtualBox" },
        { "VMwareVMware", "VMware" }, { "Microsoft Hv", "Hyper-V" }, { "XenVMMXenVMM", "Xen" },
    };
    for (size_t i = 0; i < ARRAY_SIZE(names); ++i) {
        if (strcmp(cpu_identity.hypervisor, names[i][0]) == 0) {
            return names[i][1];
        }
    }
    return cpu_identity.hypervisor;
}

static void collect(struct info *info, struct tty *tty)
{
    char text[64];
    if (machine_info.product[0] != '\0') {
        add(info, "Host", "%s %s", machine_info.vendor, machine_info.product);
    }
    add(info, "Kernel", "%s", TTOS_KERNEL_NAME);
    add(info, "Version", "%s", TTOS_VERSION);
    add(info, "Arch", "x86_64");
    add(info, "Boot", "%s, %s", boot_info.loader,
        boot_info.efi_system_table != 0 ? "UEFI" : "BIOS");
    uint64_t seconds = time_ns() / 1000000000;
    add(info, "Uptime", "%luh %lum %lus", seconds / 3600, seconds / 60 % 60, seconds % 60);
    add(info, "Terminal", "%s (%s keymap)", tty_name(tty), keyboard_layout());
    display_describe(text, sizeof(text));
    add(info, "Resolution", "%s", text);
    add(info, "GUI", "%s", TTOS_GUI_NAME);
    add(info, "CPU", "%s", cpu_identity.brand);
    add(info, "CPUs", "%u/%u online @ %lu MHz", cpu_online_count, cpu_count,
        time_tsc_khz() / 1000);
    pci_enumerate(add_gpu, info);
    struct memory_stats memory;
    memory_get_stats(&memory);
    uint64_t total = memory.total_pages / 256, used = (memory.total_pages - memory.free_pages) / 256;
    add(info, "Memory", "%lu MiB / %lu MiB (%lu%%)", used, total,
        total != 0 ? used * 100 / total : 0);
    add(info, "Threads", "%zu", sched_snapshot(NULL, 0));
    if (cpu_identity.hypervisor[0] != '\0') {
        add(info, "VM", "%s", hypervisor_name());
    }
}

void hfetch(struct tty *tty)
{
    struct info *info = kzalloc(sizeof(*info));
    if (info == NULL) {
        tty_printf(tty, "hfetch: out of memory\n");
        return;
    }
    collect(info, tty);
    struct process *process = current_process();
    struct tt_user user;
    const char *name = process != NULL && users_find(process->uid, &user) ? user.name
                     : process != NULL ? "root" : "kernel";
    unsigned int width = tty_columns(tty);
    const struct logo *logo = width >= 130 ? &wide_logo : &narrow_logo;
    int room = (int)(width - logo->width - 14);
    unsigned int lines = info->count + 4;

    tty_printf(tty, "\n");
    for (unsigned int i = 0; i < lines; ++i) {
        if (i < LOGO_LINES) {
            tty_printf(tty, " \033[1;36m%s\033[0m ", logo->lines[i]);
        } else {
            tty_printf(tty, " %*s ", (int)logo->width, "");
        }
        if (i == 0) {
            tty_printf(tty, "\033[1;36m%s\033[0m@\033[1;36m%s\033[0m", name, TTOS_HOSTNAME);
        } else if (i == 1) {
            tty_printf(tty, "----------");
        } else if (i - 2 < info->count) {
            tty_printf(tty, "\033[1;33m%-10s\033[0m %.*s", info->labels[i - 2], room,
                       info->values[i - 2]);
        } else {
            for (unsigned int color = 0; color < 8; ++color) {
                tty_printf(tty, "\033[%um   ", (i == lines - 2 ? 40 : 100) + color);
            }
            tty_printf(tty, "\033[0m");
        }
        tty_printf(tty, "\n");
    }
    tty_printf(tty, "\n");
    kfree(info);
}

void credits(struct tty *tty)
{
    tty_printf(tty,
               "\n \033[1;36m%s\033[0m %s\n\n"
               " \033[1;33mEmeği Geçenler\033[0m\n"
               "   Toprak Baykuşlar\n"
               "   Hakkı Demir\n\n",
               TTOS_NAME, TTOS_VERSION);
}
