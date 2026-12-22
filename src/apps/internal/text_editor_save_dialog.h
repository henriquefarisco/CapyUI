#ifndef APPS_INTERNAL_TEXT_EDITOR_SAVE_DIALOG_H
#define APPS_INTERNAL_TEXT_EDITOR_SAVE_DIALOG_H

#include "apps/text_editor.h"
#include "gui/compositor.h"

#include <stdint.h>

typedef void (*ed_save_done_fn)(struct text_editor_app *app,
                                const char *saved_path);

int ed_save_dialog_is_open(void);
void ed_save_dialog_open(struct text_editor_app *app, ed_save_done_fn on_done);
void ed_save_dialog_close(void);
void ed_save_dialog_paint(struct text_editor_app *app);
int ed_save_dialog_handle_key(struct text_editor_app *app, uint32_t keycode,
                              char ch);
int ed_save_dialog_handle_mouse(struct text_editor_app *app, int32_t lx,
                                int32_t ly, uint8_t btns);
int ed_save_dialog_handle_hover(uint32_t sw, uint32_t sh, int32_t lx,
                                int32_t ly);
int ed_save_dialog_write_file(struct text_editor_app *app, const char *path);
int ed_path_has_directory(const char *path);

#endif
