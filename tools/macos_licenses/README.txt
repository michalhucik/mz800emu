License files added to the macOS applications by tools/macos_app.py
====================================================================

Homebrew installs only the top-level files of a source package. For some
libraries the license that applies to the bundled library is deeper in the
source tree and is missing from the Homebrew package. Such files are kept
here, in a folder named after the Homebrew package, and copied to
Resources/licenses/<package>/ next to the files found in the package.

gettext (bundled library: libintl)
  The Homebrew package has only COPYING with the GNU GPL 3, which covers the
  gettext programs. libintl is under the GNU LGPL 2.1 or later:
    gettext-runtime/COPYING           says which part is under which license
    gettext-runtime/intl/COPYING.LIB  the text of the GNU LGPL 2.1
  Both files are unchanged copies from GNU gettext 1.0 (taken from the MSYS2
  package mingw-w64-ucrt-x86_64-gettext-runtime 1.0-1).
