/** @file buffer.c
 * @brief Transactional single-buffer editing with one undo snapshot.
 */
#include "config.h"
#include "minivi.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/** All heap strings belong to the buffer. Undo does not change the saved baseline. */
struct MvBuffer {
    char *text, *saved, *undo;
    size_t length, cursor, undo_length, undo_cursor;
};

size_t mv_next(const char *s, size_t p)
{
    unsigned char c = (unsigned char)s[p];
    return p + (c == 0 ? 0 : c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4);
}

size_t mv_prev(const char *s, size_t p)
{
    if (p) --p;
    while (p && ((unsigned char)s[p] & 0xc0) == 0x80) --p;
    return p;
}

/** Validate UTF-8, rejecting NUL, overlong encodings and surrogate code points. */
static int valid_utf8(const char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        size_t count;
        uint32_t value, minimum;
        if (c && c < 0x80) { ++i; continue; }
        if (c >= 0xc2 && c <= 0xdf) { count = 2; value = c & 31; minimum = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { count = 3; value = c & 15; minimum = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { count = 4; value = c & 7; minimum = 0x10000; }
        else return 0;
        if (count > n - i) return 0;
        for (size_t j = 1; j < count; ++j) {
            unsigned char next = (unsigned char)s[i + j];
            if ((next & 0xc0) != 0x80) return 0;
            value = (value << 6) | (next & 63);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
            return 0;
        i += count;
    }
    return 1;
}

MvBuffer *mv_new(void)
{
    MvBuffer *b = calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->text = strdup("");
    b->saved = strdup("");
    if (!b->text || !b->saved) { mv_free(b); return NULL; }
    return b;
}

void mv_free(MvBuffer *b)
{
    if (!b) return;
    free(b->text); free(b->saved); free(b->undo); free(b);
}

/** Replace a byte range. Allocate first so failure leaves text and undo intact. */
static int replace(MvBuffer *b, size_t first, size_t last, const char *s, size_t n)
{
    size_t kept = b->length - (last - first);
    if (n > MV_MAX_BYTES - kept) { errno = EFBIG; return -1; }
    char *next = malloc(kept + n + 1);
    if (!next) return -1;
    memcpy(next, b->text, first);
    memcpy(next + first, s, n);
    memcpy(next + first + n, b->text + last, b->length - last + 1);
    free(b->undo);
    b->undo = b->text;
    b->undo_length = b->length;
    b->undo_cursor = b->cursor;
    b->text = next;
    b->length = kept + n;
    b->cursor = first + n;
    return 0;
}

int mv_insert(MvBuffer *b, const char *s)
{
    size_t n = strlen(s);
    if (!valid_utf8(s, n)) { errno = EILSEQ; return -1; }
    return n ? replace(b, b->cursor, b->cursor, s, n) : 0;
}

int mv_backspace(MvBuffer *b)
{
    return b->cursor ? replace(b, mv_prev(b->text, b->cursor), b->cursor, "", 0) : 0;
}

int mv_delete(MvBuffer *b)
{
    return b->cursor < b->length ? replace(b, b->cursor, mv_next(b->text, b->cursor), "", 0) : 0;
}

/** Start of the line containing an offset. */
static size_t line_start(const char *s, size_t p)
{
    while (p && s[p - 1] != '\n') --p;
    return p;
}

/** End of the line, pointing at newline or the terminating NUL. */
static size_t line_end(const char *s, size_t p)
{
    while (s[p] && s[p] != '\n') ++p;
    return p;
}

int mv_delete_line(MvBuffer *b)
{
    size_t first = line_start(b->text, b->cursor), last = line_end(b->text, b->cursor);
    if (last < b->length) ++last;
    else if (first) --first;
    return first == last ? 0 : replace(b, first, last, "", 0);
}

int mv_undo(MvBuffer *b)
{
    if (!b->undo) return 0;
    char *text = b->text;
    size_t length = b->length, cursor = b->cursor;
    b->text = b->undo; b->length = b->undo_length; b->cursor = b->undo_cursor;
    b->undo = text; b->undo_length = length; b->undo_cursor = cursor;
    return 1;
}

void mv_move(MvBuffer *b, MvMotion motion)
{
    size_t p = b->cursor, column = mv_column(b);
    switch (motion) {
    case MV_LEFT: p = mv_prev(b->text, p); break;
    case MV_RIGHT: p = mv_next(b->text, p); break;
    case MV_HOME: p = line_start(b->text, p); break;
    case MV_END: p = line_end(b->text, p); break;
    case MV_FIRST: p = 0; break;
    case MV_LAST: p = b->length; break;
    case MV_UP:
        p = line_start(b->text, p);
        if (!p) return;
        p = line_start(b->text, p - 1);
        while (column-- && b->text[p] && b->text[p] != '\n') p = mv_next(b->text, p);
        break;
    case MV_DOWN:
        p = line_end(b->text, p);
        if (!b->text[p]) return;
        ++p;
        while (column-- && b->text[p] && b->text[p] != '\n') p = mv_next(b->text, p);
        break;
    }
    b->cursor = p;
}

int mv_find(MvBuffer *b, const char *needle)
{
    size_t n = strlen(needle);
    if (!n || !valid_utf8(needle, n)) { errno = EINVAL; return -1; }
    size_t start = b->cursor < b->length ? mv_next(b->text, b->cursor) : 0;
    const char *match = strstr(b->text + start, needle);
    if (!match) match = strstr(b->text, needle);
    if (!match) return 0;
    b->cursor = (size_t)(match - b->text);
    return 1;
}

int mv_load(MvBuffer *b, const char *path)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0 && errno != ENOENT) return -1;
    char *text = malloc(1);
    size_t length = 0;
    if (!text) { if (fd >= 0) close(fd); return -1; }
    text[0] = 0;
    if (fd >= 0) {
        struct stat st;
        if (fstat(fd, &st) < 0) goto fail;
        if (!S_ISREG(st.st_mode)) { errno = EINVAL; goto fail; }
        char block[8192];
        for (;;) {
            ssize_t n = read(fd, block, sizeof(block));
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) goto fail;
            if (!n) break;
            if ((size_t)n > MV_MAX_BYTES - length) { errno = EFBIG; goto fail; }
            char *grown = realloc(text, length + (size_t)n + 1);
            if (!grown) goto fail;
            text = grown;
            memcpy(text + length, block, (size_t)n);
            length += (size_t)n;
            text[length] = 0;
        }
        int status = close(fd);
        fd = -1;
        if (status < 0) goto fail;
    }
    if (!valid_utf8(text, length)) { errno = EILSEQ; goto fail; }
    char *saved = strdup(text);
    if (!saved) goto fail;
    free(b->text); free(b->saved); free(b->undo);
    b->text = text; b->saved = saved; b->undo = NULL;
    b->length = length; b->cursor = 0;
    return 0;
