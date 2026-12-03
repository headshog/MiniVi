/** @file minivi.h
 * @brief UTF-8 text buffer, editing, search and file I/O for MiniVi.
 */
#ifndef MINIVI_H
#define MINIVI_H
#include <stddef.h>

/** Maximum supported file/buffer size, in bytes. */
#define MV_MAX_BYTES (10u * 1024u * 1024u)
/** Opaque buffer; returned text pointers are invalidated by edits. */
typedef struct MvBuffer MvBuffer;
/** Cursor motions, measured in Unicode code points rather than graphemes. */
typedef enum {
    MV_LEFT, MV_RIGHT, MV_UP, MV_DOWN, MV_HOME, MV_END, MV_FIRST, MV_LAST
} MvMotion;

/** Allocate an empty buffer; NULL on allocation failure. */
MvBuffer *mv_new(void);
/** Release a buffer; NULL is accepted. */
void mv_free(MvBuffer *buffer);
/** Load regular UTF-8 text, or start empty for ENOENT. Failure preserves the buffer. */
int mv_load(MvBuffer *buffer, const char *path);
/** Atomically replace a regular file. Reject symlinks; new files have mode 0600.
 * Existing permission bits are preserved, but ACLs, ownership and hard links are not.
 * Returns 0 on success, -1 with errno on failure. Only success resets dirty state.
 */
int mv_save(MvBuffer *buffer, const char *path);
/** Insert valid NUL-terminated UTF-8 at the cursor. Return 0 or -1 with errno. */
int mv_insert(MvBuffer *buffer, const char *text);
/** Delete the preceding Unicode code point; at start this is a successful no-op. */
int mv_backspace(MvBuffer *buffer);
/** Delete the code point under the cursor; at EOF this is a successful no-op. */
int mv_delete(MvBuffer *buffer);
/** Delete the current line, including an adjacent newline where present. */
int mv_delete_line(MvBuffer *buffer);
/** Swap the current text/cursor with the previous edit. Repeating toggles redo.
 * Return 1 when applied, 0 when there is no undo snapshot.
 */
int mv_undo(MvBuffer *buffer);
/** Move the cursor, clamping at buffer/line boundaries. */
void mv_move(MvBuffer *buffer, MvMotion motion);
/** Find exact UTF-8 text after the cursor, wrapping once. Return 1, 0, or -1. */
int mv_find(MvBuffer *buffer, const char *needle);
/** Borrow the buffer's NUL-terminated UTF-8 text. */
const char *mv_text(const MvBuffer *buffer);
/** Buffer length in bytes, excluding NUL. */
size_t mv_length(const MvBuffer *buffer);
/** Cursor position as a byte offset. */
size_t mv_position(const MvBuffer *buffer);
/** Zero-based line index of the cursor. */
size_t mv_line(const MvBuffer *buffer);
/** Zero-based code-point column of the cursor; tabs count as one code point. */
size_t mv_column(const MvBuffer *buffer);
/** Whether the text differs from the last successful load/save. */
int mv_dirty(const MvBuffer *buffer);
/** Next code-point offset in valid UTF-8, or the same offset at NUL. */
size_t mv_next(const char *text, size_t position);
/** Previous code-point offset in valid UTF-8, clamped to zero. */
size_t mv_prev(const char *text, size_t position);
#endif
