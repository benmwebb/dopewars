/************************************************************************
 * test-wavfile.c  Unit tests for the WAV file parser used by sound     *
 *                 plugins                                              *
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

/* The parser is only built along with the plugins that use it, so build
 * it in here */
#include "plugins/wavfile.c"
#include "wavdata.h"

static gboolean Parse(GByteArray *buf, WavInfo *info)
{
  return WavParse(buf->data, buf->len, info);
}

static void test_formats(void)
{
  static const struct {
    guint tag, bits;
    WavFormat format;
  } formats[] = {
    { 1, 8, WAV_U8 }, { 1, 16, WAV_S16 }, { 1, 24, WAV_S24 },
    { 1, 32, WAV_S32 }, { 3, 32, WAV_FLOAT32 }
  };
  guint i, extensible;

  for (extensible = 0; extensible < 2; extensible++) {
    for (i = 0; i < G_N_ELEMENTS(formats); i++) {
      GByteArray *buf = StartWav();
      WavInfo info;
      gsize len = 10 * 2 * formats[i].bits / 8;

      AppendFmt(buf, formats[i].tag, formats[i].bits, 2, 22050, extensible);
      AppendData(buf, formats[i].bits, len);
      FinishWav(buf);
      g_assert_true(Parse(buf, &info));
      g_assert_cmpint(info.format, ==, formats[i].format);
      g_assert_cmpuint(info.channels, ==, 2);
      g_assert_cmpuint(info.rate, ==, 22050);
      g_assert_cmpuint(info.length, ==, len);
      g_assert_true(info.pcm == buf->data + buf->len - len);
      g_byte_array_free(buf, TRUE);
    }
  }
}

/* Other chunks before, between and after are skipped, including padding
 * after odd-sized ones */
static void test_other_chunks(void)
{
  GByteArray *buf = StartWav();
  WavInfo info;
  guint8 junk[3] = { 1, 2, 3 }, pad = 0;

  AppendTag(buf, "LIST");
  Append32(buf, 3);
  g_byte_array_append(buf, junk, 3);
  g_byte_array_append(buf, &pad, 1);
  AppendFmt(buf, 1, 16, 1, 8000, FALSE);
  AppendTag(buf, "fact");
  Append32(buf, 0);
  AppendData(buf, 16, 100);
  AppendTag(buf, "LIST");
  Append32(buf, 3);
  g_byte_array_append(buf, junk, 3);
  FinishWav(buf);

  g_assert_true(Parse(buf, &info));
  g_assert_cmpuint(info.length, ==, 100);
  g_byte_array_free(buf, TRUE);
}

/* A file cut short, or whose data size is too big, is played as far as
 * it goes, in whole frames */
static void test_truncated(void)
{
  GByteArray *buf = MakeWav(1, 16, 2, 8000, 100);
  WavInfo info;

  g_byte_array_set_size(buf, buf->len - 41);
  g_assert_true(Parse(buf, &info));
  g_assert_cmpuint(info.length, ==, 400 - 44);

  /* Not even one frame, after the 44-byte header */
  g_byte_array_set_size(buf, 44 + 3);
  g_assert_false(Parse(buf, &info));
  g_byte_array_free(buf, TRUE);
}