fail: {
    int error = errno;
    if (fd >= 0) close(fd);
    free(text); errno = error; return -1;
}
}

int mv_save(MvBuffer *b, const char *path)
{
    if (!*path) { errno = EINVAL; return -1; }
    struct stat st;
    mode_t mode = 0600;
    if (lstat(path, &st) == 0) {
        if (!S_ISREG(st.st_mode)) { errno = EINVAL; return -1; }
        mode = st.st_mode & 0777;
    } else if (errno != ENOENT) return -1;
    size_t n = strlen(path);
    if (n > SIZE_MAX - 16) { errno = ENAMETOOLONG; return -1; }
    char *temporary = malloc(n + 16), *saved = strdup(b->text);
    if (!temporary || !saved) { free(temporary); free(saved); return -1; }
    memcpy(temporary, path, n);
    strcpy(temporary + n, ".tmp.XXXXXX");
    int fd = mkstemp(temporary);
    if (fd < 0) { free(temporary); free(saved); return -1; }
    if (fchmod(fd, mode) < 0) goto fail;
    size_t done = 0;
    while (done < b->length) {
        ssize_t written = write(fd, b->text + done, b->length - done);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) { if (!written) errno = EIO; goto fail; }
        done += (size_t)written;
    }
    if (fsync(fd) < 0) goto fail;
    int status = close(fd);
    fd = -1;
    if (status < 0 || rename(temporary, path) < 0) goto fail;
    free(b->saved); b->saved = saved;
    free(temporary);
    return 0;
fail: {
    int error = errno;
    if (fd >= 0) close(fd);
    unlink(temporary); free(temporary); free(saved); errno = error; return -1;
}
}

const char *mv_text(const MvBuffer *b) { return b->text; }
size_t mv_length(const MvBuffer *b) { return b->length; }
size_t mv_position(const MvBuffer *b) { return b->cursor; }
int mv_dirty(const MvBuffer *b) { return strcmp(b->text, b->saved) != 0; }
size_t mv_line(const MvBuffer *b)
{
    size_t line = 0;
    for (size_t i = 0; i < b->cursor; ++i) line += b->text[i] == '\n';
    return line;
}
size_t mv_column(const MvBuffer *b)
{
    size_t column = 0;
    for (size_t i = line_start(b->text, b->cursor); i < b->cursor; i = mv_next(b->text, i)) ++column;
    return column;
}
