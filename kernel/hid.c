#include <ttos/gui.h>
#include <ttos/lib.h>
#include <ttos/platform.h>
#include <ttos/usb.h>

enum { EXTENDED = 0x100, FIRST_MODIFIER = 0xe0, REPEAT_DELAY = 400, REPEAT_PERIOD = 35 };

/* USB kullanım kodu -> PS/2 set 1 tarama kodu; iki sürücü aynı tuş yolunu kullanır. */
static const uint16_t scancodes[] = {
    [0x04] = 0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
    0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c,
    [0x1e] = 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,
    [0x28] = 0x1c, 0x01, 0x0e, 0x0f, 0x39, 0x0c, 0x0d, 0x1a, 0x1b, 0x2b, 0x2b, 0x27, 0x28, 0x29,
    0x33, 0x34, 0x35, 0x3a,
    [0x3a] = 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,
    [0x46] = 0x137, 0x46, 0, 0x152, 0x147, 0x149, 0x153, 0x14f, 0x151, 0x14d, 0x14b, 0x150, 0x148,
    [0x53] = 0x45, 0x135, 0x37, 0x4a, 0x4e, 0x11c, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0x48,
    0x49, 0x52, 0x53, 0x56, 0x15d,
    [0xe0] = 0x1d, 0x2a, 0x38, 0x15b, 0x11d, 0x36, 0x138, 0x15c,
};

static void send_key(uint8_t usage, bool pressed)
{
    uint16_t code = usage < ARRAY_SIZE(scancodes) ? scancodes[usage] : 0;
    if (code != 0) {
        keyboard_scancode((uint8_t)code, (code & EXTENDED) != 0, pressed);
    }
}

static bool contains(const uint8_t *keys, uint8_t usage)
{
    for (int i = 0; i < 6; ++i) {
        if (keys[i] == usage) {
            return true;
        }
    }
    return false;
}

void hid_keyboard_report(struct hid_keyboard *k, const uint8_t *report, size_t size)
{
    /* 1-3 arası kodlar hata bildirir (ör. aynı anda çok fazla tuş). */
    if (size < 8 || (report[2] >= 1 && report[2] <= 3)) {
        return;
    }
    const uint8_t *keys = report + 2;
    uint8_t changed = k->modifiers ^ report[0];
    for (int bit = 0; bit < 8; ++bit) {
        if ((changed & (1 << bit)) != 0) {
            send_key((uint8_t)(FIRST_MODIFIER + bit), (report[0] & (1 << bit)) != 0);
        }
    }
    for (int i = 0; i < 6; ++i) {
        if (k->keys[i] != 0 && !contains(keys, k->keys[i])) {
            send_key(k->keys[i], false);
            k->repeat = k->repeat == k->keys[i] ? 0 : k->repeat;
        }
    }
    for (int i = 0; i < 6; ++i) {
        if (keys[i] != 0 && !contains(k->keys, keys[i])) {
            send_key(keys[i], true);
            k->repeat = keys[i];
            k->repeat_time = time_ns() + REPEAT_DELAY * 1000000UL;
        }
    }
    k->modifiers = report[0];
    memcpy(k->keys, keys, sizeof(k->keys));
}

void hid_keyboard_repeat(struct hid_keyboard *k)
{
    uint64_t now = time_ns();
    if (k->repeat != 0 && now >= k->repeat_time) {
        send_key(k->repeat, true);
        k->repeat_time = now + REPEAT_PERIOD * 1000000UL;
    }
}

static int32_t extract(const uint8_t *report, size_t size, struct hid_field field, bool is_signed)
{
    uint32_t value = 0;
    if (field.size == 0 || field.offset + field.size > size * 8) {
        return 0;
    }
    for (uint32_t i = 0; i < field.size; ++i) {
        uint32_t bit = field.offset + i;
        value |= ((uint32_t)(report[bit / 8] >> (bit % 8)) & 1) << i;
    }
    if (is_signed && field.size < 32 && (value & (1U << (field.size - 1))) != 0) {
        value |= ~0U << field.size;
    }
    return (int32_t)value;
}