static void test_rejected(void)
{
  GByteArray *buf;
  WavInfo info;
  guint i;
  static const struct {
    guint tag, bits, channels;
    guint32 rate;
  } bad[] = {
    { 2, 16, 1, 8000 },         /* ADPCM */
    { 1, 12, 1, 8000 },         /* Odd sample size */
    { 3, 64, 1, 8000 },         /* Double */
    { 1, 16, 0, 8000 },         /* No channels */
    { 1, 16, 33, 8000 },        /* Too many channels */
    { 1, 16, 1, 0 },            /* No rate */
    { 1, 16, 1, 1000000 },      /* Rate too high */
  };

  for (i = 0; i < G_N_ELEMENTS(bad); i++) {
    buf = MakeWav(bad[i].tag, bad[i].bits, bad[i].channels, bad[i].rate, 10);
    g_assert_false(Parse(buf, &info));
    g_byte_array_free(buf, TRUE);
  }

  /* Not a WAV file at all */
  g_assert_false(WavParse((const guchar *)"", 0, &info));
  g_assert_false(WavParse(NULL, 0, &info));
  g_assert_false(WavParse((const guchar *)"RIFF\0\0\0\0AVI LIST", 16, &info));

  /* No audio */
  buf = MakeWav(1, 16, 1, 8000, 0);
  g_assert_false(Parse(buf, &info));
  g_byte_array_free(buf, TRUE);

  /* No format */
  buf = StartWav();
  AppendData(buf, 16, 100);
  FinishWav(buf);
  g_assert_false(Parse(buf, &info));
  g_byte_array_free(buf, TRUE);

  /* Format after the data */
  buf = StartWav();
  AppendData(buf, 16, 100);
  AppendFmt(buf, 1, 16, 1, 8000, FALSE);
  FinishWav(buf);
  g_assert_false(Parse(buf, &info));
  g_byte_array_free(buf, TRUE);

  /* Format chunk too short, or cut short */
  buf = StartWav();
  AppendTag(buf, "fmt ");
  Append32(buf, 14);
  Append16(buf, 1);
  Append16(buf, 1);
  Append32(buf, 8000);
  Append32(buf, 16000);
  Append16(buf, 2);
  AppendData(buf, 16, 100);
  FinishWav(buf);
  g_assert_false(Parse(buf, &info));
  g_byte_array_free(buf, TRUE);

  buf = StartWav();
  AppendFmt(buf, 1, 16, 1, 8000, FALSE);
  g_byte_array_set_size(buf, buf->len - 2);
  g_assert_false(Parse(buf, &info));
  g_byte_array_free(buf, TRUE);

  /* Extensible format without room for the subformat */
  buf = StartWav();
  AppendTag(buf, "fmt ");
  Append32(buf, 18);
  Append16(buf, 0xFFFE);
  Append16(buf, 1);
  Append32(buf, 8000);
  Append32(buf, 16000);
  Append16(buf, 2);
  Append16(buf, 16);
  Append16(buf, 0);
  AppendData(buf, 16, 100);
  FinishWav(buf);
  g_assert_false(Parse(buf, &info));
  g_byte_array_free(buf, TRUE);
}

/* Chunk sizes near the limits don't overflow when skipping chunks */
static void test_huge_chunk(void)
{
  static const guint32 sizes[] = { 0xFFFFFFFF, 0xFFFFFFFE, 0x7FFFFFFF, 1 };
  guint i;

  for (i = 0; i < G_N_ELEMENTS(sizes); i++) {
    GByteArray *buf = StartWav();
    WavInfo info;

    AppendTag(buf, "junk");
    Append32(buf, sizes[i]);
    AppendFmt(buf, 1, 16, 1, 8000, FALSE);
    AppendData(buf, 16, 100);
    FinishWav(buf);
    g_assert_false(Parse(buf, &info));

    /* A huge data chunk is cut short at the end of the file */
    g_byte_array_free(buf, TRUE);
    buf = StartWav();
    AppendFmt(buf, 1, 16, 1, 8000, FALSE);
    AppendTag(buf, "data");
    Append32(buf, sizes[i]);
    Append32(buf, 0);
    if (sizes[i] >= 2) {
      g_assert_true(Parse(buf, &info));
      g_assert_cmpuint(info.length, ==, 4);
    } else {
      g_assert_false(Parse(buf, &info));        /* Not one whole frame */
    }
    g_byte_array_free(buf, TRUE);
  }
}

/* The sounds that come with dopewars */
static void test_bundled_sounds(void)
{
  const gchar *name, *srcdir;
  gchar *sounddir;
  GDir *dir;
  guint count = 0;

  /* "make check" says where the tests' source is */
  srcdir = g_getenv("srcdir");
  sounddir = g_build_filename(srcdir ? srcdir : ".", "..", "sounds",
                              "19.5degs", NULL);
  dir = g_dir_open(sounddir, 0, NULL);
  g_assert_nonnull(dir);
  while ((name = g_dir_read_name(dir))) {
    if (g_str_has_suffix(name, ".wav")) {
      gchar *path = g_build_filename(sounddir, name, NULL), *contents;
      gsize len;
      WavInfo info;

      g_assert_true(g_file_get_contents(path, &contents, &len, NULL));
      if (!WavParse((const guchar *)contents, len, &info)) {
        g_error("could not parse %s", path);
      }
      g_free(contents);
      g_free(path);
      count++;
    }
  }
  g_dir_close(dir);
  g_free(sounddir);
  g_assert_cmpuint(count, >, 0);
}

int main(int argc, char *argv[])
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/wavfile/formats", test_formats);
  g_test_add_func("/wavfile/other-chunks", test_other_chunks);
  g_test_add_func("/wavfile/truncated", test_truncated);
  g_test_add_func("/wavfile/rejected", test_rejected);
  g_test_add_func("/wavfile/huge-chunk", test_huge_chunk);
  g_test_add_func("/wavfile/bundled-sounds", test_bundled_sounds);

  return g_test_run();
}
