#include "../../user/lib/tt.h"
#include <ttos/gfx.h>

#include "engine/doomgeneric.h"
#include "engine/doomkeys.h"
#include "engine/w_file.h"

#define DATA_FILE "/usr/share/doom/freedoom1.wad"

enum { WIDTH = DOOMGENERIC_RESX, HEIGHT = DOOMGENERIC_RESY, SCANCODES = 512 };

extern int key_strafeleft, key_straferight;

static struct tt_window window = {
    .title = "DOOM", .width = 640, .height = 480, .min_width = 320, .min_height = 240, .resizable = 1,
};
static int window_id;
static bool held[SCANCODES];

static unsigned char doom_key(uint32_t code)
{
    static const char keys[] = "\0\0331234567890-=\177\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./";
    switch (code) {
    case 0x01d: case 0x11d: return KEY_FIRE;
    case 0x02a: case 0x036: return KEY_RSHIFT;
    case 0x038: case 0x138: return KEY_RALT;
    case 0x039: return KEY_USE;
    case 0x11c: return KEY_ENTER;
    case 0x148: return KEY_UPARROW;
    case 0x150: return KEY_DOWNARROW;
    case 0x14b: return KEY_LEFTARROW;
    case 0x14d: return KEY_RIGHTARROW;
    case 0x057: return KEY_F11;
    case 0x058: return KEY_F12;
    default: break;
    }
    if (code >= 0x3b && code <= 0x44) {
        return (unsigned char)(0x80 + code);
    }
    return code < sizeof(keys) - 1 ? (unsigned char)keys[code] : 0;
}

void DG_Init(void)
{
    window_id = (int)SYS1(SYS_WINDOW_CREATE, &window);
    if (window_id < 0) {
        print("DOOM masaüstü oturumu ister; MiyabiLand içinden aç.\n");
        exit(1);
    }
    SYS2(SYS_WINDOW_KEYS, window_id, 1);
    key_strafeleft = 'a';
    key_straferight = 'd';
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    struct tt_event event;
    while (SYS3(SYS_WINDOW_EVENT, window_id, &event, TT_NO_WAIT) > 0) {
        if (event.type == TT_EVENT_CLOSE) {
            exit(0);
        } else if (event.type == TT_EVENT_RESIZE) {
            window.width = event.x;
            window.height = event.y;
            if (SYS2(SYS_WINDOW_RESIZE, window_id, &window) != 0) {
                exit(1);
            }
        } else if (event.type == TT_EVENT_SCANCODE && event.key < SCANCODES
                   && held[event.key] != (event.button != 0)) {
            held[event.key] = event.button != 0;
            *pressed = event.button != 0;
            *key = doom_key(event.key);
            if (*key != 0) {
                return 1;
            }
        }
    }
    return 0;
}

void DG_DrawFrame(void)
{
    int width = window.width, height = window.height;
    int w = width * 3 > height * 4 ? height * 4 / 3 : width, h = w * 3 / 4;
    int left = (width - w) / 2, top = (height - h) / 2;
    for (int y = 0; y < height; ++y) {
        uint32_t *line = window.pixels + y * width;
        if (y < top || y >= top + h) {
            for (int x = 0; x < width; ++x) {
                line[x] = OPAQUE(0);
            }
            continue;
        }
        const uint32_t *source = DG_ScreenBuffer + (y - top) * HEIGHT / h * WIDTH;
        uint32_t step = (uint32_t)(WIDTH << 16) / (uint32_t)w, position = 0;
        for (int x = 0; x < left; ++x) {
            line[x] = OPAQUE(0);
        }
        for (int x = left; x < left + w; ++x, position += step) {
            line[x] = OPAQUE(source[position >> 16]);
        }
        for (int x = left + w; x < width; ++x) {
            line[x] = OPAQUE(0);
        }
    }
    SYS1(SYS_WINDOW_PRESENT, window_id);
}

void DG_SleepMs(uint32_t milliseconds)
{
    SYS1(SYS_SLEEP, milliseconds);
}

uint32_t DG_GetTicksMs(void)
{
    return (uint32_t)SYS0(SYS_UPTIME);
}

void DG_SetWindowTitle(const char *title)
{
    (void)title;
}

extern wad_file_class_t stdc_wad_file;

static wad_file_t *open_wad(char *path)
{
    size_t size;
    byte *data = (byte *)load_file(path, &size);
    wad_file_t *wad = data != NULL ? malloc(sizeof(*wad)) : NULL;
    if (wad != NULL) {
        *wad = (wad_file_t){ &stdc_wad_file, data, (unsigned int)size };
    }
    return wad;
}

static void close_wad(wad_file_t *wad)
{
    free(wad->mapped);
    free(wad);
}

static size_t read_wad(wad_file_t *wad, unsigned int offset, void *buffer, size_t length)
{
    size_t left = offset < wad->length ? wad->length - offset : 0;
    length = length < left ? length : left;
    memcpy(buffer, wad->mapped + offset, length);
    return length;
}

wad_file_class_t stdc_wad_file = { open_wad, close_wad, read_wad };

int main(int argc, char **argv)
{
    static char *arguments[34];
    char folder[TT_PATH_MAX], home[TT_PATH_MAX];
    struct tt_stat stat;
    if (SYS2(SYS_STAT, DATA_FILE, &stat) != 0) {
        print("Oyun verisi bu ISO'da yok: " DATA_FILE "\n");
        return 1;
    }
    home_path(home, sizeof(home));
    join_path(folder, sizeof(folder), home, ".doom");
    SYS2(SYS_MKDIR, folder, 0700);
    SYS1(SYS_CHDIR, folder);
    int count = 0;
    arguments[count++] = "doom";
    arguments[count++] = "-iwad";
    arguments[count++] = DATA_FILE;
    for (int i = 1; i < argc && count + 1 < (int)ARRAY_SIZE(arguments); ++i) {
        arguments[count++] = argv[i];
    }
    doomgeneric_Create(count, arguments);
    for (;;) {
        doomgeneric_Tick();
    }
}
