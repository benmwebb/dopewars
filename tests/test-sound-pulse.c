/************************************************************************
 * test-sound-pulse.c  Tests of the PulseAudio sound plugin             *
 * Copyright (C)  2026  Ben Webb                                        *
 *                Email: benwebb@users.sf.net                           *
 *                WWW: https://dopewars.sourceforge.io/                 *
 *                                                                      *
 * This program is free software; you can redistribute it and/or        *
 * modify it under the terms of the GNU General Public License          *
 * as published by the Free Software Foundation; either version 2       *
 * of the License, or (at your option) any later version.               *
 *                                                                      *
 * This program is distributed in the hope that it will be useful,      *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of       *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the        *
 * GNU General Public License for more details.                         *
 *                                                                      *
 * You should have received a copy of the GNU General Public License    *
 * along with this program; if not, write to the Free Software          *
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston,               *
 *                   MA  02111-1307, USA.                               *
 ************************************************************************/

/* Build the plugin in here, so that the tests can see how many sounds it
 * played. The tests play silence, and are skipped if there is no sound
 * server to play to. */
#include "plugins/sound_pulse.c"
#include "plugins/wavfile.c"
#include "wavdata.h"

#include <glib/gstdio.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static SoundDriver *drv;
static gchar *tmpdir;

/* Writes a WAV file of silence, returning its name */
static gchar *WriteWav(const gchar *name, guint tag, guint bits,
                       guint channels, guint32 rate, gsize frames)
{
  GByteArray *buf = MakeWav(tag, bits, channels, rate, frames);
  gchar *path = g_build_filename(tmpdir, name, NULL);

  g_assert_true(g_file_set_contents(path, (const gchar *)buf->data,
                                    buf->len, NULL));
  g_byte_array_free(buf, TRUE);
  return path;
}

/* Waits for all sounds to finish */
static void WaitForSounds(void)
{
  g_assert_true(ReapPlaybacks(g_get_monotonic_time()
                              + 10 * G_USEC_PER_SEC));
}

static void ResetCounts(void)
{
  played_ok = played_failed = 0;
}

static int CacheSize(void)
{
  int i, n = 0;

  for (i = 0; i < MAXCACHE; i++) {
    if (cache[i]) {
      n++;
    }
  }
  return n;
}

static void test_formats(void)
{
  static const struct {
    guint tag, bits, channels;
    guint32 rate;
  } formats[] = {
    { 1, 8, 1, 11025 }, { 1, 16, 2, 44100 }, { 1, 24, 1, 48000 },
    { 1, 32, 2, 8000 }, { 3, 32, 1, 22050 }
  };
  guint i;

  ResetCounts();
  drv->open();
  for (i = 0; i < G_N_ELEMENTS(formats); i++) {
    gchar *name = g_strdup_printf("format%u.wav", i);
    gchar *path = WriteWav(name, formats[i].tag, formats[i].bits,
                           formats[i].channels, formats[i].rate,
                           formats[i].rate / 20);

    drv->play(path);
    g_free(name);
    g_free(path);
  }
  drv->close();
  /* Closing waits for every sound to finish */
  g_assert_null(playbacks);
  g_assert_cmpint(played_failed, ==, 0);
  g_assert_cmpint(played_ok, ==, G_N_ELEMENTS(formats));
}

/* Each sound is loaded once, and the oldest is dropped when the cache is
 * full */
