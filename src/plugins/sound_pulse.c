/************************************************************************
 * sound_pulse.c  dopewars sound system (PulseAudio driver, which also  *
 *                works with PipeWire)                                  *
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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#ifdef HAVE_PULSE
#include <string.h>
#include <pulse/simple.h>
#include <glib.h>
#include "../sound.h"
#include "wavfile.h"

/* The simple API blocks until a sound has played, so each sound is played
 * by its own thread, on its own connection to the server (which mixes
 * them). Everything else - loading and caching the sounds, and cleaning
 * up after the threads - is done by the main thread.
 *
 * The simple API also has no timeouts, so a server that stops responding
 * could leave a thread stuck forever. So closing waits only so long for
 * the sounds to finish (it is only done when dopewars exits).
 */

/* Number of sounds to keep loaded */
#define MAXCACHE 8

/* Most sounds to play at once; any more are dropped */
#define MAXPLAYING 8

/* Tries to connect to the server. Threads connect one at a time, but the
 * server may still turn some away while it's busy with the others. */
#define CONNECT_TRIES 5

/* How long closing waits for sounds to finish (in microseconds); longer
 * than any of the sounds that come with dopewars */
#define CLOSE_TIMEOUT (3 * G_USEC_PER_SEC)

typedef struct {
  int refcount;
  gchar *name;
  gchar *contents;              /* The whole file */
  pa_sample_spec spec;
  const guchar *pcm;            /* The audio, in "contents" */
  gsize length;
} Sample;

/* A sound being played by a thread */
typedef struct {
  GThread *thread;
  Sample *sample;
  gboolean done, ok;            /* Set by the thread, under done_lock */
} Playback;

static SoundDriver driver;
static Sample *cache[MAXCACHE];
static int nextcache;

/* Sounds being played (or just finished), and how many sounds played or
 * failed (so that tests can check) */
static GSList *playbacks;
static int played_ok, played_failed;

/* Threads say when they're done with done_lock and done_cond, and take
 * connect_lock to connect to the server */
static GMutex done_lock, connect_lock;
static GCond done_cond;

static void SampleUnref(Sample *sample)
{
  if (sample && --sample->refcount == 0) {
    g_free(sample->name);
    g_free(sample->contents);
    g_free(sample);
  }
}

static gboolean GetSampleFormat(WavFormat format, pa_sample_format_t *pa)
{
  switch (format) {
  case WAV_U8:
    *pa = PA_SAMPLE_U8;
    return TRUE;
  case WAV_S16:
    *pa = PA_SAMPLE_S16LE;
    return TRUE;
  case WAV_S24:
    *pa = PA_SAMPLE_S24LE;
    return TRUE;
  case WAV_S32:
    *pa = PA_SAMPLE_S32LE;
    return TRUE;
  case WAV_FLOAT32:
    *pa = PA_SAMPLE_FLOAT32LE;
    return TRUE;
  }
  return FALSE;
}

/* Converts 8-bit unsigned audio to 16-bit signed, replacing the sample's
 * contents. Some servers (e.g. PipeWire) put a crackle at the end of
 * 8-bit streams, which 16-bit streams don't get. */
static void SampleToS16(Sample *sample)
{
  gsize i;
  gint16 *pcm = g_new(gint16, sample->length);

  for (i = 0; i < sample->length; i++) {
    pcm[i] = GINT16_TO_LE((gint16)((sample->pcm[i] - 128) * 256));
  }
  g_free(sample->contents);
  sample->contents = (gchar *)pcm;
  sample->pcm = (const guchar *)pcm;
  sample->length *= 2;
  sample->spec.format = PA_SAMPLE_S16LE;
}

/* Loads the WAV file "snd", or returns NULL if it can't be played */
static Sample *SampleLoad(const gchar *snd)
{
  Sample *sample;
  WavInfo info;
  gsize len;

  sample = g_new0(Sample, 1);
  if (!g_file_get_contents(snd, &sample->contents, &len, NULL)
      || !WavParse((const guchar *)sample->contents, len, &info)
      || !GetSampleFormat(info.format, &sample->spec.format)) {
    g_free(sample->contents);
    g_free(sample);
    return NULL;
  }
  sample->spec.rate = info.rate;
  sample->spec.channels = (uint8_t)info.channels;
  if (!pa_sample_spec_valid(&sample->spec)) {
    g_free(sample->contents);
    g_free(sample);
    return NULL;
  }
  sample->refcount = 1;
  sample->name = g_strdup(snd);
  sample->pcm = info.pcm;
  sample->length = info.length;
  if (info.format == WAV_U8) {
    SampleToS16(sample);
  }
  return sample;
}

