/** @file main.c
 * @brief Ncurses front end and localized command-line interface.
 */
#include "config.h"
#include "minivi.h"
#include <errno.h>
#include <getopt.h>
#include <libintl.h>
#include <limits.h>
#include <locale.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wchar.h>

/** Localize a user-visible string. */
#define _(s) gettext(s)

/** Print the same help that is consumed by help2man and Doxygen. */
static void help(void)
{
    puts(_("Usage: minivi [OPTION...] [FILE]\n"
           "A small UTF-8 modal editor with a shared buffer library.\n\n"
           "Options:\n"
           "  -R, --read-only   Disable editing and saving.\n"
           "      --dump        Print FILE without opening the terminal UI.\n"
           "  -h, --help        Show help and exit.\n"
           "  -V, --version     Show version and exit.\n"
           "      --help-md     Generate the English Doxygen main page.\n\n"
           "NORMAL: h/j/k/l or arrows, 0/$, gg/G, i/a/o, x, dd, u, /text, n.\n"
           "INSERT: type text; Backspace deletes; Esc returns to NORMAL.\n"
           "COMMAND: :w [file], :q, :q!, :wq [file].\n"
           "The u key toggles one undo/redo snapshot. Buffers are limited to 10 MiB."));
}

/** Display-column width, keeping tabs aligned to eight cells. */
static size_t column_width(const char *text, size_t first, size_t last)
{
    size_t column = 0;
    for (size_t p = first; p < last; p = mv_next(text, p)) {
        wchar_t wc = L'?';
        mbstate_t state = {0};
        size_t decoded = mbrtowc(&wc, text + p, mv_next(text, p) - p, &state);
        if (decoded == (size_t)-1 || decoded == (size_t)-2) wc = L'?';
        int width = wcwidth(wc);
        column += wc == L'\t' ? 8 - column % 8 : width < 0 ? 1 : (size_t)width;
    }
    return column;
}

/** Render the visible text and mode/status lines without emitting raw controls. */
static void draw(MvBuffer *b, const char *path, int insert, int readonly,
                 const char *message, size_t *top, size_t *left)
{
    int rows, cols;
    getmaxyx(stdscr, rows, cols);
    erase();
    if (rows < 4 || cols < 16) {
        addnstr(_("Terminal too small"), cols > 0 ? cols - 1 : 0);
        refresh(); return;
    }
    const char *text = mv_text(b);
    size_t line = mv_line(b), start = mv_position(b);
    while (start && text[start - 1] != '\n') --start;
    size_t column = column_width(text, start, mv_position(b));
    if (line < *top) *top = line;
    if (line >= *top + (size_t)(rows - 2)) *top = line - (size_t)(rows - 3);
    if (column < *left) *left = column;
    if (column >= *left + (size_t)(cols - 1)) *left = column - (size_t)(cols - 2);
    size_t p = 0, skip = 0;
    while (text[p] && skip < *top) if (text[p++] == '\n') ++skip;
    for (int row = 0; row < rows - 2; ++row) {
        size_t visual = 0;
        while (text[p] && text[p] != '\n') {
            wchar_t wc = L'?';
            mbstate_t state = {0};
            size_t next = mv_next(text, p);
            size_t decoded = mbrtowc(&wc, text + p, next - p, &state);
            if (decoded == (size_t)-1 || decoded == (size_t)-2) wc = L'?';
            int width = wcwidth(wc);
            if (wc == L'\t') {
                size_t end = visual + 8 - visual % 8;
                for (; visual < end; ++visual)
                    if (visual >= *left && visual - *left < (size_t)cols)
                        mvaddch(row, (int)(visual - *left), ' ');
            } else {
                if (width < 0) { wc = L'?'; width = 1; }
                if (visual >= *left && visual - *left + (size_t)width <= (size_t)cols)
                    mvaddnwstr(row, (int)(visual - *left), &wc, 1);
                visual += (size_t)width;
            }
            p = next;
        }
        if (!text[p]) break;
        ++p;
    }
    char status[1024];
    snprintf(status, sizeof(status), "%s | %s%s%s | %zu:%zu",
             insert ? _("INSERT") : _("NORMAL"), *path ? path : _("[No name]"),
             mv_dirty(b) ? " [+]" : "", readonly ? _(" [RO]") : "", line + 1, mv_column(b) + 1);
    attron(A_REVERSE);
    mvhline(rows - 2, 0, ' ', cols);
    mvaddnstr(rows - 2, 0, status, cols - 1);
    attroff(A_REVERSE);
    mvaddnstr(rows - 1, 0, message, cols - 1);
    move((int)(line - *top), (int)(column - *left));
    refresh();
}

