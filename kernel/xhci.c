#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/memory.h>
#include <ttos/platform.h>
#include <ttos/sched.h>
#include <ttos/spinlock.h>
#include <ttos/usb.h>

/*
 * xHCI (USB 3) sürücüsü: klavye, fare ve hub. Kesme kullanmaz; tüm
 * denetleyicileri tek bir çekirdek thread'i yoklar, bu yüzden kilit gerekmez.
 */

enum {
    CMD_RUN = 1 << 0, CMD_RESET = 1 << 1,
    STS_HALTED = 1 << 0, STS_FATAL = 1 << 2, STS_NOT_READY = 1 << 11, STS_ERROR = 1 << 12,
    OP_COMMAND = 0x00, OP_STATUS = 0x04, OP_CRCR = 0x18, OP_DCBAAP = 0x30, OP_CONFIG = 0x38,
    OP_PORTS = 0x400,
    PORT_CONNECTED = 1 << 0, PORT_ENABLED = 1 << 1, PORT_RESET = 1 << 4, PORT_POWER = 1 << 9,
    PORT_RESET_CHANGE = 1 << 21, PORT_CHANGES = 0x7f << 17, PORT_KEEP = 0x0e00c200,

    TRB_NORMAL = 1, TRB_SETUP = 2, TRB_DATA = 3, TRB_STATUS = 4, TRB_LINK = 6, TRB_ENABLE_SLOT = 9,
    TRB_DISABLE_SLOT = 10, TRB_ADDRESS = 11, TRB_CONFIGURE = 12, TRB_EVALUATE = 13,
    TRB_RESET_ENDPOINT = 14, TRB_SET_DEQUEUE = 16, TRB_TRANSFER_EVENT = 32, TRB_COMMAND_EVENT = 33,
    CYCLE = 1 << 0, TOGGLE = 1 << 1, SHORT_PACKET = 1 << 2, INTERRUPT = 1 << 5, IMMEDIATE = 1 << 6,
    DIRECTION_IN = 1 << 16,
    CODE_SUCCESS = 1, CODE_SHORT = 13, CODE_TIMEOUT = 0,

    SPEED_FULL = 1, SPEED_LOW = 2, SPEED_HIGH = 3, SPEED_SUPER = 4,
    CLASS_HID = 3, CLASS_HUB = 9,
    GET_STATUS = 0, CLEAR_FEATURE = 1, SET_FEATURE = 3, GET_DESCRIPTOR = 6, SET_CONFIGURATION = 9,
    HID_SET_IDLE = 10, HID_SET_PROTOCOL = 11, HUB_SET_DEPTH = 12,
    FEATURE_RESET = 4, FEATURE_POWER = 8, FEATURE_CONNECTION_CHANGE = 16, FEATURE_RESET_CHANGE = 20,

    RING_SIZE = PAGE_SIZE / 16, MAX_CONTROLLERS = 8, MAX_DEVICES = 48, MAX_ENDPOINTS = 4,
    MAX_PORTS = 64, MAX_HUB_PORTS = 15, MAX_DEPTH = 5, ATTEMPTS = 3, REPORTS = 4,
    PORT_PERIOD = 100,
};

struct trb {
    uint64_t parameter;
    uint32_t status, control;
};

struct ring {
    volatile struct trb *trbs;
    uint32_t index, cycle;
};

struct endpoint {
    uint8_t dci;
    bool keyboard, failed;
    uint16_t length;
    struct ring ring;
    uint8_t *buffer;
    struct hid_keyboard keys;
    struct hid_mouse mouse;
};

struct controller;

struct device {
    bool used;
    struct controller *controller;
    struct device *parent;
    uint8_t port, root_port, slot, speed, depth, tt_slot, tt_port;
    uint32_t route;
    uint16_t vendor, product;
    uint32_t *output, *input;
    uint8_t *data;
    struct ring control;
    struct endpoint endpoints[MAX_ENDPOINTS];
    int endpoint_count, hub_ports;
    uint8_t failures[MAX_HUB_PORTS + 1];
    const char *kind;
};

struct controller {
    bool dead;
    uint8_t number, context_words, ports, slots;
    uint64_t base, operational, runtime, doorbells;
    uint64_t *contexts;
    struct ring commands, events;
    uint8_t failures[MAX_PORTS + 1];
    /* Beklenen komut ya da denetim aktarımının sonucu. */
    uint64_t waiting_command;
    uint8_t waiting_slot, code, slot;
    uint32_t residual;
};

static struct pci_device found[MAX_CONTROLLERS];
static struct controller controllers[MAX_CONTROLLERS];
static struct device devices[MAX_DEVICES];
static size_t found_count, controller_count;
static bool other_controller;
static spinlock_t info_lock = SPINLOCK_INIT;
static struct usb_info info[MAX_DEVICES];
static size_t info_count;

static uint32_t read32(uint64_t address)
{
    return *(volatile uint32_t *)address;
}

static void write32(uint64_t address, uint32_t value)
{
    *(volatile uint32_t *)address = value;
}

static void write64(uint64_t address, uint64_t value)
{
    write32(address, (uint32_t)value);
    write32(address + 4, (uint32_t)(value >> 32));
}

static bool wait_register(uint64_t address, uint32_t mask, uint32_t expected, uint64_t milliseconds)
{
    uint64_t end = time_ns() + milliseconds * 1000000;
    while ((read32(address) & mask) != expected) {
        if (time_ns() > end) {
            return false;
        }
        thread_yield();
    }
    return true;
}

static void *new_pages(size_t pages)
{
    void *memory = pmm_alloc(pages);
    if (memory != NULL) {
        memset(memory, 0, pages * PAGE_SIZE);
    }
    return memory;
}

/* ---- Halkalar ---- */

static bool ring_create(struct ring *ring)
{
    ring->trbs = new_pages(1);
    ring->index = 0;
    ring->cycle = CYCLE;
    return ring->trbs != NULL;
}

static uint64_t ring_push(struct ring *ring, uint64_t parameter, uint32_t status, uint32_t control)
{
    volatile struct trb *trb = &ring->trbs[ring->index];
    trb->parameter = parameter;
    trb->status = status;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    trb->control = control | ring->cycle;
    if (++ring->index == RING_SIZE - 1) {
        volatile struct trb *link = &ring->trbs[ring->index];
        link->parameter = (uint64_t)ring->trbs;
        link->status = 0;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        link->control = TRB_LINK << 10 | TOGGLE | ring->cycle;
        ring->index = 0;
        ring->cycle ^= CYCLE;
    }
    return (uint64_t)trb;
}

static void ring_doorbell(struct controller *c, uint32_t slot, uint32_t target)
{
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    write32(c->doorbells + slot * 4, target);
}

static void push_report(struct device *d, struct endpoint *e, uint64_t buffer)
{
    ring_push(&e->ring, buffer, e->length, TRB_NORMAL << 10 | INTERRUPT | SHORT_PACKET);
    ring_doorbell(d->controller, d->slot, e->dci);
}

static void report_event(struct controller *c, uint32_t slot, uint32_t dci, const struct trb *event)
{
    uint32_t code = event->status >> 24, residual = event->status & 0xffffff;
    for (int i = 0; i < MAX_DEVICES; ++i) {
        struct device *d = &devices[i];
        if (!d->used || d->controller != c || d->slot != slot) {
            continue;
        }
        for (int n = 0; n < d->endpoint_count; ++n) {
            struct endpoint *e = &d->endpoints[n];
            uint64_t ring = (uint64_t)e->ring.trbs;
            if (e->dci != dci) {
                continue;
            }
            if ((code != CODE_SUCCESS && code != CODE_SHORT) || event->parameter < ring
                || event->parameter >= ring + PAGE_SIZE) {
                e->failed = true;
                return;
            }
            uint64_t buffer = ((const volatile struct trb *)event->parameter)->parameter;
            size_t size = residual < e->length ? e->length - residual : 0;
            if (e->keyboard) {
                hid_keyboard_report(&e->keys, (const uint8_t *)buffer, size);
            } else {
                hid_mouse_report(&e->mouse, (const uint8_t *)buffer, size);
            }
            push_report(d, e, buffer);
            return;
        }
    }
}

