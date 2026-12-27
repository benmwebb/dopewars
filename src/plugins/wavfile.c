/************************************************************************
 * wavfile.c      WAV file parser used by sound plugins that have no    *
 *                file loading of their own                             *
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

#include <string.h>
#include "wavfile.h"

/* Format tags from the "fmt " chunk */
#define TAG_PCM        0x0001
#define TAG_FLOAT      0x0003
#define TAG_EXTENSIBLE 0xFFFE

static guint16 Read16(const guchar *p)
{
  return (guint16)(p[0] | (p[1] << 8));
}

static guint32 Read32(const guchar *p)
{
  return (guint32)p[0] | ((guint32)p[1] << 8) | ((guint32)p[2] << 16)
      | ((guint32)p[3] << 24);
}

/* Works out the sample format from a format tag and sample size */
static gboolean GetFormat(guint tag, guint bits, WavFormat *format)
{
  if (tag == TAG_PCM) {
    switch (bits) {
    case 8:
      *format = WAV_U8;
      return TRUE;
    case 16:
      *format = WAV_S16;
      return TRUE;
    case 24:
      *format = WAV_S24;
      return TRUE;
    case 32:
      *format = WAV_S32;
      return TRUE;
    }
  } else if (tag == TAG_FLOAT && bits == 32) {
    *format = WAV_FLOAT32;
    return TRUE;
  }
  return FALSE;
}

gboolean WavParse(const guchar *data, gsize len, WavInfo *info)
{
  const guchar *chunk, *end, *fmt = NULL, *pcm = NULL;
  gsize pcmlen = 0, framesize;
  guint32 size, fmtsize = 0;
  guint tag, bits;

  if (!data || len < 12 || memcmp(data, "RIFF", 4) != 0
      || memcmp(data + 8, "WAVE", 4) != 0) {
    return FALSE;
  }

  /* Ignore the RIFF size, which is often wrong, and use the real length */
  end = data + len;
  chunk = data + 12;
  while (end - chunk >= 8) {
    gsize remaining = end - chunk - 8;

    size = Read32(chunk + 4);
    if (memcmp(chunk, "fmt ", 4) == 0) {
      if (size > remaining) {
        return FALSE;
      }
      fmt = chunk + 8;
      fmtsize = size;
    } else if (memcmp(chunk, "data", 4) == 0) {
      pcm = chunk + 8;
      /* Allow the data to be cut short */
      pcmlen = MIN(size, (gsize)(end - pcm));
      break;
    }
    /* Chunks are padded to an even length */
    if (size > remaining || (size & 1) > remaining - size) {
      break;
    }
    chunk += 8 + size + (size & 1);
  }

  if (!fmt || !pcm || fmtsize < 16) {
    return FALSE;
  }

  tag = Read16(fmt);
  info->channels = Read16(fmt + 2);
  info->rate = Read32(fmt + 4);
  bits = Read16(fmt + 14);
  if (tag == TAG_EXTENSIBLE) {
    /* The real tag starts the subformat GUID */
    if (fmtsize < 40) {
      return FALSE;
    }
    tag = Read16(fmt + 24);
  }

  if (!GetFormat(tag, bits, &info->format) || info->channels == 0
      || info->channels > WAV_MAX_CHANNELS || info->rate == 0
      || info->rate > WAV_MAX_RATE) {
    return FALSE;
  }

  framesize = (gsize)(bits / 8) * info->channels;
  info->pcm = pcm;
  info->length = pcmlen - pcmlen % framesize;
  return info->length > 0;
}
