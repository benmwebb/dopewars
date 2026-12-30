/************************************************************************
 * wavdata.h      Builds WAV files in memory, for testing               *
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

#ifndef __DP_TEST_WAVDATA_H__
#define __DP_TEST_WAVDATA_H__

#include <glib.h>

static void Append16(GByteArray *buf, guint v)
{
  guint8 b[2];

  b[0] = v & 0xff;
  b[1] = (v >> 8) & 0xff;
  g_byte_array_append(buf, b, 2);
}

static void Append32(GByteArray *buf, guint32 v)
{
  guint8 b[4];

  b[0] = v & 0xff;
  b[1] = (v >> 8) & 0xff;
  b[2] = (v >> 16) & 0xff;
  b[3] = (v >> 24) & 0xff;
  g_byte_array_append(buf, b, 4);
}

static void AppendTag(GByteArray *buf, const char *tag)
{
  g_byte_array_append(buf, (const guint8 *)tag, 4);
}

/* Appends a "fmt " chunk; if "extensible", the format tag is put in the
 * subformat GUID instead */
static void AppendFmt(GByteArray *buf, guint tag, guint bits, guint channels,
                      guint32 rate, gboolean extensible)
{
  guint bytes = bits / 8;

  AppendTag(buf, "fmt ");
  Append32(buf, extensible ? 40 : 16);
  Append16(buf, extensible ? 0xFFFE : tag);
  Append16(buf, channels);
  Append32(buf, rate);
  Append32(buf, rate * channels * bytes);
  Append16(buf, channels * bytes);
  Append16(buf, bits);
  if (extensible) {
    static const guint8 guidtail[14] = {
      0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00,
      0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
    };

    Append16(buf, 22);          /* Size of the extension */
    Append16(buf, bits);        /* Valid bits per sample */
    Append32(buf, 0);           /* Channel mask */
    Append16(buf, tag);         /* Start of the subformat GUID */
    g_byte_array_append(buf, guidtail, sizeof(guidtail));
  }
}

/* Appends a "data" chunk of "len" bytes of silence (for the format with
 * "bits" bits per sample) */
static void AppendData(GByteArray *buf, guint bits, gsize len)
{
  guint8 silence = (bits == 8 ? 0x80 : 0);
  gsize i;

  AppendTag(buf, "data");
  Append32(buf, (guint32)len);
  for (i = 0; i < len; i++) {
    g_byte_array_append(buf, &silence, 1);
  }
}

/* Starts a WAV file; call FinishWav once all chunks are added */
static GByteArray *StartWav(void)
{
  GByteArray *buf = g_byte_array_new();

  AppendTag(buf, "RIFF");
  Append32(buf, 0);
  AppendTag(buf, "WAVE");
  return buf;
}

/* Fills in the RIFF size */
static void FinishWav(GByteArray *buf)
{
  guint32 size = buf->len - 8;

  buf->data[4] = size & 0xff;
  buf->data[5] = (size >> 8) & 0xff;
  buf->data[6] = (size >> 16) & 0xff;
  buf->data[7] = (size >> 24) & 0xff;
}

/* A complete WAV file of "frames" frames of silence */
static GByteArray *MakeWav(guint tag, guint bits, guint channels,
                           guint32 rate, gsize frames)
{
  GByteArray *buf = StartWav();

  AppendFmt(buf, tag, bits, channels, rate, FALSE);
  AppendData(buf, bits, frames * channels * (bits / 8));
  FinishWav(buf);
  return buf;
}

#endif /* __DP_TEST_WAVDATA_H__ */
