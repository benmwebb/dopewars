/************************************************************************
 * wavfile.h      Header file for the WAV file parser used by sound     *
 *                plugins that have no file loading of their own        *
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

#ifndef __DP_WAVFILE_H__
#define __DP_WAVFILE_H__

#include <glib.h>

/* Sample formats; all multi-byte formats are little-endian */
typedef enum {
  WAV_U8,                       /* 8-bit unsigned integer */
  WAV_S16,                      /* 16-bit signed integer */
  WAV_S24,                      /* 24-bit signed integer, packed */
  WAV_S32,                      /* 32-bit signed integer */
  WAV_FLOAT32                   /* 32-bit IEEE float */
} WavFormat;

#define WAV_MAX_CHANNELS 32
#define WAV_MAX_RATE     384000

typedef struct {
  WavFormat format;
  guint channels;
  guint32 rate;
  const guchar *pcm;            /* Points into the data that was parsed */
  gsize length;                 /* In bytes; always a whole number of frames */
} WavInfo;

/* Parses the "len" bytes of a WAV file in "data". Returns TRUE and fills
 * in "info" if it holds some audio in a supported format. The data
 * section may be cut short (e.g. a truncated file); whatever whole frames
 * are present are used. */
gboolean WavParse(const guchar *data, gsize len, WavInfo *info);

#endif /* __DP_WAVFILE_H__ */
