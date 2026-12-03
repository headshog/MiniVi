#include "config.h"
#include "minivi.h"
#include <check.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static MvBuffer *b;
static char directory[128], path[160], linkpath[160], fifo[160];
static void setup(void)
{
    b = mv_new(); ck_assert_ptr_nonnull(b);
    strcpy(directory, "/tmp/minivi-check-XXXXXX");
    ck_assert_ptr_nonnull(mkdtemp(directory));
    snprintf(path, sizeof(path), "%s/file", directory);
    snprintf(linkpath, sizeof(linkpath), "%s/link", directory);
    snprintf(fifo, sizeof(fifo), "%s/fifo", directory);
}
static void teardown(void)
{
    mv_free(b); unlink(path); unlink(linkpath); unlink(fifo); rmdir(directory);
}
static void file_contents(const char *text, size_t n)
{
    FILE *f = fopen(path, "wb"); ck_assert_ptr_nonnull(f);
    ck_assert_uint_eq(fwrite(text, 1, n, f), n); ck_assert_int_eq(fclose(f), 0);
}

START_TEST(empty)
{
    ck_assert_str_eq(mv_text(b), ""); ck_assert(!mv_dirty(b));
    ck_assert_uint_eq(mv_length(b), 0); ck_assert_int_eq(mv_undo(b), 0);
    ck_assert_int_eq(mv_delete(b), 0); ck_assert_int_eq(mv_backspace(b), 0);
    ck_assert_int_eq(mv_delete_line(b), 0);
    for (int i = MV_LEFT; i <= MV_LAST; ++i) mv_move(b, (MvMotion)i);
    ck_assert_uint_eq(mv_position(b), 0);
} END_TEST

START_TEST(unicode_edit)
{
    ck_assert_int_eq(mv_insert(b, "А🙂x"), 0); ck_assert_uint_eq(mv_length(b), 7);
    ck_assert_uint_eq(mv_column(b), 3);
    ck_assert_int_eq(mv_backspace(b), 0); ck_assert_str_eq(mv_text(b), "А🙂");
    ck_assert_int_eq(mv_backspace(b), 0); ck_assert_str_eq(mv_text(b), "А");
    ck_assert_int_eq(mv_undo(b), 1); ck_assert_str_eq(mv_text(b), "А🙂");
    mv_move(b, MV_LEFT); ck_assert_uint_eq(mv_position(b), 2);
    ck_assert_int_eq(mv_delete(b), 0); ck_assert_str_eq(mv_text(b), "А");
    ck_assert_uint_eq(mv_column(b), 1);
} END_TEST

START_TEST(motions)
{
    ck_assert_int_eq(mv_insert(b, "ab\nx\nlong"), 0);
    ck_assert_uint_eq(mv_line(b), 2); ck_assert_uint_eq(mv_column(b), 4);
    mv_move(b, MV_UP); ck_assert_uint_eq(mv_line(b), 1); ck_assert_uint_eq(mv_column(b), 1);
    mv_move(b, MV_UP); ck_assert_uint_eq(mv_line(b), 0); ck_assert_uint_eq(mv_column(b), 1);
    mv_move(b, MV_HOME); ck_assert_uint_eq(mv_position(b), 0);
    mv_move(b, MV_DOWN); ck_assert_uint_eq(mv_position(b), 3);
    mv_move(b, MV_END); ck_assert_uint_eq(mv_position(b), 4);
    mv_move(b, MV_DOWN); ck_assert_uint_eq(mv_position(b), 6);
    mv_move(b, MV_LAST); ck_assert_uint_eq(mv_position(b), 9);
    mv_move(b, MV_FIRST); ck_assert_uint_eq(mv_position(b), 0);
} END_TEST

START_TEST(lines_and_join)
{
    ck_assert_int_eq(mv_insert(b, "a\nb\nc"), 0);
    ck_assert_int_eq(mv_delete_line(b), 0); ck_assert_str_eq(mv_text(b), "a\nb");
    mv_move(b, MV_FIRST); ck_assert_int_eq(mv_delete_line(b), 0); ck_assert_str_eq(mv_text(b), "b");
    ck_assert_int_eq(mv_delete_line(b), 0); ck_assert_str_eq(mv_text(b), "");
    ck_assert_int_eq(mv_insert(b, "a\nb"), 0);
    mv_move(b, MV_HOME); ck_assert_int_eq(mv_backspace(b), 0);
    ck_assert_str_eq(mv_text(b), "ab"); ck_assert_uint_eq(mv_position(b), 1);
} END_TEST

START_TEST(search_wrap)
{
    ck_assert_int_eq(mv_insert(b, "one два one"), 0);
    ck_assert_int_eq(mv_find(b, "one"), 1); ck_assert_uint_eq(mv_position(b), 0);
    ck_assert_int_eq(mv_find(b, "one"), 1); ck_assert_uint_eq(mv_position(b), 11);
    ck_assert_int_eq(mv_find(b, "два"), 1); ck_assert_uint_eq(mv_position(b), 4);
    ck_assert_int_eq(mv_find(b, "absent"), 0); ck_assert_uint_eq(mv_position(b), 4);
    ck_assert_int_eq(mv_find(b, ""), -1);
} END_TEST