/** Read an editable UTF-8 command/search string on the last terminal row. */
static int prompt(char marker, char output[1024])
{
    size_t used = 0;
    output[0] = 0;
    for (;;) {
        int row = getmaxy(stdscr) - 1;
        move(row, 0); clrtoeol(); addch(marker);
        addnstr(output, getmaxx(stdscr) - 2); refresh();
        wint_t key;
        int kind = get_wch(&key);
        if (kind == ERR || key == 27) return 0;
        if (key == '\n' || key == '\r' || key == KEY_ENTER) return 1;
        if (key == KEY_BACKSPACE || key == 127 || key == 8) {
            used = mv_prev(output, used); output[used] = 0;
        } else if (kind == OK && key >= 32) {
            char encoded[MB_LEN_MAX];
            mbstate_t state = {0};
            size_t n = wcrtomb(encoded, (wchar_t)key, &state);
            if (n != (size_t)-1 && n < 1024 - used) {
                memcpy(output + used, encoded, n); used += n; output[used] = 0;
            } else beep();
        }
    }
}

/** Save first, and update the UI filename only after a successful operation. */
static int save(MvBuffer *b, char **path, const char *target, int readonly, char message[1024])
{
    if (readonly) { snprintf(message, 1024, "%s", _("Read-only mode")); return -1; }
    if (!*target) { snprintf(message, 1024, "%s", _("Use :w FILE to choose a filename")); return -1; }
    char *next = strdup(target);
    if (!next) return -1;
    if (mv_save(b, next) < 0) {
        snprintf(message, 1024, _("Cannot save: %s"), strerror(errno)); free(next); return -1;
    }
    free(*path); *path = next;
    snprintf(message, 1024, _("Saved %zu bytes"), mv_length(b));
    return 0;
}

/** Terminal event loop. The buffer library owns all editing and file operations. */
static int editor(MvBuffer *b, char **path, int readonly)
{
    int insert = 0, quit = 0;
    size_t top = 0, left = 0;
    char message[1024], search[1024] = "";
    snprintf(message, sizeof(message), "%s", _("i: insert | :w save | :q quit | / search"));
    initscr(); cbreak(); noecho(); keypad(stdscr, TRUE); set_escdelay(25);
    while (!quit) {
        draw(b, *path, insert, readonly, message, &top, &left);
        wint_t key;
        int kind = get_wch(&key), result = 0;
        if (kind == ERR) { endwin(); return EXIT_FAILURE; }
        if (kind == KEY_CODE_YES) {
            if (key == KEY_LEFT) mv_move(b, MV_LEFT);
            else if (key == KEY_RIGHT) mv_move(b, MV_RIGHT);
            else if (key == KEY_UP) mv_move(b, MV_UP);
            else if (key == KEY_DOWN) mv_move(b, MV_DOWN);
            else if (key == KEY_HOME) mv_move(b, MV_HOME);
            else if (key == KEY_END) mv_move(b, MV_END);
            else if (insert && key == KEY_BACKSPACE) result = mv_backspace(b);
            else if (insert && key == KEY_DC) result = mv_delete(b);
            else if (insert && key == KEY_ENTER) result = mv_insert(b, "\n");
        } else if (insert) {
            if (key == 27) insert = 0;
            else if (key == 127 || key == 8) result = mv_backspace(b);
            else if (key == '\r' || key == '\n') result = mv_insert(b, "\n");
            else if (key == '\t' || key >= 32) {
                char text[MB_LEN_MAX + 1];
                mbstate_t state = {0};
                size_t n = wcrtomb(text, (wchar_t)key, &state);
                if (n == (size_t)-1) result = -1;
                else { text[n] = 0; result = mv_insert(b, text); }
            }
        } else {
            switch (key) {
            case 'h': mv_move(b, MV_LEFT); break;
            case 'l': mv_move(b, MV_RIGHT); break;
            case 'j': mv_move(b, MV_DOWN); break;
            case 'k': mv_move(b, MV_UP); break;
            case '0': mv_move(b, MV_HOME); break;
            case '$': mv_move(b, MV_END); break;
            case 'G': mv_move(b, MV_LAST); break;
            case 'g': if (get_wch(&key) == OK && key == 'g') mv_move(b, MV_FIRST); break;
            case 'i': case 'a': case 'o':
                if (readonly) { snprintf(message, sizeof(message), "%s", _("Read-only mode")); break; }
                if (key == 'a' && mv_text(b)[mv_position(b)] != '\n') mv_move(b, MV_RIGHT);
                if (key == 'o') { mv_move(b, MV_END); result = mv_insert(b, "\n"); }
                if (!result) insert = 1;
                break;
            case 'x': case 'd': case 'u':
                if (readonly) { snprintf(message, sizeof(message), "%s", _("Read-only mode")); break; }
                if (key == 'u') mv_undo(b);
                else if (key == 'x') {
                    if (mv_text(b)[mv_position(b)] != '\n') result = mv_delete(b);
                } else if (get_wch(&key) == OK && key == 'd') result = mv_delete_line(b);
                break;
            case '/':
                if (!prompt('/', search)) break;
                /* fall through */
            case 'n':
                result = *search ? mv_find(b, search) : 0;
                snprintf(message, sizeof(message), "%s", result > 0 ? _("Match found") : _("Pattern not found"));
                if (result > 0) result = 0;
                break;
            case ':': {
                char command[1024];
                if (!prompt(':', command)) break;
                if (strcmp(command, "q!") == 0) quit = 1;
                else if (strcmp(command, "q") == 0) {
                    if (mv_dirty(b)) snprintf(message, sizeof(message), "%s", _("Unsaved changes; use :q! to discard"));
                    else quit = 1;
                } else if (command[0] == 'w' &&
                           (command[1] == 0 || command[1] == ' ' ||
                            (command[1] == 'q' && (command[2] == 0 || command[2] == ' ')))) {
                    int close_after = command[1] == 'q';
                    char *target = command + (close_after ? 2 : 1);
                    while (*target == ' ') ++target;
                    if (save(b, path, *target ? target : *path, readonly, message) == 0 && close_after) quit = 1;
                } else snprintf(message, sizeof(message), "%s", _("Unknown command"));
                break;
            }
            default: break;
            }
        }
        if (result < 0) snprintf(message, sizeof(message), _("Editing failed: %s"), strerror(errno));
    }
    endwin();
    return EXIT_SUCCESS;
}