void hid_mouse_report(const struct hid_mouse *m, const uint8_t *report, size_t size)
{
    if (m->numbered) {
        if (size < 1 || report[0] != m->report_id) {
            return;
        }
        ++report;
        --size;
    }
    /* Kısa rapor eksik alanla gelirse düğmeler yanlışlıkla bırakılmasın. */
    if (m->y.offset + m->y.size > size * 8) {
        return;
    }
    gui_mouse(extract(report, size, m->x, true), extract(report, size, m->y, true),
              (uint32_t)extract(report, size, m->buttons, false) & 7,
              -extract(report, size, m->wheel, true));
}

struct hid_globals {
    uint32_t page, size, count;
    uint8_t id;
};

bool hid_parse_mouse(const uint8_t *p, size_t size, struct hid_mouse *mouse)
{
    enum { MAX_USAGES = 16, STACK = 4, MAX_BITS = 512 };
    struct hid_globals g = { 0 }, stack[STACK];
    uint32_t usages[MAX_USAGES], usage_count = 0, offset = 0;
    int depth = 0;
    const uint8_t *end = p + size;
    memset(mouse, 0, sizeof(*mouse));
    while (p < end) {
        uint8_t head = *p++;
        if (head == 0xfe) {
            if (end - p < 2 || end - p < 2 + p[0]) {
                break;
            }
            p += 2 + p[0];
            continue;
        }
        size_t length = (head & 3) == 3 ? 4 : head & 3;
        if ((size_t)(end - p) < length) {
            break;
        }
        uint32_t value = 0;
        for (size_t i = 0; i < length; ++i) {
            value |= (uint32_t)p[i] << (i * 8);
        }
        p += length;
        switch (head & 0xfc) {
        case 0x04: g.page = value; break;
        case 0x74: g.size = value; break;
        case 0x94: g.count = value; break;
        case 0x84:
            /* Fare alanları bulunduysa sonraki raporlar ilgilendirmez. */
            if (mouse->x.size != 0 && mouse->y.size != 0) {
                return true;
            }
            memset(mouse, 0, sizeof(*mouse));
            g.id = (uint8_t)value;
            mouse->numbered = true;
            offset = 0;
            break;
        case 0xa4:
            if (depth < STACK) {
                stack[depth++] = g;
            }
            break;
        case 0xb4:
            if (depth > 0) {
                g = stack[--depth];
            }
            break;
        case 0x08:
            if (usage_count < MAX_USAGES) {
                usages[usage_count++] = length == 4 ? value : (g.page << 16) | value;
            }
            break;
        case 0x80: {
            bool variable = (value & 3) == 2, relative = (value & 4) != 0;
            if (g.size > 32 || g.count > MAX_BITS || offset + g.size * g.count > MAX_BITS) {
                return false;
            }
            mouse->report_id = g.id;
            if (variable && g.page == 9 && mouse->buttons.size == 0 && g.size == 1) {
                mouse->buttons = (struct hid_field){ (uint16_t)offset, (uint16_t)(g.count < 8 ? g.count : 8) };
            }
            for (uint32_t i = 0; variable && relative && i < g.count && usage_count != 0; ++i) {
                uint32_t usage = usages[i < usage_count ? i : usage_count - 1];
                struct hid_field field = { (uint16_t)(offset + i * g.size), (uint16_t)g.size };
                if (usage == 0x10030) {
                    mouse->x = field;
                } else if (usage == 0x10031) {
                    mouse->y = field;
                } else if (usage == 0x10038) {
                    mouse->wheel = field;
                }
            }
            offset += g.size * g.count;
            mouse->bytes = (uint16_t)(ALIGN_UP(offset, 8) / 8 + (mouse->numbered ? 1 : 0));
            usage_count = 0;
            break;
        }
        case 0x90: case 0xa0: case 0xb0: case 0xc0: usage_count = 0; break;
        default: break;
        }
    }
    return mouse->x.size != 0 && mouse->y.size != 0;
}
