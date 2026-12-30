#!/bin/bash

# Check all translations for broken printf format strings

# Usually this is done by msgfmt, but it chokes on our %Tde and %P notations,
# so we disable it in the Makefile (see autogen.sh).

# This simple script temporarily replaces each %Tde with %s and each %P
# with %d, so that msgfmt can be run. It must be run in a configured po
# directory, and exits nonzero if any translation fails the check.

POFILES=$(grep '^POFILES =' Makefile|cut -d= -f2)
if test -z "${POFILES}"; then
  echo "No POFILES found; run this in a configured po directory" >&2
  exit 1
fi

status=0
for po in ${POFILES}; do
  # LC_ALL=C so that . matches any byte, whatever the locale
  LC_ALL=C sed -E -e 's/%(([0-9]+\$)?-?[0-9]*)[tT]../((t)%\1s/g' \
                  -e 's/%(([0-9]+\$)?-?[0-9]*)P/(P)%\1d/g' < ${po} > ${po}.tmp
  if msgfmt -c --statistics --verbose -o /dev/null ${po}.tmp; then
    rm -f ${po}.tmp
  else
    echo "${po}: format string check failed (see ${po}.tmp)" >&2
    status=1
  fi
done
exit ${status}
