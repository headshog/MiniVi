SUBDIRS = po
ACLOCAL_AMFLAGS = -I m4
AM_CPPFLAGS = -I$(srcdir)/include
AM_CFLAGS = -std=c11 -Wall -Wextra -Wpedantic

lib_LTLIBRARIES = libminivi.la
libminivi_la_SOURCES = src/buffer.c
libminivi_la_LDFLAGS = -version-info 0:0:0 -no-undefined -export-symbols-regex '^mv_'
pkginclude_HEADERS = include/minivi.h
pkgconfigdir = $(libdir)/pkgconfig
pkgconfig_DATA = minivi.pc

bin_PROGRAMS = minivi
minivi_SOURCES = src/main.c
minivi_CPPFLAGS = $(AM_CPPFLAGS) -DLOCALEDIR=\"$(localedir)\" $(CURSES_CFLAGS)
minivi_LDADD = libminivi.la $(CURSES_LIBS) $(LIBINTL)

check_PROGRAMS = check_core
check_core_SOURCES = tests/check_core.c
check_core_CFLAGS = $(AM_CFLAGS) $(CHECK_CFLAGS)
check_core_LDADD = libminivi.la $(CHECK_LIBS)
TEST_EXTENSIONS = .py
PY_LOG_COMPILER = $(PYTHON)
TESTS = check_core tests/test_cli.py
TESTS_ENVIRONMENT = MINIVI="$(abs_builddir)/minivi"

nodist_man_MANS = minivi.1
EXTRA_DIST = README.md docs/project.dox Doxyfile.in minivi.pc.in minivi.spec .gear/rules tests/test_cli.py
CLEANFILES = mainpage.dox mainpage.dox.tmp minivi.1
all-local: doc/html/index.html minivi.1

mainpage.dox: minivi$(EXEEXT)
	LC_ALL=C LANGUAGE=C ./minivi --help-md > $@.tmp
	mv $@.tmp $@

doc/html/index.html: Doxyfile mainpage.dox $(srcdir)/src/main.c $(srcdir)/src/buffer.c $(srcdir)/include/minivi.h $(srcdir)/docs/project.dox
	$(DOXYGEN) Doxyfile

minivi.1: minivi$(EXEEXT)
	LC_ALL=C LANGUAGE=C $(HELP2MAN) --no-info --name='small UTF-8 modal text editor' --output=$@ ./minivi

install-data-local: doc/html/index.html
	$(MKDIR_P) "$(DESTDIR)$(docdir)/html"
	cp -R doc/html/. "$(DESTDIR)$(docdir)/html/"

uninstall-local:
	rm -rf "$(DESTDIR)$(docdir)/html"

clean-local:
	rm -rf doc

.DELETE_ON_ERROR:
