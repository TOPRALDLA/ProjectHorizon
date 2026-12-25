#include <ttos/gui.h>
#include <ttos/io.h>
#include <ttos/lib.h>
#include <ttos/platform.h>
#include <ttos/spinlock.h>
#include <ttos/tty.h>

/* PS/2 klavye, scancode set 1 (8042 denetleyicisinin çevirisi açık). */

enum { DATA = 0x60, STATUS = 0x64, KEYBOARD_IRQ = 1, POLL_LIMIT = 100000 };

struct layout {
    const char *name;
    uint16_t normal[0x59], shift[0x59], altgr[0x59];
};

static const struct layout layouts[] = {
    {
        .name = "tr",
        .normal = {
            [0x02] = '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '*', '-', '\b', '\t',
            'q', 'w', 'e', 'r', 't', 'y', 'u', L'ı', 'o', 'p', L'ğ', L'ü', '\n',
            [0x1e] = 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', L'ş', 'i', '"',
            [0x2b] = ',', 'z', 'x', 'c', 'v', 'b', 'n', 'm', L'ö', L'ç', '.',
            [0x39] = ' ', [0x56] = '<',
        },
        .shift = {
            [0x02] = '!', '\'', '^', '+', '%', '&', '/', '(', ')', '=', '?', '_', '\b', '\t',
            'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', L'Ğ', L'Ü', '\n',
            [0x1e] = 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', L'Ş', L'İ', L'é',
            [0x2b] = ';', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', L'Ö', L'Ç', ':',
            [0x39] = ' ', [0x56] = '>',
        },
        .altgr = {
            [0x02] = '>', L'£', '#', '$', L'½', 0, '{', '[', ']', '}', '\\', '|',
            [0x10] = '@', [0x12] = L'€', [0x1b] = '~', [0x2b] = '`', [0x56] = '|',
        },
    },
    {
        .name = "us",
        .normal = {
            [0x02] = '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', '\t',
            'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
            [0x1e] = 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
            [0x2b] = '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/',
            [0x39] = ' ', [0x56] = '\\',
        },
        .shift = {
            [0x02] = '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b', '\t',
            'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n',
            [0x1e] = 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
            [0x2b] = '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?',
            [0x39] = ' ', [0x56] = '|',
        },
    },
};

static const struct layout *layout = &layouts[0];
static bool extended, shift_left, shift_right, control, alt, altgr, caps_lock, num_lock = true, super, super_used;

bool keyboard_set_layout(const char *name)
{
    for (size_t i = 0; i < ARRAY_SIZE(layouts); ++i) {
        if (strcmp(layouts[i].name, name) == 0) {
            layout = &layouts[i];
            return true;
        }
    }
    return false;
}

const char *keyboard_layout(void)
{
    return layout->name;
}

static void deliver(uint32_t key)
{
    if (gui_visible()) {
        gui_key(key);
    } else if (key < KEY_ESCAPE || key == KEY_ESCAPE) {
        tty_input_active(key);
    }
}

static uint32_t extended_key(uint8_t code)
{
    switch (code) {
    case 0x1c: return '\n';
    case 0x35: return '/';
    case 0x47: return KEY_HOME;
    case 0x48: return KEY_UP;
    case 0x49: return KEY_PAGE_UP;
    case 0x4b: return KEY_LEFT;
    case 0x4d: return KEY_RIGHT;
    case 0x4f: return KEY_END;
    case 0x50: return KEY_DOWN;
    case 0x51: return KEY_PAGE_DOWN;
    case 0x53: return KEY_DELETE;
    default: return 0;
    }
}

static uint32_t keypad_key(uint8_t code)
{
    static const char digits[] = "789-456+1230.";
    if (code == 0x37) {
        return '*';
    }
    if (code < 0x47 || code > 0x53) {
        return 0;
    }
    if (num_lock || code == 0x4a || code == 0x4e) {
        return (uint8_t)digits[code - 0x47];
    }
    return extended_key(code);
}