static void poll_events(struct controller *c)
{
    bool any = false;
    for (;;) {
        volatile struct trb *trb = &c->events.trbs[c->events.index];
        uint32_t control = trb->control;
        if ((control & CYCLE) != c->events.cycle) {
            break;
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        struct trb event = { trb->parameter, trb->status, control };
        if (++c->events.index == RING_SIZE) {
            c->events.index = 0;
            c->events.cycle ^= CYCLE;
        }
        any = true;
        uint32_t type = control >> 10 & 63, slot = control >> 24, dci = control >> 16 & 31;
        if (type == TRB_COMMAND_EVENT && event.parameter == c->waiting_command) {
            c->waiting_command = 0;
            c->code = (uint8_t)(event.status >> 24);
            c->slot = (uint8_t)slot;
        } else if (type == TRB_TRANSFER_EVENT && dci == 1 && slot == c->waiting_slot) {
            c->waiting_slot = 0;
            c->code = (uint8_t)(event.status >> 24);
        } else if (type == TRB_TRANSFER_EVENT && dci > 1) {
            report_event(c, slot, dci, &event);
        }
    }
    if (any) {
        write64(c->runtime + 0x38, (uint64_t)&c->events.trbs[c->events.index] | 8);
    }
    if ((read32(c->operational + OP_STATUS) & (STS_FATAL | STS_ERROR)) != 0 && !c->dead) {
        kprintf("USB: controller %u stopped with an error\n", c->number);
        c->dead = true;
    }
}

static bool command(struct controller *c, uint64_t parameter, uint32_t control)
{
    c->code = CODE_TIMEOUT;
    c->waiting_command = ring_push(&c->commands, parameter, 0, control);
    ring_doorbell(c, 0, 0);
    uint64_t end = time_ns() + 2000000000;
    while (c->waiting_command != 0 && !c->dead && time_ns() < end) {
        poll_events(c);
        thread_yield();
    }
    if (c->waiting_command != 0) {
        c->waiting_command = 0;
        c->dead = true;
        kprintf("USB: controller %u does not answer\n", c->number);
    }
    return c->code == CODE_SUCCESS;
}

static bool slot_command(struct device *d, uint32_t type, uint32_t extra)
{
    return command(d->controller, type == TRB_DISABLE_SLOT || type == TRB_RESET_ENDPOINT ? 0 : (uint64_t)d->input,
                   type << 10 | extra | (uint32_t)d->slot << 24);
}

/* Hata sonrası duran uç noktayı halkanın güncel yerinden sürdürür. */
static bool restart_endpoint(struct device *d, uint32_t dci, const struct ring *ring)
{
    slot_command(d, TRB_RESET_ENDPOINT, dci << 16);
    return command(d->controller, (uint64_t)&ring->trbs[ring->index] | ring->cycle,
                   TRB_SET_DEQUEUE << 10 | dci << 16 | (uint32_t)d->slot << 24);
}

static bool control(struct device *d, uint8_t type, uint8_t request, uint16_t value, uint16_t index,
                    uint16_t length)
{
    struct controller *c = d->controller;
    bool in = (type & 0x80) != 0;
    uint64_t setup = (uint64_t)type | (uint64_t)request << 8 | (uint64_t)value << 16
                   | (uint64_t)index << 32 | (uint64_t)length << 48;
    c->code = CODE_TIMEOUT;
    c->waiting_slot = d->slot;
    ring_push(&d->control, setup, 8, TRB_SETUP << 10 | IMMEDIATE | (length == 0 ? 0 : in ? 3U << 16 : 2U << 16));
    if (length != 0) {
        ring_push(&d->control, (uint64_t)d->data, length, TRB_DATA << 10 | (in ? DIRECTION_IN : 0));
    }
    ring_push(&d->control, 0, 0, TRB_STATUS << 10 | INTERRUPT | (in && length != 0 ? 0 : DIRECTION_IN));
    ring_doorbell(c, d->slot, 1);
    uint64_t end = time_ns() + 1000000000;
    while (c->waiting_slot != 0 && !c->dead && time_ns() < end) {
        poll_events(c);
        thread_yield();
    }
    bool answered = c->waiting_slot == 0;
    c->waiting_slot = 0;
    if (answered && c->code == CODE_SUCCESS) {
        return true;
    }
    if (answered && !c->dead) {
        restart_endpoint(d, 1, &d->control);
    }
    return false;
}

/* ---- Aygıt kurulumu ---- */

static uint32_t *input_context(struct device *d, uint32_t index)
{
    return d->input + index * d->controller->context_words;
}

static uint32_t packet_size(uint8_t speed)
{
    return speed >= SPEED_SUPER ? 512 : speed == SPEED_HIGH ? 64 : 8;
}

static void fill_slot(struct device *d, uint32_t entries)
{
    uint32_t *slot = input_context(d, 1);
    slot[0] = d->route | (uint32_t)d->speed << 20 | (d->hub_ports != 0 ? 1U << 26 : 0) | entries << 27;
    slot[1] = (uint32_t)d->root_port << 16 | (uint32_t)d->hub_ports << 24;
    slot[2] = d->tt_slot | (uint32_t)d->tt_port << 8;
}

static void fill_endpoint(struct device *d, uint32_t dci, uint32_t type, uint32_t packet, uint32_t interval,
                          const struct ring *ring, uint32_t average)
{
    uint32_t *context = input_context(d, dci + 1);
    uint64_t address = (uint64_t)&ring->trbs[ring->index] | ring->cycle;
    context[0] = interval << 16;
    context[1] = 3 << 1 | type << 3 | packet << 16;
    context[2] = (uint32_t)address;
    context[3] = (uint32_t)(address >> 32);
    context[4] = average | (type == 7 ? packet << 16 : 0);
}

static bool set_address(struct device *d)
{
    struct controller *c = d->controller;
    if (!command(c, 0, TRB_ENABLE_SLOT << 10) || c->slot == 0) {
        return false;
    }
    d->slot = c->slot;
    c->contexts[d->slot] = (uint64_t)d->output;
    d->input[1] = 3;
    fill_slot(d, 1);
    fill_endpoint(d, 1, 4, packet_size(d->speed), 0, &d->control, 8);
    if (!slot_command(d, TRB_ADDRESS, 0)) {
        return false;
    }
    thread_sleep_ms(10);
    return true;
}

static bool read_device_descriptor(struct device *d)
{
    if (!control(d, 0x80, GET_DESCRIPTOR, 0x100, 0, 8)) {
        return false;
    }
    uint32_t packet = d->data[7];
    if (d->speed == SPEED_FULL && packet != 8) {
        if (packet != 16 && packet != 32 && packet != 64) {
            return false;
        }
        memset(d->input, 0, PAGE_SIZE);
        d->input[1] = 2;
        fill_endpoint(d, 1, 4, packet, 0, &d->control, 8);
        if (!slot_command(d, TRB_EVALUATE, 0)) {
            return false;
        }
    }
    if (!control(d, 0x80, GET_DESCRIPTOR, 0x100, 0, 18)) {
        return false;
    }
    d->vendor = (uint16_t)(d->data[8] | d->data[9] << 8);
    d->product = (uint16_t)(d->data[10] | d->data[11] << 8);
    return true;
}

static uint32_t interval_of(uint8_t speed, uint8_t interval)
{
    if (speed >= SPEED_HIGH) {
        return interval == 0 ? 0 : interval > 16 ? 15 : interval - 1U;
    }
    uint32_t exponent = 3;
    while (exponent < 10 && (2U << (exponent - 3)) <= interval) {
        ++exponent;
    }
    return exponent;
}

struct interface {
    uint8_t number, subclass, protocol, address, interval;
    uint16_t packet, report_size;
};

static void add_interface(struct device *d, const struct interface *f)
{
    if (f->address == 0 || f->packet == 0 || d->endpoint_count == MAX_ENDPOINTS) {
        return;
    }
    struct endpoint *e = &d->endpoints[d->endpoint_count];
    memset(e, 0, sizeof(*e));
    bool boot = f->subclass == 1;
    size_t bytes = 8;
    if (boot && f->protocol == 1) {
        if (!control(d, 0x21, HID_SET_PROTOCOL, 0, f->number, 0)) {
            return;
        }
        e->keyboard = true;
    } else {
        uint16_t size = f->report_size < PAGE_SIZE ? f->report_size : (uint16_t)PAGE_SIZE;
        if (size != 0 && control(d, 0x81, GET_DESCRIPTOR, 0x2200, f->number, size)
            && hid_parse_mouse(d->data, size, &e->mouse)) {
            if (boot) {
                control(d, 0x21, HID_SET_PROTOCOL, 1, f->number, 0);
            }
            bytes = e->mouse.bytes;
        } else if (boot && f->protocol == 2 && control(d, 0x21, HID_SET_PROTOCOL, 0, f->number, 0)) {
            e->mouse = (struct hid_mouse){ .buttons = { 0, 3 }, .x = { 8, 8 }, .y = { 16, 8 } };
        } else {
            return;
        }
    }
    /* Tekrar aralığını biz üretiriz; aygıt desteklemezse hata önemsizdir. */
    control(d, 0x21, HID_SET_IDLE, 0, f->number, 0);
    e->dci = (uint8_t)((f->address & 15) * 2 + 1);
    e->length = (uint16_t)((bytes + f->packet - 1) / f->packet * f->packet);
    if (e->length > PAGE_SIZE / REPORTS || !ring_create(&e->ring)) {
        return;
    }
    e->buffer = new_pages(1);
    fill_endpoint(d, e->dci, 7, f->packet, interval_of(d->speed, f->interval), &e->ring, e->length);
    ++d->endpoint_count;
    if (e->buffer == NULL) {
        --d->endpoint_count;
        pmm_free((void *)(uintptr_t)e->ring.trbs, 1);
    }
}

/* Yapılandırma tanımını kopyalar; arayüz istekleri d->data'yı yeniden kullanır. */
static bool configure_inputs(struct device *d, const uint8_t *config, size_t size)
{
    struct interface f = { 0 };
    bool active = false;
    uint32_t highest = 1;
    memset(d->input, 0, PAGE_SIZE);
    for (size_t i = 0; i + 2 <= size && config[i] >= 2 && i + config[i] <= size; i += config[i]) {
        const uint8_t *p = config + i;
        if (p[1] == 4 && p[0] >= 9) {
            if (active) {
                add_interface(d, &f);
            }
            active = p[5] == CLASS_HID && p[3] == 0;
            f = (struct interface){ .number = p[2], .subclass = p[6], .protocol = p[7] };
        } else if (active && p[1] == 0x21 && p[0] >= 9) {
            f.report_size = (uint16_t)(p[7] | p[8] << 8);
        } else if (active && p[1] == 5 && p[0] >= 7 && (p[2] & 0x80) != 0 && (p[3] & 3) == 3 && f.address == 0) {
            f.address = p[2];
            f.packet = (uint16_t)((p[4] | p[5] << 8) & 0x7ff);
            f.interval = p[6];
        }
    }
    if (active) {
        add_interface(d, &f);
    }
    if (d->endpoint_count == 0) {
        return true;
    }
    d->input[1] = 1;
    for (int i = 0; i < d->endpoint_count; ++i) {
        uint32_t dci = d->endpoints[i].dci;
        d->input[1] |= 1U << dci;
        highest = dci > highest ? dci : highest;
    }
    fill_slot(d, highest);
    if (!slot_command(d, TRB_CONFIGURE, 0)) {
        return false;
    }
    bool keyboard = false, mouse = false;
    for (int i = 0; i < d->endpoint_count; ++i) {
        struct endpoint *e = &d->endpoints[i];
        for (uint64_t n = 0; n < REPORTS; ++n) {
            push_report(d, e, (uint64_t)e->buffer + n * e->length);
        }
        keyboard = keyboard || e->keyboard;
        mouse = mouse || !e->keyboard;
    }
    d->kind = keyboard && mouse ? "Keyboard and mouse" : keyboard ? "Keyboard" : "Mouse";
    return true;
}

static bool configure_hub(struct device *d)
{
    bool super = d->speed >= SPEED_SUPER;
    if (d->depth >= MAX_DEPTH
        || (super && !control(d, 0x20, HUB_SET_DEPTH, d->depth, 0, 0))
        || !control(d, 0xa0, GET_DESCRIPTOR, super ? 0x2a00 : 0x2900, 0, super ? 12 : 9)) {
        return false;
    }
    int ports = d->data[2] < MAX_HUB_PORTS ? d->data[2] : MAX_HUB_PORTS;
    uint32_t think = (uint32_t)d->data[3] >> 5 & 3, delay = d->data[5] * 2U + 20;
    d->hub_ports = ports;
    memset(d->input, 0, PAGE_SIZE);
    d->input[1] = 1;
    fill_slot(d, 1);
    input_context(d, 1)[2] |= d->speed == SPEED_HIGH ? think << 16 : 0;
    if (!slot_command(d, TRB_CONFIGURE, 0)) {
        return false;
    }
    for (int port = 1; port <= ports; ++port) {
        control(d, 0x23, SET_FEATURE, FEATURE_POWER, (uint16_t)port, 0);
    }
    thread_sleep_ms(delay);
    d->kind = "Hub";
    return true;
}

static bool configure(struct device *d)
{
    if (!read_device_descriptor(d)) {
        return false;
    }
    bool hub = d->data[4] == CLASS_HUB;
    if (!control(d, 0x80, GET_DESCRIPTOR, 0x200, 0, 9)) {
        return false;
    }
    uint32_t size = (uint32_t)(d->data[2] | d->data[3] << 8);
    size = size < PAGE_SIZE ? size : (uint32_t)PAGE_SIZE;
    if (size < 9 || !control(d, 0x80, GET_DESCRIPTOR, 0x200, 0, (uint16_t)size)) {
        return false;
    }
    uint8_t value = d->data[5];
    uint8_t *config = kmalloc(size);
    if (config == NULL) {
        return false;
    }
    memcpy(config, d->data, size);
    bool passed = control(d, 0, SET_CONFIGURATION, value, 0, 0)
               && (hub ? configure_hub(d) : configure_inputs(d, config, size));
    kfree(config);
    return passed;
}

static void refresh_info(void)
{
    uint64_t flags = spin_lock_irqsave(&info_lock);
    info_count = 0;
    for (int i = 0; i < MAX_DEVICES; ++i) {
        const struct device *d = &devices[i];
        if (d->used) {
            struct usb_info *item = &info[info_count++];
            *item = (struct usb_info){ d->controller->number, d->root_port, d->parent != NULL ? d->port : 0,
                                       d->speed, d->vendor, d->product, "" };
            strlcpy(item->kind, d->kind, sizeof(item->kind));
        }
    }
    spin_unlock_irqrestore(&info_lock, flags);
}

size_t usb_snapshot(struct usb_info *output, size_t capacity)
{
    uint64_t flags = spin_lock_irqsave(&info_lock);
    size_t count = info_count < capacity ? info_count : capacity;
    memcpy(output, info, count * sizeof(*output));
    spin_unlock_irqrestore(&info_lock, flags);
    return count;
}

static void remove_device(struct device *d)
{
    for (int i = 0; i < MAX_DEVICES; ++i) {
        if (devices[i].used && devices[i].parent == d) {
            remove_device(&devices[i]);
        }
    }
    for (int i = 0; i < d->endpoint_count; ++i) {
        static const uint8_t released[8];
        if (d->endpoints[i].keyboard) {
            hid_keyboard_report(&d->endpoints[i].keys, released, sizeof(released));
        } else {
            static const uint8_t idle[64];
            struct hid_mouse still = d->endpoints[i].mouse;
            still.numbered = false;
            hid_mouse_report(&still, idle, sizeof(idle));
        }
    }
    /* Denetleyici yuvayı bırakmadıysa bellek hâlâ kullanılıyor olabilir. */
    bool released = d->slot == 0 || (!d->controller->dead && slot_command(d, TRB_DISABLE_SLOT, 0));
    if (released) {
        if (d->slot != 0) {
            d->controller->contexts[d->slot] = 0;
        }
        for (int i = 0; i < d->endpoint_count; ++i) {
            pmm_free((void *)(uintptr_t)d->endpoints[i].ring.trbs, 1);
            pmm_free(d->endpoints[i].buffer, 1);
        }
        void *pages[] = { d->output, d->input, d->data, (void *)(uintptr_t)d->control.trbs };
        for (size_t i = 0; i < ARRAY_SIZE(pages); ++i) {
            if (pages[i] != NULL) {
                pmm_free(pages[i], 1);
            }
        }
    }
    d->used = false;
}

static bool add_device(struct controller *c, struct device *parent, uint8_t port, uint8_t speed)
{
    struct device *d = NULL;
    for (int i = 0; i < MAX_DEVICES && d == NULL; ++i) {
        d = devices[i].used ? NULL : &devices[i];
    }
    if (d == NULL) {
        return false;
    }
    memset(d, 0, sizeof(*d));
    d->used = true;
    d->controller = c;
    d->parent = parent;
    d->port = port;
    d->speed = speed;
    d->root_port = parent != NULL ? parent->root_port : port;
    d->kind = "Unsupported device";
    if (parent != NULL) {
        d->depth = (uint8_t)(parent->depth + 1);
        d->route = parent->route | (uint32_t)port << (parent->depth * 4);
        if (speed == SPEED_LOW || speed == SPEED_FULL) {
            d->tt_slot = parent->speed == SPEED_HIGH ? parent->slot : parent->tt_slot;
            d->tt_port = parent->speed == SPEED_HIGH ? port : parent->tt_port;
        }
    }
    d->output = new_pages(1);
    d->input = new_pages(1);
    d->data = new_pages(1);
    if (d->output == NULL || d->input == NULL || d->data == NULL || !ring_create(&d->control)
        || !set_address(d) || !configure(d)) {
        remove_device(d);
        return false;
    }
    kprintf("USB: %s (%04x:%04x) on bus %u port %u\n", d->kind, d->vendor, d->product, c->number, d->root_port);
    refresh_info();
    return true;
}

static struct device *device_at(const struct controller *c, const struct device *parent, uint8_t port)
{
    for (int i = 0; i < MAX_DEVICES; ++i) {
        struct device *d = &devices[i];
        if (d->used && d->controller == c && d->parent == parent && d->port == port) {
            return d;
        }
    }
    return NULL;
}

static void attach(struct controller *c, struct device *parent, uint8_t port, uint8_t speed, uint8_t *failures)
{
    if (add_device(c, parent, port, speed)) {
        *failures = 0;
    } else if (++*failures == ATTEMPTS) {
        kprintf("USB: device on bus %u port %u does not respond\n", c->number,
                parent != NULL ? parent->root_port : port);
    }
}

static void check_root_port(struct controller *c, uint8_t port)
{
    uint64_t reg = c->operational + OP_PORTS + (port - 1U) * 16;
    uint32_t status = read32(reg);
    struct device *d = device_at(c, NULL, port);
    /* Yoklamalar arasında çıkarılıp takılan aygıt da yeniden kurulur. */
    bool changed = (status & (1U << 17)) != 0;
    if (d != NULL && ((status & PORT_CONNECTED) == 0 || changed)) {
        remove_device(d);
        refresh_info();
        d = NULL;
    }
    if (changed || (status & PORT_CONNECTED) == 0) {
        c->failures[port] = 0;
    }
    if ((status & PORT_CHANGES) != 0) {
        write32(reg, (status & PORT_KEEP) | (status & PORT_CHANGES));
    }
    if ((status & PORT_CONNECTED) == 0 || d != NULL || c->failures[port] >= ATTEMPTS) {
        return;
    }
    thread_sleep_ms(100);
    status = read32(reg);
    if ((status & PORT_CONNECTED) == 0) {
        return;
    }
    if ((status & PORT_ENABLED) == 0 || c->failures[port] != 0) {
        write32(reg, (status & PORT_KEEP) | PORT_RESET);
        if (!wait_register(reg, PORT_RESET_CHANGE, PORT_RESET_CHANGE, 1000)) {
            ++c->failures[port];
            return;
        }
    }
    thread_sleep_ms(20);
    status = read32(reg);
    write32(reg, (status & PORT_KEEP) | PORT_CHANGES);
    if ((status & (PORT_CONNECTED | PORT_ENABLED)) != (PORT_CONNECTED | PORT_ENABLED)) {
        ++c->failures[port];
        return;
    }
    attach(c, NULL, port, (uint8_t)(status >> 10 & 15), &c->failures[port]);
}

static uint32_t hub_status(struct device *hub, uint16_t port)
{
    if (!control(hub, 0xa3, GET_STATUS, 0, port, 4)) {
        return 0;
    }
    return hub->data[0] | (uint32_t)hub->data[1] << 8 | (uint32_t)hub->data[2] << 16 | (uint32_t)hub->data[3] << 24;
}

static void check_hub_port(struct device *hub, uint8_t port)
{
    uint32_t status = hub_status(hub, port);
    struct device *d = device_at(hub->controller, hub, port);
    bool changed = (status & (1U << 16)) != 0;
    if (changed) {
        control(hub, 0x23, CLEAR_FEATURE, FEATURE_CONNECTION_CHANGE, port, 0);
    }
    if (d != NULL && ((status & 1) == 0 || changed)) {
        remove_device(d);
        refresh_info();
        d = NULL;
    }
    if (changed || (status & 1) == 0) {
        hub->failures[port] = 0;
    }
    if ((status & 1) == 0 || d != NULL || hub->failures[port] >= ATTEMPTS) {
        return;
    }
    thread_sleep_ms(100);
    control(hub, 0x23, SET_FEATURE, FEATURE_RESET, port, 0);
    for (int i = 0; i < 50; ++i) {
        thread_sleep_ms(10);
        status = hub_status(hub, port);
        if ((status & (1U << 20)) != 0) {
            break;
        }
    }
    control(hub, 0x23, CLEAR_FEATURE, FEATURE_RESET_CHANGE, port, 0);
    if ((status & 3) != 3) {
        ++hub->failures[port];
        return;
    }
    thread_sleep_ms(20);
    uint8_t speed = hub->speed >= SPEED_SUPER ? hub->speed
                  : (status & (1U << 9)) != 0 ? SPEED_LOW : (status & (1U << 10)) != 0 ? SPEED_HIGH : SPEED_FULL;
    attach(hub->controller, hub, port, speed, &hub->failures[port]);
}

/* ---- Denetleyici ---- */

static void release_from_firmware(const struct controller *c, uint32_t parameters)
{
    uint64_t offset = (uint64_t)(parameters >> 16) * 4;
    for (int i = 0; i < 64 && offset != 0; ++i) {
        uint32_t capability = read32(c->base + offset);
        if ((capability & 0xff) == 1) {
            write32(c->base + offset, capability | 1U << 24);
            wait_register(c->base + offset, 1U << 16, 0, 1000);
            /* Firmware'in USB klavye taklidi (SMI) kapatılır. */
            uint32_t control_bits = read32(c->base + offset + 4);
            write32(c->base + offset + 4, (control_bits & ~0x000e1feeU) | 7U << 29);
            return;
        }
        uint32_t next = capability >> 8 & 0xff;
        offset = next != 0 ? offset + next * 4 : 0;
    }
}

static uint64_t map_registers(const struct pci_device *pci)
{
    uint32_t enabled = pci_read(pci, 4) & 0xffff, low = pci_read(pci, 0x10);
    bool wide = (low & 6) == 4;
    uint32_t high = wide ? pci_read(pci, 0x14) : 0;
    pci_write(pci, 4, enabled & ~7U);
    pci_write(pci, 0x10, 0xffffffff);
    uint64_t size = ~(uint64_t)(pci_read(pci, 0x10) & ~15U) + 1;
    size &= 0xffffffff;
    pci_write(pci, 0x10, low);
    pci_write(pci, 4, enabled | 6);
    uint64_t address = (uint64_t)high << 32 | (low & ~15U);
    if ((low & 1) != 0 || address == 0 || size < PAGE_SIZE || size > 0x1000000) {
        return 0;
    }
    paging_map(address, size, PAGE_WRITE | PAGE_UNCACHED);
    /* Eski Intel yonga setlerinde portlar EHCI'den xHCI'ye elle geçirilir. */
    static const uint16_t shared[] = { 0x1e31, 0x8c31, 0x9c31, 0x8cb1, 0x9cb1 };
    for (size_t i = 0; pci->vendor == 0x8086 && i < ARRAY_SIZE(shared); ++i) {
        if (pci->device == shared[i]) {
            pci_write(pci, 0xd8, pci_read(pci, 0xdc));
            pci_write(pci, 0xd0, pci_read(pci, 0xd4));
        }
    }
    return address;
}

static bool start_controller(struct controller *c, const struct pci_device *pci)
{
    c->base = map_registers(pci);
    if (c->base == 0) {
        return false;
    }
    uint32_t sizes = read32(c->base + 4), scratch = read32(c->base + 8), parameters = read32(c->base + 0x10);
    c->operational = c->base + (read32(c->base) & 0xff);
    c->doorbells = c->base + (read32(c->base + 0x14) & ~3U);
    c->runtime = c->base + (read32(c->base + 0x18) & ~31U);
    c->slots = (uint8_t)sizes;
    c->ports = (uint8_t)(sizes >> 24 < MAX_PORTS ? sizes >> 24 : MAX_PORTS);
    c->context_words = (parameters & 4) != 0 ? 16 : 8;
    release_from_firmware(c, parameters);

    uint64_t command_register = c->operational + OP_COMMAND, status = c->operational + OP_STATUS;
    write32(command_register, read32(command_register) & ~(uint32_t)CMD_RUN);
    if (!wait_register(status, STS_HALTED, STS_HALTED, 100)) {
        return false;
    }
    write32(command_register, CMD_RESET);
    thread_sleep_ms(1);
    if (!wait_register(command_register, CMD_RESET, 0, 1000) || !wait_register(status, STS_NOT_READY, 0, 1000)) {
        return false;
    }
    size_t scratch_count = (scratch >> 21 & 31) << 5 | scratch >> 27;
    uint64_t *table = new_pages(1);
    c->contexts = new_pages(1);
    if (table == NULL || c->contexts == NULL || !ring_create(&c->commands) || !ring_create(&c->events)) {
        return false;
    }
    if (scratch_count != 0) {
        uint64_t *list = new_pages(ALIGN_UP(scratch_count * 8, PAGE_SIZE) / PAGE_SIZE);
        for (size_t i = 0; list != NULL && i < scratch_count; ++i) {
            list[i] = (uint64_t)new_pages(1);
            if (list[i] == 0) {
                return false;
            }
        }
        if (list == NULL) {
            return false;
        }
        c->contexts[0] = (uint64_t)list;
    }
    if ((parameters & 1) == 0 && ((uint64_t)c->contexts | (uint64_t)c->events.trbs) >> 32 != 0) {
        return false;
    }
    table[0] = (uint64_t)c->events.trbs;
    table[1] = RING_SIZE;
    write32(c->operational + OP_CONFIG, c->slots);
    write64(c->operational + OP_DCBAAP, (uint64_t)c->contexts);
    write64(c->operational + OP_CRCR, (uint64_t)c->commands.trbs | CYCLE);
    write32(c->runtime + 0x28, 1);
    write64(c->runtime + 0x38, (uint64_t)c->events.trbs);
    write64(c->runtime + 0x30, (uint64_t)table);
    write32(command_register, CMD_RUN);
    if (!wait_register(status, STS_HALTED, 0, 100)) {
        return false;
    }
    for (uint32_t port = 0; port < c->ports && (parameters & 8) != 0; ++port) {
        uint64_t reg = c->operational + OP_PORTS + port * 16;
        write32(reg, (read32(reg) & PORT_KEEP) | PORT_POWER);
    }
    return true;
}

static void check_endpoints(void)
{
    for (int i = 0; i < MAX_DEVICES; ++i) {
        struct device *d = &devices[i];
        for (int n = 0; d->used && !d->controller->dead && n < d->endpoint_count; ++n) {
            struct endpoint *e = &d->endpoints[n];
            if (e->keyboard) {
                hid_keyboard_repeat(&e->keys);
            }
            if (e->failed) {
                e->failed = false;
                if (restart_endpoint(d, e->dci, &e->ring)) {
                    for (uint64_t r = 0; r < REPORTS; ++r) {
                        push_report(d, e, (uint64_t)e->buffer + r * e->length);
                    }
                }
            }
        }
    }
}

static void check_ports(void)
{
    for (size_t i = 0; i < controller_count; ++i) {
        for (uint8_t port = 1; port <= controllers[i].ports && !controllers[i].dead; ++port) {
            check_root_port(&controllers[i], port);
        }
    }
    for (int i = 0; i < MAX_DEVICES; ++i) {
        for (int port = 1; devices[i].used && !devices[i].controller->dead && port <= devices[i].hub_ports; ++port) {
            check_hub_port(&devices[i], (uint8_t)port);
        }
    }
}

static void usb_thread(void *argument)
{
    (void)argument;
    for (size_t i = 0; i < found_count; ++i) {
        struct controller *c = &controllers[controller_count];
        memset(c, 0, sizeof(*c));
        c->number = (uint8_t)(controller_count + 1);
        if (start_controller(c, &found[i])) {
            kprintf("USB: xHCI controller %u with %u ports\n", c->number, c->ports);
            ++controller_count;
        } else {
            kprintf("USB: controller %04x:%04x could not be started\n", found[i].vendor, found[i].device);
        }
    }
    uint64_t next = 0;
    while (controller_count != 0) {
        for (size_t i = 0; i < controller_count; ++i) {
            if (!controllers[i].dead) {
                poll_events(&controllers[i]);
            }
        }
        check_endpoints();
        if (time_ns() >= next) {
            check_ports();
            next = time_ns() + PORT_PERIOD * 1000000UL;
        }
        thread_sleep_ms(5);
    }
}

static void find_controller(const struct pci_device *device, void *context)
{
    (void)context;
    if (device->class_code != 0x0c || device->subclass != 3) {
        return;
    }
    if ((pci_read(device, 8) >> 8 & 0xff) != 0x30) {
        other_controller = true;
    } else if (found_count < MAX_CONTROLLERS) {
        found[found_count++] = *device;
    }
}

void usb_init(void)
{
    pci_enumerate(find_controller, NULL);
    if (found_count == 0) {
        kprintf("USB: %s\n", other_controller ? "only xHCI (USB 3) controllers are supported" : "no controller");
        return;
    }
    if (thread_create("usb", usb_thread, NULL) == NULL) {
        kprintf("USB: could not start\n");
    }
}