static gpointer PlayThread(gpointer data)
{
  Playback *playback = data;
  Sample *sample = playback->sample;
  pa_simple *conn = NULL;
  gboolean ok = FALSE;
  int i;

  /* Many connections at once can overwhelm the server */
  g_mutex_lock(&connect_lock);
  for (i = 0; i < CONNECT_TRIES && !conn; i++) {
    if (i > 0) {
      g_usleep(i * 20000);
    }
    conn = pa_simple_new(NULL, PACKAGE, PA_STREAM_PLAYBACK, NULL,
                         "sound effect", &sample->spec, NULL, NULL, NULL);
  }
  g_mutex_unlock(&connect_lock);

  if (conn) {
    ok = pa_simple_write(conn, sample->pcm, sample->length, NULL) == 0
        && pa_simple_drain(conn, NULL) == 0;
    pa_simple_free(conn);
  }

  g_mutex_lock(&done_lock);
  playback->ok = ok;
  playback->done = TRUE;
  g_cond_broadcast(&done_cond);
  g_mutex_unlock(&done_lock);
  return NULL;
}

/* TRUE if every thread has finished; call with done_lock held */
static gboolean AllDone(void)
{
  GSList *list;

  for (list = playbacks; list; list = g_slist_next(list)) {
    if (!((Playback *)list->data)->done) {
      return FALSE;
    }
  }
  return TRUE;
}

/* Cleans up after threads that have finished playing their sounds,
 * first waiting until "deadline" (in monotonic time) for the rest to
 * finish, if it's non-zero. Returns TRUE if all have finished. */
static gboolean ReapPlaybacks(gint64 deadline)
{
  GSList *list, *next;
  gboolean alldone;

  g_mutex_lock(&done_lock);
  while (deadline && !AllDone()
         && g_cond_wait_until(&done_cond, &done_lock, deadline)) {
  }
  alldone = AllDone();
  g_mutex_unlock(&done_lock);

  for (list = playbacks; list; list = next) {
    Playback *playback = list->data;
    gboolean done;

    next = g_slist_next(list);
    g_mutex_lock(&done_lock);
    done = playback->done;
    g_mutex_unlock(&done_lock);
    if (done) {
      g_thread_join(playback->thread);
      if (playback->ok) {
        played_ok++;
      } else {
        played_failed++;
      }
      SampleUnref(playback->sample);
      g_free(playback);
      playbacks = g_slist_delete_link(playbacks, list);
    }
  }
  return alldone;
}

static gboolean SoundOpen_Pulse(void)
{
  int i;

  for (i = 0; i < MAXCACHE; i++) {
    cache[i] = NULL;
  }
  nextcache = 0;
  return TRUE;
}

static void SoundClose_Pulse(void)
{
  int i;

  /* Let sounds finish, since this code may be unloaded once we return */
  if (!ReapPlaybacks(g_get_monotonic_time() + CLOSE_TIMEOUT)) {
    /* Give up on threads that are stuck. They still use their sounds and
     * this code, so leave both alone, and stop the module being unloaded
     * (the game is exiting anyway). */
    g_slist_free(playbacks);
    playbacks = NULL;
    driver.module = NULL;
  }

  for (i = 0; i < MAXCACHE; i++) {
    SampleUnref(cache[i]);
    cache[i] = NULL;
  }
}

static void SoundPlay_Pulse(const gchar *snd)
{
  Sample *sample = NULL;
  Playback *playback;
  int i;

  ReapPlaybacks(0);
  if (g_slist_length(playbacks) >= MAXPLAYING) {
    return;
  }

  for (i = 0; i < MAXCACHE; i++) {
    if (cache[i] && strcmp(cache[i]->name, snd) == 0) {
      sample = cache[i];
      break;
    }
  }
  if (!sample) {
    sample = SampleLoad(snd);
    if (!sample) {
      return;
    }
    SampleUnref(cache[nextcache]);
    cache[nextcache] = sample;
    nextcache = (nextcache + 1) % MAXCACHE;
  }

  playback = g_new0(Playback, 1);
  playback->sample = sample;
  playback->thread = g_thread_try_new("dopewars-sound", PlayThread,
                                      playback, NULL);
  if (playback->thread) {
    sample->refcount++;         /* Kept until the thread is reaped */
    playbacks = g_slist_prepend(playbacks, playback);
  } else {
    g_free(playback);
  }
}

SoundDriver *sound_pulse_init(void)
{
  driver.name = "pulse";
  driver.open = SoundOpen_Pulse;
  driver.close = SoundClose_Pulse;
  driver.play = SoundPlay_Pulse;
  return &driver;
}

#endif /* HAVE_PULSE */
