#ifndef TTOS_GUI_H
#define TTOS_GUI_H

#include <stdbool.h>
#include <stdint.h>
#include <ttos/abi.h>

struct process;

/* MiyabiLand'in Horizon sürümü: pencere yöneticisi, masaüstü ve MiyabiDM ekranları. */

bool gui_start(void);
bool gui_visible(void);
void gui_show(bool visible);
void gui_lock(void);

/* Kesme bağlamından çağrılabilir. */
void gui_key(uint32_t key);
void gui_scancode(uint32_t code, bool pressed);
void gui_mouse(int dx, int dy, uint32_t buttons, int wheel);

void gui_notify(const char *message);
void gui_reload_apps(void);
void gui_theme(struct tt_theme *theme);
int gui_theme_set(struct process *process, bool dark, uint32_t accent);

int gui_window_create(struct process *process, struct tt_window *window);
int gui_window_event(struct process *process, int id, struct tt_event *event, uint64_t milliseconds);
int gui_window_present(struct process *process, int id);
int gui_window_resize(struct process *process, int id, struct tt_window *window);
int gui_window_keys(struct process *process, int id, bool enabled);
int gui_window_title(struct process *process, int id, const char *title);
void gui_pty_changed(uint32_t owner);
void gui_process_exit(struct process *process);
bool gui_owns_process(const struct process *process);

#endif
