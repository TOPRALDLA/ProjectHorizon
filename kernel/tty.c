#include <ttos/cpu.h>
#include <ttos/gui.h>
#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/platform.h>
#include <ttos/process.h>
#include <ttos/sched.h>
#include <ttos/serial.h>
#include <ttos/tty.h>

/*
 * Sanal terminaller. Her tty kendi hücre halkasını tutar; ekrana yalnız etkin
 * tty'nin değişen hücreleri çizilir. Hücre: 16 bit karakter, 4 bit ön, 4 bit arka.
 */

enum {
    PTY_COUNT = 16, SCROLLBACK = 500, INPUT_SIZE = 256, MAX_PARAMETERS = 8,
    DEFAULT_FOREGROUND = 7, DEFAULT_BACKGROUND = 0,
};

struct tty {
    char name[8];
    bool serial;
    uint32_t *cells;
    unsigned int columns, rows, lines, top, history, view, x, y;
    uint8_t foreground, background;
    bool bold, inverse, wrap_pending;
    int escape_state;
    unsigned int parameters[MAX_PARAMETERS], parameter_count;
    struct utf8_decoder output_decoder;

    spinlock_t input_lock;
    uint32_t input[INPUT_SIZE];
    uint32_t input_head, input_tail;
    volatile uint32_t foreground_pid;
    uint32_t owner;
};

static struct tty ttys[TTY_COUNT], serial_tty;
static struct tty ptys[PTY_COUNT];
static unsigned int active;
static bool visible = true;
static uint32_t *shadow;
static spinlock_t screen_lock = SPINLOCK_INIT;

static uint32_t *cell_line(struct tty *tty, unsigned int line)
{
    return tty->cells + (size_t)(line % tty->lines) * tty->columns;
}

static uint32_t blank(const struct tty *tty)
{
    return ' ' | ((uint32_t)DEFAULT_FOREGROUND << 16) | ((uint32_t)tty->background << 20);
}

static void render(void)
{
    struct tty *tty = &ttys[active];
    if (!visible) {
        return;
    }
    for (unsigned int y = 0; y < tty->rows; ++y) {
        const uint32_t *line = cell_line(tty, tty->top + tty->lines - tty->view + y);
        for (unsigned int x = 0; x < tty->columns; ++x) {
            uint32_t cell = line[x];
            if (tty->view == 0 && x == tty->x && y == tty->y) {
                cell = (cell & 0xffff) | ((cell >> 4) & 0xf0000) | ((cell << 4) & 0xf00000);
            }
            uint32_t *old = &shadow[y * tty->columns + x];
            if (*old != cell) {
                *old = cell;
                display_draw(x, y, cell & 0xffff, (cell >> 16) & 15, (cell >> 20) & 15);
            }
        }
    }
}

static void clear_cells(struct tty *tty, unsigned int y, unsigned int from, unsigned int to)
{
    uint32_t *line = cell_line(tty, tty->top + y);
    for (unsigned int x = from; x < to; ++x) {
        line[x] = blank(tty);
    }
}

static void line_feed(struct tty *tty)
{
    if (tty->y + 1 < tty->rows) {
        ++tty->y;
        return;
    }
    tty->top = (tty->top + 1) % tty->lines;
    if (tty->history < SCROLLBACK) {
        ++tty->history;
    }
    clear_cells(tty, tty->rows - 1, 0, tty->columns);
}

static void select_graphics(struct tty *tty)
{
    for (unsigned int i = 0; i < tty->parameter_count; ++i) {
        unsigned int code = tty->parameters[i];
        if (code == 0) {
            tty->foreground = DEFAULT_FOREGROUND;
            tty->background = DEFAULT_BACKGROUND;
            tty->bold = tty->inverse = false;
        } else if (code == 1) {
            tty->bold = true;
        } else if (code == 7) {
            tty->inverse = true;
        } else if (code >= 30 && code <= 37) {
            tty->foreground = (uint8_t)(code - 30);
        } else if (code == 39) {
            tty->foreground = DEFAULT_FOREGROUND;
        } else if (code >= 40 && code <= 47) {
            tty->background = (uint8_t)(code - 40);
        } else if (code == 49) {
            tty->background = DEFAULT_BACKGROUND;
        } else if (code >= 90 && code <= 97) {
            tty->foreground = (uint8_t)(code - 82);
        } else if (code >= 100 && code <= 107) {
            tty->background = (uint8_t)(code - 92);
        }
    }
}

