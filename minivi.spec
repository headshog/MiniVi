Name:           minivi
Version:        0.1.0
Release:        alt1
Summary:        Small UTF-8 modal editor with a shared buffer library
Group:          Editors
License:        Other
Packager:       headshog <craaaaaachind@gmail.com>
Source:         %name-%version.tar.gz

BuildRequires:  gcc make glibc-devel autoconf automake libtool pkg-config
BuildRequires:  libncursesw-devel libcheck-devel gettext gettext-tools
BuildRequires:  doxygen help2man graphviz fonts-ttf-freefont python3
Requires:       libminivi0 = %version-%release

%description
MiniVi is a single-buffer modal text editor using ncursesw. It supports UTF-8,
navigation, insertion, deletion, search, one undo/redo snapshot and atomic saves.
The interface is available in English and Russian. Includes a manual and
Doxygen HTML documentation describing the project and its API.

%package -n libminivi0
Summary:        UTF-8 text buffer shared library for MiniVi
Group:          System/Libraries

%description -n libminivi0
The ABI-0 libminivi shared library implements UTF-8 validation, cursor movement,
editing, undo/redo, search, loading and saving independently of the terminal UI.

%package -n libminivi-devel
Summary:        Development files for the MiniVi buffer library
Group:          Development/C
Requires:       libminivi0 = %version-%release

%description -n libminivi-devel
Public C header, linker symlink and pkg-config metadata for libminivi.

%prep
%setup -q

%build
%autoreconf
%configure --disable-static --docdir=%_docdir/%name-%version
%make_build

%check
%make_build check

%install
%makeinstall_std
install -m 644 README.md "%buildroot%_docdir/%name-%version/README.md"
rm -f "%buildroot%_libdir/libminivi.la"

%files
%doc %_docdir/%name-%version/
%_bindir/minivi
%_datadir/locale/ru/LC_MESSAGES/minivi.mo
%_mandir/man1/minivi.1*

%files -n libminivi0
%_libdir/libminivi.so.0*

%files -n libminivi-devel
%_libdir/libminivi.so
%_libdir/pkgconfig/minivi.pc
%_includedir/minivi/

%changelog
* Tue Dec 01 2026 headshog <craaaaaachind@gmail.com> 0.1.0-alt1
- Initial modal editor, shared library, translations, tests and documentation.
- Add Gear source packaging and split runtime/development RPM packages.
