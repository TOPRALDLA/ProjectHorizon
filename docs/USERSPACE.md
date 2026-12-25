# Userspace

## Processes

A process has one thread, its own page tables, and a user area at
`0x400000000000`. The kernel half of the tables is shared and is not accessible
from ring 3. Code is read-only, and data and stacks are not executable. SSE and
x87 are disabled because their state is not saved; programs are built with
`-mgeneral-regs-only`.

There is no `fork`. `SYS_SPAWN` loads a static ELF64 file, passes arguments, and
may redirect output to a file or attach a terminal. A CPU exception in ring 3
ends only that process, with exit code 139.

## System calls

Programs use `int $0x80` with the number in `rax` and arguments in `rdi`, `rsi`,
`rdx`, and `r10`. The result, or a negative `TT_E*` code, returns in `rax`. The
interface is defined in `include/ttos/abi.h`. The kernel checks every user
address against the page tables before using it.

## Accounts and permissions

Files have an owner and Unix-style permission bits. Accounts are stored in
`/etc/users` with a salted, iterated SHA-256 hash. An administrator can raise a
process to user 0 by entering their password (`sudo`, the package app, and
account settings do this).

## Files and disks

The file system lives in memory. The base system comes from `initrd.tar`.
`/home`, `/etc`, `/opt`, and `/var` are saved to a SATA (AHCI) disk as a
snapshot. Two slots are written in turn and checked with SHA-256, so an
interrupted write leaves the previous snapshot usable. Changes are written
within a few seconds and at power off.

Project Horizon uses only a disk that carries its own signature. A blank disk is prepared
only when the user turns on that option during first setup. Disks that contain
data are not offered and not written.

## Desktop

The compositor, panel, and login screens run in a kernel thread. Applications
draw into shared window buffers and receive events through system calls;
`user/lib/ui.h` provides buttons, text fields, and lists.

The design follows MiyabiLand and MiyabiDM from ArchiveOS. The code and icons
are written for Project Horizon; no MiyabiLand source is included.

A window that calls `SYS_WINDOW_KEYS` receives `TT_EVENT_SCANCODE` events with
key presses and releases instead of characters. Games need this to know which
keys are held down. `TT_NO_WAIT` makes `SYS_WINDOW_EVENT` return immediately.

## Writing a program

Create `packages/NAME/main.c`, a `control` file, and an optional `app` file for
the menu, then run `make iso`:

```c
#include "../../user/lib/ui.h"

int main(int argc, char **argv)
{
    static struct ui ui;
    int count = 0;
    (void)argc;
    (void)argv;
    if (!ui_open(&ui, "Counter", 240, 120, false)) {
        return 1;
    }
    while (ui_wait(&ui, 0)) {
        do {
            char text[32];
            ui_repaint(&ui);
            snprintf(text, sizeof(text), "Clicked %d times", count);
            if (ui_button(&ui, (struct rect){ 20, 40, 200, 40 }, NULL, text, true)) {
                ++count;
            }
        } while (ui_end(&ui));
    }
    return 0;
}
```

## Packages

A `.ttp` package is a ustar archive with a `control` file and files below
`opt/`. `ttpkg` checks its SHA-256 against `/repo/index`, installs dependencies,
and records the files in `/var/ttpkg`. The repository is part of the ISO because
Project Horizon has no network support yet.