static void control_sequence(struct tty *tty, uint32_t command)
{
    unsigned int first = tty->parameters[0], count = first == 0 ? 1 : first;
    tty->wrap_pending = false;
    switch (command) {
    case 'm':
        select_graphics(tty);
        break;
    case 'A':
        tty->y -= count > tty->y ? tty->y : count;
        break;
    case 'B':
        tty->y = tty->y + count < tty->rows ? tty->y + count : tty->rows - 1;
        break;
    case 'C':
        tty->x = tty->x + count < tty->columns ? tty->x + count : tty->columns - 1;
        break;
    case 'D':
        tty->x -= count > tty->x ? tty->x : count;
        break;
    case 'H': {
        unsigned int second = tty->parameters[1] == 0 ? 1 : tty->parameters[1];
        tty->y = count <= tty->rows ? count - 1 : tty->rows - 1;
        tty->x = second <= tty->columns ? second - 1 : tty->columns - 1;
        break;
    }
    case 'J':
        if (first == 0) {
            clear_cells(tty, tty->y, tty->x, tty->columns);
        }
        for (unsigned int y = first == 0 ? tty->y + 1 : 0; y < tty->rows; ++y) {
            clear_cells(tty, y, 0, tty->columns);
        }
        break;
    case 'K':
        clear_cells(tty, tty->y, first == 0 ? tty->x : 0, tty->columns);
        break;
    default:
        break;
    }
}

static void put_codepoint(struct tty *tty, uint32_t c)
{
    if (tty->escape_state == 1) {
        tty->escape_state = c == '[' ? 2 : 0;
        memset(tty->parameters, 0, sizeof(tty->parameters));
        tty->parameter_count = 1;
        return;
    }
    if (tty->escape_state == 2) {
        unsigned int *parameter = &tty->parameters[tty->parameter_count - 1];
        if (c >= '0' && c <= '9') {
            *parameter = *parameter < 1000 ? *parameter * 10 + (c - '0') : *parameter;
        } else if (c == ';') {
            if (tty->parameter_count < MAX_PARAMETERS) {
                ++tty->parameter_count;
            }
        } else if (c >= '@' && c <= '~') {
            tty->escape_state = 0;
            control_sequence(tty, c);
        }
        return;
    }
    switch (c) {
    case 0x1b:
        tty->escape_state = 1;
        return;
    case '\n':
        tty->x = 0;
        tty->wrap_pending = false;
        line_feed(tty);
        return;
    case '\r':
        tty->x = 0;
        tty->wrap_pending = false;
        return;
    case '\b':
        tty->x -= tty->x != 0 && !tty->wrap_pending ? 1 : 0;
        tty->wrap_pending = false;
        return;
    case '\t':
        tty->x = (tty->x + 8) & ~7U;
        tty->x = tty->x < tty->columns ? tty->x : tty->columns - 1;
        return;
    default:
        break;
    }
    if (c < 32) {
        return;
    }
    if (tty->wrap_pending) {
        tty->x = 0;
        tty->wrap_pending = false;
        line_feed(tty);
    }
    uint32_t fg = tty->foreground, bg = tty->background;
    if (tty->bold && fg < 8) {
        fg += 8;
    }
    if (tty->inverse) {
        uint32_t swap = fg;
        fg = bg;
        bg = swap;
    }
    cell_line(tty, tty->top + tty->y)[tty->x] = c | (fg << 16) | (bg << 20);
    if (tty->x + 1 < tty->columns) {
        ++tty->x;
    } else {
        tty->wrap_pending = true;
    }
}