static void handle_key(uint8_t code, bool was_extended, bool pressed)
{
    gui_scancode(code | (was_extended ? 0x100U : 0), pressed);

    switch (code) {
    case 0x2a: if (!was_extended) shift_left = pressed; return;
    case 0x36: if (!was_extended) shift_right = pressed; return;
    case 0x1d: control = pressed; return;
    case 0x38: if (was_extended) altgr = pressed; else alt = pressed; return;
    case 0x3a: if (pressed) caps_lock = !caps_lock; return;
    case 0x45: if (pressed) num_lock = !num_lock; return;
    case 0x5b: case 0x5c:
        if (was_extended) {
            if (pressed && !super) {
                super_used = false;
            } else if (!pressed && !super_used) {
                deliver(KEY_SUPER);
            }
            super = pressed;
        }
        return;
    default: break;
    }
    if (!pressed) {
        return;
    }
    bool shift = shift_left || shift_right;
    super_used = true;
    if (super && !was_extended && code == 0x26) {
        gui_lock();
        return;
    }
    bool desktop = gui_visible();
    if (alt && !was_extended && code >= 0x3b && code <= 0x3f && (control || !desktop)) {
        if (code == 0x3f) {
            gui_show(true);
        } else {
            gui_show(false);
            tty_switch(code - 0x3bU);
        }
        return;
    }
    if (alt && desktop && !was_extended && (code == 0x0f || code == 0x3e)) {
        deliver(code == 0x0f ? KEY_ALT_TAB : KEY_ALT_F4);
        return;
    }
    if (code == 0x01 && !was_extended) {
        deliver(KEY_ESCAPE);
        return;
    }
    if (was_extended) {
        if (control && alt && code == 0x53) {
            power_reboot();
        }
        uint32_t key = extended_key(code);
        if (!desktop && shift && (key == KEY_PAGE_UP || key == KEY_PAGE_DOWN)) {
            tty_scroll_view(key == KEY_PAGE_UP ? 1 : -1);
        } else if (key != 0) {
            deliver(key);
        }
        return;
    }
    uint32_t key = keypad_key(code);
    if (key == 0 && code < 0x59) {
        uint16_t normal = layout->normal[code], upper = layout->shift[code];
        bool letter = (normal >= 'a' && normal <= 'z') || normal >= 0x80;
        if (altgr) {
            key = layout->altgr[code];
        } else {
            key = shift != (caps_lock && letter) ? upper : normal;
        }
        if (control && normal >= 'a' && normal <= 'z') {
            key = normal & 0x1f;
        }
    }
    if (key != 0) {
        deliver(key);
    }
}

/* PS/2 kesmesi ile USB sürücüsü aynı anda gelebilir. */
void keyboard_scancode(uint8_t code, bool is_extended, bool pressed)
{
    static spinlock_t lock = SPINLOCK_INIT;
    uint64_t flags = spin_lock_irqsave(&lock);
    handle_key(code, is_extended, pressed);
    spin_unlock_irqrestore(&lock, flags);
}

static void handle_scancode(uint8_t raw)
{
    if (raw == 0xe0) {
        extended = true;
        return;
    }
    keyboard_scancode(raw & 0x7f, extended, (raw & 0x80) == 0);
    extended = false;
}

/* Paket: durum, x, y ve tekerlekli farede dördüncü bayt. */
static uint8_t packet[4];
static unsigned int packet_size = 3, packet_used;
static uint64_t packet_time;

static void handle_mouse(uint8_t data)
{
    uint64_t now = time_ns();
    if (now - packet_time > 100000000) {
        packet_used = 0;
    }
    packet_time = now;
    if (packet_used == 0 && (data & 8) == 0) {
        return;
    }
    packet[packet_used++] = data;
    if (packet_used < packet_size) {
        return;
    }
    packet_used = 0;
    if ((packet[0] & 0xc0) == 0) {
        int x = packet[1] - ((packet[0] & 0x10) != 0 ? 256 : 0);
        int y = packet[2] - ((packet[0] & 0x20) != 0 ? 256 : 0);
        gui_mouse(x, -y, packet[0] & 7, packet_size == 4 ? (int8_t)packet[3] : 0);
    }
}