static void test_cache(void)
{
  gchar *path[MAXCACHE + 1];
  Sample *first;
  int i;

  ResetCounts();
  drv->open();
  for (i = 0; i <= MAXCACHE; i++) {
    gchar *name = g_strdup_printf("cache%d.wav", i);

    path[i] = WriteWav(name, 1, 16, 1, 8000, 80);
    g_free(name);
  }

  drv->play(path[0]);
  first = cache[0];
  g_assert_nonnull(first);
  drv->play(path[0]);
  g_assert_cmpint(CacheSize(), ==, 1);
  g_assert_true(cache[0] == first);
  WaitForSounds();
  /* Only the cache refers to it once the sounds are done */
  g_assert_cmpint(first->refcount, ==, 1);

  for (i = 1; i <= MAXCACHE; i++) {
    drv->play(path[i]);
    WaitForSounds();
  }
  g_assert_cmpint(CacheSize(), ==, MAXCACHE);
  g_assert_cmpstr(cache[0]->name, ==, path[MAXCACHE]);

  drv->close();
  g_assert_cmpint(CacheSize(), ==, 0);
  g_assert_cmpint(played_failed, ==, 0);
  g_assert_cmpint(played_ok, ==, MAXCACHE + 2);
  for (i = 0; i <= MAXCACHE; i++) {
    g_free(path[i]);
  }
}

/* Files that can't be played are ignored, and not cached */
static void test_bad_files(void)
{
  gchar *missing = g_build_filename(tmpdir, "missing.wav", NULL);
  gchar *notwav = g_build_filename(tmpdir, "notwav.wav", NULL);
  gchar *unsupported = WriteWav("adpcm.wav", 2, 16, 1, 8000, 80);

  g_assert_true(g_file_set_contents(notwav, "not a WAV file", -1, NULL));
  ResetCounts();
  drv->open();
  drv->play(missing);
  drv->play(notwav);
  drv->play(unsupported);
  g_assert_cmpint(CacheSize(), ==, 0);
  drv->close();
  g_assert_cmpint(played_ok + played_failed, ==, 0);
  g_free(missing);
  g_free(notwav);
  g_free(unsupported);
}

/* 8-bit sounds are played as 16-bit, to avoid crackles on some servers */
static void test_u8_to_s16(void)
{
  static const guchar u8[] = { 0, 127, 128, 255 };
  static const gint16 s16[] = { -32768, -256, 0, 32512 };
  GByteArray *buf = StartWav();
  gchar *path = g_build_filename(tmpdir, "u8.wav", NULL);
  Sample *sample;
  guint i;

  AppendFmt(buf, 1, 8, 1, 8000, FALSE);
  AppendTag(buf, "data");
  Append32(buf, sizeof(u8));
  g_byte_array_append(buf, u8, sizeof(u8));
  FinishWav(buf);
  g_assert_true(g_file_set_contents(path, (const gchar *)buf->data,
                                    buf->len, NULL));
  g_byte_array_free(buf, TRUE);

  sample = SampleLoad(path);
  g_assert_nonnull(sample);
  g_assert_cmpint(sample->spec.format, ==, PA_SAMPLE_S16LE);
  g_assert_cmpuint(sample->spec.channels, ==, 1);
  g_assert_cmpuint(sample->spec.rate, ==, 8000);
  g_assert_cmpuint(sample->length, ==, sizeof(s16));
  for (i = 0; i < G_N_ELEMENTS(s16); i++) {
    gint16 val = (gint16)(sample->pcm[2 * i] | (sample->pcm[2 * i + 1] << 8));

    g_assert_cmpint(val, ==, s16[i]);
  }
  SampleUnref(sample);
  g_free(path);
}

/* Only so many sounds play at once; the rest are dropped */
static void test_max_playing(void)
{
  /* Long enough to still be playing when the last is started */
  gchar *path = WriteWav("long.wav", 1, 8, 1, 8000, 8000);
  int i;

  ResetCounts();
  drv->open();
  for (i = 0; i < MAXPLAYING * 2; i++) {
    drv->play(path);
    g_assert_cmpuint(g_slist_length(playbacks), <=, MAXPLAYING);
  }
  drv->close();
  g_assert_cmpint(played_failed, ==, 0);
  g_assert_cmpint(played_ok, >=, 1);
  g_assert_cmpint(played_ok, <=, MAXPLAYING);
  g_free(path);
}

/* A server that accepts connections but never answers doesn't stop the
 * game from exiting */