static bool prepare(struct tty *tty, unsigned int columns, unsigned int rows)
{
    unsigned int lines = rows + SCROLLBACK;
    uint32_t *cells = kmalloc((size_t)lines * columns * sizeof(uint32_t));
    if (cells == NULL) {
        return false;
    }
    kfree(tty->cells);
    tty->cells = cells;
    tty->columns = columns;
    tty->rows = rows;
    tty->lines = lines;
    tty->top = tty->history = tty->view = tty->x = tty->y = 0;
    tty->foreground = DEFAULT_FOREGROUND;
    tty->background = DEFAULT_BACKGROUND;
    tty->bold = tty->inverse = tty->wrap_pending = false;
    tty->escape_state = 0;
    for (size_t c = 0; c < (size_t)lines * columns; ++c) {
        cells[c] = blank(tty);
    }
    return true;
}

void tty_init(void)
{
    strlcpy(serial_tty.name, "ttyS0", sizeof(serial_tty.name));
    serial_tty.serial = true;
    serial_tty.columns = 80;
    serial_tty.rows = 25;
    if (!display_present()) {
        return;
    }
    unsigned int columns, rows;
    display_geometry(&columns, &rows);
    size_t shadow_size = (size_t)columns * rows * sizeof(uint32_t);
    shadow = kmalloc(shadow_size);
    if (shadow == NULL) {
        panic("no memory for the screen buffer");
    }
    memset(shadow, 0xff, shadow_size);
    for (unsigned int i = 0; i < TTY_COUNT; ++i) {
        snprintf(ttys[i].name, sizeof(ttys[i].name), "tty%u", i + 1);
        if (!prepare(&ttys[i], columns, rows)) {
            panic("no memory for %s", ttys[i].name);
        }
    }
    render();
}

struct tty *tty_get(unsigned int index)
{
    return display_present() && index < TTY_COUNT ? &ttys[index] : NULL;
}

struct tty *tty_serial(void)
{
    return serial_present() ? &serial_tty : NULL;
}

const char *tty_name(const struct tty *tty)
{
    return tty->name;
}

unsigned int tty_columns(const struct tty *tty)
{
    return tty->columns;
}

unsigned int tty_rows(const struct tty *tty)
{
    return tty->rows;
}

/* Ekranı masaüstü ile metin terminalleri arasında devreder. */
void tty_set_visible(bool value)
{
    uint64_t flags = spin_lock_irqsave(&screen_lock);
    visible = value;
    if (value && display_present()) {
        display_clear();
        memset(shadow, 0xff, (size_t)ttys[0].columns * ttys[0].rows * sizeof(uint32_t));
        render();
    }
    spin_unlock_irqrestore(&screen_lock, flags);
}

void tty_set_foreground(struct tty *tty, uint32_t pid)
{
    tty->foreground_pid = pid;
}

/* İmlecin satırına kadar olan içerik ve geçmiş yeni boyuta taşınır. */
static bool resize(struct tty *tty, unsigned int columns, unsigned int rows)
{
    struct tty old = *tty;
    tty->cells = NULL;
    if (!prepare(tty, columns, rows)) {
        tty->cells = old.cells;
        return false;
    }
    unsigned int total = old.history + old.y + 1, limit = SCROLLBACK + rows;
    total = total < limit ? total : limit;
    unsigned int width = columns < old.columns ? columns : old.columns;
    for (unsigned int i = 0; i < total; ++i) {
        const uint32_t *from = cell_line(&old, old.top + old.y + old.lines - (total - 1 - i));
        memcpy(cell_line(tty, i), from, width * sizeof(uint32_t));
    }
    tty->history = total > rows ? total - rows : 0;
    tty->top = tty->history;
    tty->y = total - 1 - tty->history;
    tty->x = old.x < columns ? old.x : columns - 1;
    tty->foreground = old.foreground;
    tty->background = old.background;
    tty->bold = old.bold;
    tty->inverse = old.inverse;
    kfree(old.cells);
    return true;
}

