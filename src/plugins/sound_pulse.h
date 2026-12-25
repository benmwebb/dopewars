/************************************************************************
 * sound_pulse.h  Header file for dopewars sound system (PulseAudio     *
 *                driver)                                               *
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

#ifndef __DP_SOUND_PULSE_H__
#define __DP_SOUND_PULSE_H__

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "sound.h"

#ifdef HAVE_PULSE
SoundDriver *sound_pulse_init(void);
#endif /* HAVE_PULSE */

#endif /* __DP_SOUND_PULSE_H__ */