static void test_stuck_server(void)
{
  struct sockaddr_un addr;
  gchar *path = WriteWav("stuck.wav", 1, 8, 1, 8000, 800);
  gchar *sockpath = g_build_filename(tmpdir, "stuck", NULL);
  gchar *server = g_strdup_printf("unix:%s", sockpath);
  int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  gint64 start, elapsed;

  g_assert_cmpint(fd, >=, 0);
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  g_assert_cmpuint(strlen(sockpath), <, sizeof(addr.sun_path));
  strcpy(addr.sun_path, sockpath);
  g_assert_cmpint(bind(fd, (struct sockaddr *)&addr, sizeof(addr)), ==, 0);
  g_assert_cmpint(listen(fd, 8), ==, 0);
  g_setenv("PULSE_SERVER", server, TRUE);

  ResetCounts();
  drv->module = GINT_TO_POINTER(1);  /* As if loaded as a plugin */
  drv->open();
  drv->play(path);
  start = g_get_monotonic_time();
  drv->close();
  elapsed = g_get_monotonic_time() - start;
  g_assert_cmpint(elapsed, >=, CLOSE_TIMEOUT);
  g_assert_cmpint(elapsed, <, CLOSE_TIMEOUT + 2 * G_USEC_PER_SEC);
  /* The thread was given up on, so the module mustn't be unloaded */
  g_assert_null(drv->module);
  g_assert_null(playbacks);
  g_assert_cmpint(played_ok + played_failed, ==, 0);

  /* Once the server goes, the thread gives up too */
  close(fd);
  g_unlink(sockpath);
  g_mutex_lock(&connect_lock);
  g_mutex_unlock(&connect_lock);

  g_unsetenv("PULSE_SERVER");
  g_free(server);
  g_free(sockpath);
  g_free(path);
}

/* TRUE if there is a sound server to play to */
static gboolean HaveServer(void)
{
  pa_sample_spec spec = { PA_SAMPLE_S16LE, 8000, 1 };
  pa_simple *conn = pa_simple_new(NULL, "dopewars-test", PA_STREAM_PLAYBACK,
                                  NULL, "probe", &spec, NULL, NULL, NULL);

  if (conn) {
    pa_simple_free(conn);
    return TRUE;
  }
  return FALSE;
}

static void RemoveTmpDir(void)
{
  const gchar *name;
  GDir *dir = g_dir_open(tmpdir, 0, NULL);

  if (dir) {
    while ((name = g_dir_read_name(dir))) {
      gchar *path = g_build_filename(tmpdir, name, NULL);

      g_unlink(path);
      g_free(path);
    }
    g_dir_close(dir);
  }
  g_rmdir(tmpdir);
  g_free(tmpdir);
}

int main(int argc, char *argv[])
{
  int ret;

  g_test_init(&argc, &argv, NULL);
  drv = sound_pulse_init();
  g_assert_cmpstr(drv->name, ==, "pulse");

  if (!HaveServer()) {
    /* CI sets this, so that the tests can't be skipped by mistake */
    if (g_getenv("DOPEWARS_TEST_REQUIRE_PULSE")) {
      g_printerr("No PulseAudio (or PipeWire) server\n");
      return 1;
    }
    g_print("Skipped: no PulseAudio (or PipeWire) server\n");
    return 77;                  /* Tells automake the test was skipped */
  }

  tmpdir = g_dir_make_tmp("dopewars-test-XXXXXX", NULL);
  g_assert_nonnull(tmpdir);

  g_test_add_func("/sound-pulse/formats", test_formats);
  g_test_add_func("/sound-pulse/cache", test_cache);
  g_test_add_func("/sound-pulse/bad-files", test_bad_files);
  g_test_add_func("/sound-pulse/u8-to-s16", test_u8_to_s16);
  g_test_add_func("/sound-pulse/max-playing", test_max_playing);
  /* Last, since it leaves a thread behind */
  g_test_add_func("/sound-pulse/stuck-server", test_stuck_server);

  ret = g_test_run();
  RemoveTmpDir();
  return ret;
}
