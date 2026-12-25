#ifndef TTOS_USB_H
#define TTOS_USB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Giriş aygıtı raporunu çözmek için gereken alanlar; boyutlar bit cinsindendir. */
struct hid_field {
    uint16_t offset, size;
};

struct hid_mouse {
    uint8_t report_id;
    bool numbered;
    uint16_t bytes;
    struct hid_field buttons, x, y, wheel;
};

struct hid_keyboard {
    uint8_t modifiers, keys[6], repeat;
    uint64_t repeat_time;
};

struct usb_info {
    uint8_t bus, port, hub_port, speed;
    uint16_t vendor, product;
    char kind[32];
};

bool hid_parse_mouse(const uint8_t *descriptor, size_t size, struct hid_mouse *mouse);
void hid_mouse_report(const struct hid_mouse *mouse, const uint8_t *report, size_t size);
void hid_keyboard_report(struct hid_keyboard *keyboard, const uint8_t *report, size_t size);
void hid_keyboard_repeat(struct hid_keyboard *keyboard);

void usb_init(void);
size_t usb_snapshot(struct usb_info *output, size_t capacity);

#endif