/* mode 0 yeni terminal açar; mode n + 1, n numaralı terminali yeniden boyutlandırır. */
int tty_pty_open(uint32_t owner, uint32_t columns, uint32_t rows, uint32_t mode)
{
    if (columns < 10 || columns > 500 || rows < 3 || rows > 300) {
        return TT_EINVAL;
    }
    int result = TT_ENOMEM;
    for (uint32_t i = 0; i < PTY_COUNT && result < 0; ++i) {
        struct tty *tty = &ptys[i];
        if (mode != 0 ? i + 1 != mode || tty->owner != owner
                      : tty->owner != 0 || process_tty_in_use(tty)) {
            continue;
        }
        uint32_t expected = mode != 0 ? owner : 0;
        if (!__atomic_compare_exchange_n(&tty->owner, &expected, owner, false, __ATOMIC_SEQ_CST,
                                         __ATOMIC_SEQ_CST)) {
            continue;
        }
        uint64_t flags = spin_lock_irqsave(&screen_lock);
        bool ready = mode != 0 ? resize(tty, columns, rows) : prepare(tty, columns, rows);
        spin_unlock_irqrestore(&screen_lock, flags);
        if (!ready) {
            return TT_ENOMEM;
        }
        if (mode == 0) {
            snprintf(tty->name, sizeof(tty->name), "pty%u", i);
            tty->input_head = tty->input_tail = 0;
            tty->foreground_pid = 0;
        }
        result = (int)i;
    }
    return result;
}

struct tty *tty_pty(uint32_t index, uint32_t owner)
{
    return index < PTY_COUNT && ptys[index].owner == owner ? &ptys[index] : NULL;
}

/* Terminal penceresi kapanınca içindeki programlar da kapanır. */
void tty_pty_release(uint32_t owner)
{
    for (size_t i = 0; i < PTY_COUNT; ++i) {
        if (ptys[i].owner == owner) {
            process_kill_tty(&ptys[i]);
            ptys[i].owner = 0;
        }
    }
}

/* scroll: görünümü kaydırılacak satır sayısı. */
void tty_pty_cells(struct tty *tty, uint32_t *cells, struct tt_pty_state *state, int scroll)
{
    uint64_t flags = spin_lock_irqsave(&screen_lock);
    int view = (int)tty->view + scroll;
    view = view < 0 ? 0 : view;
    tty->view = (unsigned int)view > tty->history ? tty->history : (unsigned int)view;
    for (unsigned int y = 0; y < tty->rows; ++y) {
        memcpy(cells + (size_t)y * tty->columns, cell_line(tty, tty->top + tty->lines - tty->view + y),
               tty->columns * sizeof(uint32_t));
    }
    *state = (struct tt_pty_state){ tty->columns, tty->rows, tty->x,
                                    tty->view == 0 ? tty->y : UINT32_MAX };
    spin_unlock_irqrestore(&screen_lock, flags);
}

void tty_switch(unsigned int index)
{
    if (tty_get(index) == NULL) {
        return;
    }
    uint64_t flags = spin_lock_irqsave(&screen_lock);
    active = index;
    render();
    spin_unlock_irqrestore(&screen_lock, flags);
}

void tty_scroll_view(int pages)
{
    if (!display_present()) {
        return;
    }
    uint64_t flags = spin_lock_irqsave(&screen_lock);
    struct tty *tty = &ttys[active];
    int view = (int)tty->view + pages * (int)(tty->rows / 2);
    view = view < 0 ? 0 : view;
    tty->view = (unsigned int)view > tty->history ? tty->history : (unsigned int)view;
    render();
    spin_unlock_irqrestore(&screen_lock, flags);
}

void tty_write(struct tty *tty, const char *text, size_t length)
{
    if (tty->serial) {
        serial_write_length(text, length);
        return;
    }
    uint64_t flags = spin_lock_irqsave(&screen_lock);
    for (size_t i = 0; i < length; ++i) {
        uint32_t codepoint;
        if (utf8_decode(&tty->output_decoder, (uint8_t)text[i], &codepoint)) {
            put_codepoint(tty, codepoint);
        }
    }
    tty->view = 0;
    if (tty == &ttys[active]) {
        render();
    }
    spin_unlock_irqrestore(&screen_lock, flags);
    if (tty->owner != 0) {
        gui_pty_changed(tty->owner);
    }
}