static void keyboard_interrupt(unsigned int irq, struct interrupt_frame *frame)
{
    (void)irq;
    (void)frame;
    for (int i = 0; i < 16; ++i) {
        uint8_t status = in_byte(STATUS);
        if ((status & 1) == 0) {
            return;
        }
        uint8_t data = in_byte(DATA);
        if ((status & 0x20) == 0) {
            handle_scancode(data);
        } else {
            handle_mouse(data);
        }
    }
}

static bool wait_status(uint8_t mask, uint8_t expected)
{
    for (int i = 0; i < POLL_LIMIT; ++i) {
        if ((in_byte(STATUS) & mask) == expected) {
            return true;
        }
    }
    return false;
}

static void flush(void)
{
    for (int i = 0; i < 64 && (in_byte(STATUS) & 1) != 0; ++i) {
        in_byte(DATA);
    }
}

bool keyboard_init(void)
{
    if (in_byte(STATUS) == 0xff) {
        return false;
    }
    flush();
    if (!wait_status(2, 0)) {
        return false;
    }
    out_byte(STATUS, 0xad);
    flush();
    if (!wait_status(2, 0)) {
        return false;
    }
    out_byte(STATUS, 0x20);
    if (!wait_status(1, 1)) {
        return false;
    }
    uint8_t config = in_byte(DATA);
    /* IRQ1 ve set 1 çevirisi açılır, fare IRQ'su kapatılır. */
    config = (uint8_t)((config | 0x41) & ~0x12);
    wait_status(2, 0);
    out_byte(STATUS, 0x60);
    wait_status(2, 0);
    out_byte(DATA, config);
    wait_status(2, 0);
    out_byte(STATUS, 0xae);
    wait_status(2, 0);
    if (!irq_register(KEYBOARD_IRQ, keyboard_interrupt)) {
        return false;
    }
    irq_unmask(KEYBOARD_IRQ);
    return true;
}

static int mouse_command(uint8_t command)
{
    wait_status(2, 0);
    out_byte(STATUS, 0xd4);
    wait_status(2, 0);
    out_byte(DATA, command);
    for (int i = 0; i < 8; ++i) {
        if (!wait_status(1, 1)) {
            return -1;
        }
        uint8_t reply = in_byte(DATA);
        if (reply == 0xfa) {
            return 0;
        }
    }
    return -1;
}

/* Klavye IRQ'su açılmadan önce çağrılır; yanıtlar aynı porttan okunur. */
bool mouse_init(void)
{
    if (in_byte(STATUS) == 0xff) {
        return false;
    }
    uint64_t flags = irq_save();
    irq_mask(KEYBOARD_IRQ);
    out_byte(STATUS, 0xa8);
    bool present = mouse_command(0xf6) == 0;
    if (present) {
        static const uint8_t wheel[] = { 0xf3, 200, 0xf3, 100, 0xf3, 80 };
        for (size_t i = 0; i < ARRAY_SIZE(wheel); ++i) {
            mouse_command(wheel[i]);
        }
        if (mouse_command(0xf2) == 0 && wait_status(1, 1) && in_byte(DATA) == 3) {
            packet_size = 4;
        }
        mouse_command(0xf4);
        wait_status(2, 0);
        out_byte(STATUS, 0x20);
        wait_status(1, 1);
        uint8_t config = (uint8_t)((in_byte(DATA) | 0x02) & ~0x20);
        wait_status(2, 0);
        out_byte(STATUS, 0x60);
        wait_status(2, 0);
        out_byte(DATA, config);
        irq_register(12, keyboard_interrupt);
        irq_unmask(12);
    }
    irq_unmask(KEYBOARD_IRQ);
    irq_restore(flags);
    return present;
}
