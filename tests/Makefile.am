# Unit tests for the game code, built and run by "make check". Each test
# program uses the GLib testing framework and links against the game
# code in src/libdopewars.a.
TESTS = test-message test-serverside test-tstring test-wavfile
if PULSE
TESTS += test-sound-pulse
endif
check_PROGRAMS = ${TESTS}

COMMON = common.c common.h
test_message_SOURCES = test-message.c ${COMMON}
test_serverside_SOURCES = test-serverside.c ${COMMON}
test_tstring_SOURCES = test-tstring.c ${COMMON}

# These build the sound plugin code they test themselves, so don't need
# the game code
test_wavfile_SOURCES = test-wavfile.c wavdata.h
test_wavfile_LDADD = @GLIB_LIBS@
test_sound_pulse_SOURCES = test-sound-pulse.c wavdata.h
test_sound_pulse_CPPFLAGS = ${AM_CPPFLAGS} @PULSE_CFLAGS@
test_sound_pulse_LDADD = @PULSE_LIBS@ @GLIB_LIBS@

AM_CPPFLAGS = -I${top_srcdir}/src -I${top_builddir}/src \
              @GLIB_CFLAGS@ @GTK_CFLAGS@ @LIBCURL_CPPFLAGS@

# The library is listed twice because the GUI server code in it uses
# gtkport, which in turn uses the library.
DOPEWARSLIB = ${top_builddir}/src/libdopewars.a
LDADD = @PLUGOBJS@ ${DOPEWARSLIB} @GTKPORTLIB@ ${DOPEWARSLIB} \
        @GTK_LIBS@ @LTLIBINTL@ @PLUGLIBS@ @GLIB_LIBS@ @LIBCURL@
# Link without libtool, which would drop the repeated library
LINK = ${CCLD} ${AM_CFLAGS} ${CFLAGS} ${AM_LDFLAGS} ${LDFLAGS} -o $@
if APPLE
AM_LDFLAGS = -framework AppKit
endif

# End-to-end tests of the server and clients, in e2e/. These need Python 3
# and pytest (plus pyte, and on Unix pexpect, for the curses client tests,
# which are skipped without them), so aren't run by "make check"; run
# "make check-e2e" instead. The GUI client tests need a
# build with --enable-test-hooks, and a display. Extra pytest arguments
# can be given in PYTEST_ARGS.
#
# To save time, the curses client tests (which mostly wait for the client)
# can be shared between several pytest runs at once, by setting
# CURSES_JOBS to the number of runs. These run first, on their own (each
# run's output is shown once they have all finished); the rest of the tests
# then run one at a time as usual. (pytest-xdist isn't used for this, as it
# runs tests in a process with threads, which isn't safe for pexpect to
# fork.)
PYTEST = python3 -m pytest
CURSES_JOBS =
E2E_CURSES_TESTS = test_curses.py test_curses_fake.py test_curses_meta.py
E2E_NOT_CURSES = --ignore=test_curses.py --ignore=test_curses_fake.py \
                 --ignore=test_curses_meta.py
E2E_FILES = e2e/conftest.py e2e/cursesclient.py e2e/dopeproto.py \
            e2e/fakeserver.py e2e/guiclient.py e2e/pytest.ini \
            e2e/terminal.py e2e/test_admin.py e2e/test_ai.py \
            e2e/test_ai_client.py e2e/test_curses.py \
            e2e/test_curses_fake.py e2e/test_curses_meta.py \
            e2e/test_gui.py e2e/test_gui_fake.py e2e/test_hostile.py \
            e2e/test_newgame.py e2e/test_options.py e2e/test_players.py \
            e2e/test_terminal.py e2e/test_trading.py
EXTRA_DIST = ${E2E_FILES}

# (When the curses tests run separately, all tests run even if some fail,
# and a run left with no tests, such as by -k, isn't an error.)
check-e2e:
	cd ${srcdir}/e2e && \
	  export DOPEWARS_BINARY=${abs_top_builddir}/src/dopewars${EXEEXT} && \
	  if test -z "${CURSES_JOBS}"; then \
	    ${PYTEST} ${PYTEST_ARGS}; \
	  else \
	    status=0; pids=; i=1; \
	    while test $$i -le ${CURSES_JOBS}; do \
	      ${PYTEST} ${PYTEST_ARGS} -p no:cacheprovider \
	        --shard=$$i/${CURSES_JOBS} \
	        ${E2E_CURSES_TESTS} > ${abs_builddir}/e2e-curses-$$i.log 2>&1 & \
	      pids="$$pids $$!"; i=`expr $$i + 1`; \
	    done; \
	    i=1; \
	    for pid in $$pids; do \
	      wait $$pid || { s=$$?; test $$s -eq 5 || status=$$s; }; \
	      echo "=== curses tests, run $$i of ${CURSES_JOBS}"; \
	      cat ${abs_builddir}/e2e-curses-$$i.log; \
	      rm -f ${abs_builddir}/e2e-curses-$$i.log; \
	      i=`expr $$i + 1`; \
	    done; \
	    ${PYTEST} ${PYTEST_ARGS} ${E2E_NOT_CURSES} \
	      || { s=$$?; test $$s -eq 5 || status=$$s; }; \
	    exit $$status; \
	  fi

.PHONY: check-e2e