START_TEST(save_and_undo)
{
    ck_assert_int_eq(mv_insert(b, "first"), 0); ck_assert(mv_dirty(b));
    ck_assert_int_eq(mv_save(b, path), 0); ck_assert(!mv_dirty(b));
    ck_assert_int_eq(mv_insert(b, " second"), 0); ck_assert(mv_dirty(b));
    ck_assert(mv_undo(b)); ck_assert_str_eq(mv_text(b), "first"); ck_assert(!mv_dirty(b));
    ck_assert(mv_undo(b)); ck_assert(mv_dirty(b));
    ck_assert_int_eq(mv_save(b, path), 0); ck_assert(!mv_dirty(b));
    ck_assert(mv_undo(b)); ck_assert(mv_dirty(b));
    ck_assert_int_eq(mv_load(b, path), 0); ck_assert_str_eq(mv_text(b), "first second");
    ck_assert(!mv_dirty(b)); ck_assert_int_eq(mv_undo(b), 0);
    struct stat st; ck_assert_int_eq(stat(path, &st), 0); ck_assert_uint_eq(st.st_mode & 0777, 0600);
    ck_assert_int_eq(chmod(path, 0640), 0); ck_assert_int_eq(mv_save(b, path), 0);
    ck_assert_int_eq(stat(path, &st), 0); ck_assert_uint_eq(st.st_mode & 0777, 0640);
} END_TEST

START_TEST(missing_and_empty)
{
    ck_assert_int_eq(mv_load(b, path), 0); ck_assert_str_eq(mv_text(b), "");
    file_contents("", 0); ck_assert_int_eq(mv_load(b, path), 0);
    ck_assert_int_eq(mv_save(b, path), 0); ck_assert(!mv_dirty(b));
} END_TEST

START_TEST(invalid_utf8)
{
    const char *bad[] = {"\xc0\xaf", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xe2\x82"};
    ck_assert_int_eq(mv_insert(b, "safe"), 0);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        ck_assert_int_eq(mv_insert(b, bad[i]), -1); ck_assert_int_eq(errno, EILSEQ);
        file_contents(bad[i], strlen(bad[i])); ck_assert_int_eq(mv_load(b, path), -1);
        ck_assert_str_eq(mv_text(b), "safe");
    }
    file_contents("a\0b", 3); ck_assert_int_eq(mv_load(b, path), -1);
    ck_assert_str_eq(mv_text(b), "safe");
} END_TEST

START_TEST(file_errors)
{
    file_contents("original", 8); ck_assert_int_eq(symlink(path, linkpath), 0);
    ck_assert_int_eq(mv_insert(b, "edited"), 0);
    ck_assert_int_eq(mv_load(b, linkpath), -1); ck_assert_int_eq(mv_save(b, linkpath), -1);
    ck_assert_int_eq(mv_load(b, directory), -1); ck_assert_int_eq(mv_save(b, directory), -1);
    ck_assert_int_eq(mkfifo(fifo, 0600), 0); ck_assert_int_eq(mv_load(b, fifo), -1);
    char missing[200]; snprintf(missing, sizeof(missing), "%s/missing/file", directory);
    ck_assert_int_eq(mv_save(b, missing), -1); ck_assert(mv_dirty(b));
    ck_assert_str_eq(mv_text(b), "edited");
    ck_assert_int_eq(mv_load(b, path), 0); ck_assert_str_eq(mv_text(b), "original");
} END_TEST

START_TEST(size_limit)
{
    char *large = malloc(MV_MAX_BYTES + 1); ck_assert_ptr_nonnull(large);
    memset(large, 'x', MV_MAX_BYTES); large[MV_MAX_BYTES] = 0;
    ck_assert_int_eq(mv_insert(b, large), 0); free(large);
    ck_assert_int_eq(mv_insert(b, "x"), -1); ck_assert_int_eq(errno, EFBIG);
    ck_assert_uint_eq(mv_length(b), MV_MAX_BYTES);
    int fd = open(path, O_CREAT | O_WRONLY, 0600); ck_assert_int_ge(fd, 0);
    ck_assert_int_eq(ftruncate(fd, MV_MAX_BYTES + 1), 0); close(fd);
    ck_assert_int_eq(mv_load(b, path), -1); ck_assert_int_eq(errno, EFBIG);
    ck_assert_uint_eq(mv_length(b), MV_MAX_BYTES);
} END_TEST

int main(void)
{
    Suite *s = suite_create("libminivi"); TCase *tc = tcase_create("buffer");
    tcase_add_checked_fixture(tc, setup, teardown); tcase_set_timeout(tc, 20);
    tcase_add_test(tc, empty); tcase_add_test(tc, unicode_edit); tcase_add_test(tc, motions);
    tcase_add_test(tc, lines_and_join); tcase_add_test(tc, search_wrap); tcase_add_test(tc, save_and_undo);
    tcase_add_test(tc, missing_and_empty); tcase_add_test(tc, invalid_utf8);
    tcase_add_test(tc, file_errors); tcase_add_test(tc, size_limit);
    suite_add_tcase(s, tc); SRunner *runner = srunner_create(s);
    srunner_set_fork_status(runner, CK_NOFORK); srunner_run_all(runner, CK_VERBOSE);
    int failed = srunner_ntests_failed(runner); srunner_free(runner);
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
