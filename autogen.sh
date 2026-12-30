#!/bin/sh
# Run this to generate all the initial makefiles, etc., then run configure
# with any arguments given here. Set NOCONFIGURE to skip running configure.
# Needs autoconf, automake, libtool and gettext's autopoint.

set -e
test -f src/dopewars.c || {
  echo "You must run this script in the top-level dopewars directory" >&2
  exit 1
}

# autopoint copies in the gettext files for the version in configure.ac;
# force it so that changing that version replaces them
echo "+ running autopoint ..."
autopoint --force

# libtoolize and automake copy in their files (in m4/ and auxbuild/);
# force it so that they always match the installed versions, as
# libtool.m4 and ltmain.sh from different libtool releases don't mix
echo "+ running autoreconf ..."
autoreconf --force --install --verbose

# msgfmt -c rejects our own %Tde and %P format notations, so check only
# the headers and domains; po/check-cformat.sh checks the format strings
echo "+ removing msgfmt -c from po/Makefile.in.in ..."
sed 's/\$(GMSGFMT) -c /$(GMSGFMT) --check-header --check-domain /' \
  po/Makefile.in.in > po/Makefile.in.in.tmp
mv po/Makefile.in.in.tmp po/Makefile.in.in
if grep -q 'GMSGFMT) -c ' po/Makefile.in.in; then
  echo "Could not remove msgfmt -c from po/Makefile.in.in" >&2
  exit 1
fi

if test -n "$NOCONFIGURE"; then
  echo "Skipping configure; now run ./configure and make."
  exit 0
fi

echo "+ running configure $* ..."
./configure "$@"

echo
echo "Now type 'make' to compile dopewars."