void tty_printf(struct tty *tty, const char *format, ...)
{
    char buffer[512];
    va_list arguments;
    va_start(arguments, format);
    int length = vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    tty_write(tty, buffer, (size_t)length < sizeof(buffer) ? (size_t)length : sizeof(buffer) - 1);
}

void tty_input(struct tty *tty, uint32_t key)
{
    uint32_t foreground = tty->foreground_pid;
    if (key == 3 && foreground != 0) {
        process_kill(foreground);
        return;
    }
    uint64_t flags = spin_lock_irqsave(&tty->input_lock);
    if (tty->input_head - tty->input_tail < INPUT_SIZE) {
        tty->input[tty->input_head++ % INPUT_SIZE] = key;
        sched_wake(tty);
    }
    spin_unlock_irqrestore(&tty->input_lock, flags);
}

void tty_input_active(uint32_t key)
{
    if (display_present()) {
        tty_input(&ttys[active], key);
    }
}

/* Seri terminalden gelen VT100 tuş dizilerini KEY_* değerlerine çevirir. */
void tty_serial_receive(uint8_t byte)
{
    static struct utf8_decoder decoder;
    static int state;
    static uint8_t parameter;
    if (state == 1) {
        state = byte == '[' || byte == 'O' ? 2 : 0;
        parameter = 0;
        return;
    }
    if (state == 2) {
        if (byte >= '0' && byte <= '9') {
            parameter = (uint8_t)(byte - '0');
            return;
        }
        state = 0;
        uint32_t key = 0;
        switch (byte) {
        case 'A': key = KEY_UP; break;
        case 'B': key = KEY_DOWN; break;
        case 'C': key = KEY_RIGHT; break;
        case 'D': key = KEY_LEFT; break;
        case 'H': key = KEY_HOME; break;
        case 'F': key = KEY_END; break;
        case '~':
            key = parameter == 3 ? KEY_DELETE : parameter == 1 ? KEY_HOME
                : parameter == 4 ? KEY_END : 0;
            break;
        default: break;
        }
        if (key != 0) {
            tty_input(&serial_tty, key);
        }
        return;
    }
    if (byte == 0x1b) {
        state = 1;
        return;
    }
    uint32_t codepoint;
    if (utf8_decode(&decoder, byte, &codepoint)) {
        codepoint = codepoint == '\r' ? '\n' : codepoint == 0x7f ? '\b' : codepoint;
        tty_input(&serial_tty, codepoint);
    }
}

uint32_t tty_read_key(struct tty *tty)
{
    uint64_t flags = spin_lock_irqsave(&tty->input_lock);
    while (tty->input_head == tty->input_tail) {
        sched_block(tty, &tty->input_lock);
    }
    uint32_t key = tty->input[tty->input_tail++ % INPUT_SIZE];
    spin_unlock_irqrestore(&tty->input_lock, flags);
    return key;
}

/* Süre dolarsa ya da süreç sonlandırılırsa 0 döner; 0 ms süresiz bekler. */
uint32_t tty_read_key_user(struct tty *tty, uint64_t milliseconds)
{
    const struct process *process = current_process();
    uint32_t key = 0;
    uint64_t end = time_ns() + milliseconds * 1000000;
    uint64_t flags = spin_lock_irqsave(&tty->input_lock);
    while (tty->input_head == tty->input_tail && !process->killed
           && (milliseconds == 0 || time_ns() < end)) {
        sched_block_user(tty, &tty->input_lock, milliseconds);
    }
    if (tty->input_head != tty->input_tail) {
        key = tty->input[tty->input_tail++ % INPUT_SIZE];
    }
    spin_unlock_irqrestore(&tty->input_lock, flags);
    return key;
}

/* Yalnız panic: kilidi tutan işlemci durdurulmuş olabilir. */
void tty_break_locks(void)
{
    screen_lock = (spinlock_t)SPINLOCK_INIT;
    active = 0;
    if (!visible && display_present()) {
        tty_set_visible(true);
    }
}
