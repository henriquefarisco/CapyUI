#pragma once

/* Desktop observations only. VFS stat exposes neither mtime nor atime. */
enum file_event { FILE_OPENED, FILE_CHANGED };
void file_activity_reset(void);
void file_activity_note(const char *path, enum file_event event);
void file_activity_move(const char *from, const char *to); /* NULL to forget */