/** Initialize localization and parse the noninteractive/interactive modes. */
int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    if (MB_CUR_MAX == 1) setlocale(LC_CTYPE, "C.UTF-8");
    bindtextdomain(PACKAGE, LOCALEDIR); bind_textdomain_codeset(PACKAGE, "UTF-8"); textdomain(PACKAGE);
    const struct option options[] = {
        {"read-only", no_argument, NULL, 'R'}, {"dump", no_argument, NULL, 'D'},
        {"help", no_argument, NULL, 'h'}, {"version", no_argument, NULL, 'V'},
        {"help-md", no_argument, NULL, 256}, {NULL, 0, NULL, 0}
    };
    int readonly = 0, dump = 0, key;
    opterr = 0;
    while ((key = getopt_long(argc, argv, "RhV", options, NULL)) != -1) {
        switch (key) {
        case 'R': readonly = 1; break;
        case 'D': dump = 1; break;
        case 'h': help(); return 0;
        case 'V': puts(PACKAGE_STRING); return 0;
        case 256:
            setlocale(LC_ALL, "C"); puts("/**\n@mainpage MiniVi\n@verbatim"); help();
            puts("@endverbatim\nSee @ref architecture for design and limitations.\n*/"); return 0;
        default: fputs(_("Invalid option; try --help.\n"), stderr); return 1;
        }
    }
    if (argc - optind > 1 || (dump && optind == argc)) {
        fputs(_("Expected at most one filename; --dump needs a file.\n"), stderr); return 1;
    }
    char *path = strdup(optind < argc ? argv[optind] : "");
    MvBuffer *b = mv_new();
    if (!path || !b) { free(path); mv_free(b); perror("malloc"); return 1; }
    int result = 1;
    if (*path && mv_load(b, path) < 0) fprintf(stderr, _("Cannot open %s: %s\n"), path, strerror(errno));
    else if (dump) result = fwrite(mv_text(b), 1, mv_length(b), stdout) == mv_length(b) && fflush(stdout) == 0 ? 0 : 1;
    else if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) fputs(_("Interactive mode needs a terminal.\n"), stderr);
    else result = editor(b, &path, readonly);
    mv_free(b); free(path);
    return result;
}
