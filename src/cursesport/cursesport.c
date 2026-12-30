/************************************************************************
 * cursesport.c   Portability functions to enable curses applications   *
 *                     to be built on Win32 systems                     *
 * Copyright (C)  1998-2022  Ben Webb                                   *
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

#include "cursesport.h"
#include "dopewars.h"
#include <glib.h>

#ifdef CYGWIN                   /* Code for native Win32 build under Cygwin */

#define NUMATTR 10

int COLS, LINES;

static int Width, Depth;
static CHAR_INFO RealScreen[25][80], VirtualScreen[25][80];
static HANDLE hOut, hIn;
static int CurAttr = 0;
static int CurX, CurY;
static WORD Attr[NUMATTR];

void refresh(void)
{
  int y;
  COORD size, offset;
  SMALL_RECT screenpos;

  move(CurY, CurX);
  for (y = 0; y < Depth; y++) {
    if (memcmp(&RealScreen[y][0], &VirtualScreen[y][0],
               sizeof(CHAR_INFO) * Width) != 0) {
      memcpy(&RealScreen[y][0], &VirtualScreen[y][0],
             Width * sizeof(CHAR_INFO));
      size.X = Width;
      size.Y = 1;
      offset.X = offset.Y = 0;
      screenpos.Left = 0;
      screenpos.Top = y;
      screenpos.Right = Width - 1;
      screenpos.Bottom = y;
      WriteConsoleOutputW(hOut, &VirtualScreen[y][0], size,
                          offset, &screenpos);
    }
  }
}

static HANDLE WINAPI GetConHandle(TCHAR *pszName)
{
  SECURITY_ATTRIBUTES sa;

  sa.nLength = sizeof(sa);
  sa.lpSecurityDescriptor = NULL;
  sa.bInheritHandle = TRUE;
  return CreateFile(pszName, GENERIC_READ | GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE,
                    &sa, OPEN_EXISTING, (DWORD)0, (HANDLE)0);
}

SCREEN *newterm(void *a, void *b, void *c)
{
  int i;

  Width = COLS = 80;
  Depth = LINES = 25;
  CurAttr = 1 << 16;
  CurX = 0;
  CurY = 0;
  for (i = 0; i < NUMATTR; i++)
    Attr[i] = FOREGROUND_RED | FOREGROUND_BLUE | FOREGROUND_GREEN;
  hOut = GetConHandle("CONOUT$");
  hIn = GetConHandle("CONIN$");
  SetConsoleMode(hIn, 0);
  SetConsoleMode(hOut, 0);
  return NULL;
}

void start_color(void)
{
}

void init_pair(int index, WORD fg, WORD bg)
{
  if (index >= 0 && index < NUMATTR) {
    Attr[index] = 0;
    switch (fg) {
    case COLOR_MAGENTA:
      Attr[index] |= (FOREGROUND_RED + FOREGROUND_BLUE);
      break;
    case COLOR_BLUE:
      Attr[index] |= FOREGROUND_BLUE;
      break;
    case COLOR_RED:
      Attr[index] |= FOREGROUND_RED;
      break;
    case COLOR_WHITE:
      Attr[index] |= (FOREGROUND_RED + FOREGROUND_BLUE + FOREGROUND_GREEN);
      break;
    }
    switch (bg) {
    case COLOR_MAGENTA:
      Attr[index] |= (BACKGROUND_RED + BACKGROUND_BLUE);
      break;
    case COLOR_BLUE:
      Attr[index] |= BACKGROUND_BLUE;
      break;
    case COLOR_RED:
      Attr[index] |= BACKGROUND_RED;
      break;
    case COLOR_WHITE:
      Attr[index] |= (BACKGROUND_RED + BACKGROUND_BLUE + BACKGROUND_GREEN);
      break;
    }
  }
}

void cbreak(void)
{
}

void noecho(void)
{
}

void nodelay(void *a, char b)
{
}

void keypad(void *a, char b)
{
}

void curs_set(BOOL visible)
{
  CONSOLE_CURSOR_INFO ConCurInfo;

  ConCurInfo.dwSize = 10;
  ConCurInfo.bVisible = visible;
  SetConsoleCursorInfo(hOut, &ConCurInfo);
}

void endwin(void)
{
  CurAttr = 0;
  refresh();
  curs_set(1);
}

void move(int y, int x)
{
  COORD coord;

  if (x < 0 || x >= Width) {
    x = 0;
  }
  if (y < 0 || y >= Depth) {
    y = 0;
  }
  CurX = x;
  CurY = y;
  coord.X = x;
  coord.Y = y;
  SetConsoleCursorPosition(hOut, coord);
}

void attrset(int newAttr)
{
  CurAttr = newAttr;
}

void addstr(const char *str)
{
  int i;
  for (i = 0; i < strlen(str); i++)
    addch((guchar)str[i]);
}

void addch(unsigned ch_and_attr)
{
  int attr;
  unsigned int ch;
  gunichar gch;
  /* Keep track of a UTF-8-encoded character */
  static char utf8_str[4];
  static int utf8_width = 0;
  static int utf8_pos = 0;

  ch = ch_and_attr & 0xFFFF;

  if (ch > 0xFF || ch <= 0x7F) {
    /* Already Unicode (e.g. box-drawing character), or ASCII */
    utf8_pos = utf8_width = 0;
    VirtualScreen[CurY][CurX].Char.UnicodeChar = ch;
  } else if (ch & 64) {
    /* UTF-8 encoded; first byte (get the width) */
    utf8_width = ch & 16 ? 4 : ch & 32 ? 3 : 2;
    utf8_pos = 0;
    utf8_str[utf8_pos++] = ch;
    return;
  } else {
    /* UTF-8 encoded; intermediate or last byte */
    if (utf8_width < 2 || utf8_width > 4 || utf8_pos <= 0
        || utf8_pos >= utf8_width) {
      utf8_pos = utf8_width = 0;
      return;
    }
    utf8_str[utf8_pos++] = ch;
    if (utf8_pos < utf8_width) return;
    gch = g_utf8_get_char_validated(utf8_str, utf8_width);
    utf8_pos = utf8_width = 0;
    /* Windows console can only handle 2-byte Unicode */
    VirtualScreen[CurY][CurX].Char.UnicodeChar =
        (gch == (gunichar)-1 || gch == (gunichar)-2 || gch > 0xFFFF) ? '?' : gch;
  }

  attr = ch_and_attr >> 16;
  if (attr <= 0)
    attr = CurAttr >> 16;
  VirtualScreen[CurY][CurX].Attributes =
      (attr >= 0 && attr < NUMATTR) ? Attr[attr] : Attr[0];
  if (++CurX >= Width) {
    CurX = 0;
    if (++CurY >= Depth)
      CurY = 0;
  }
}

void mvaddstr(int y, int x, const char *str)
{
  move(y, x);
  addstr(str);
}

void mvaddch(int y, int x, int ch)
{
  move(y, x);
  addch(ch);
}

/* 
 * Waits for the user to press a key.
 */
gunichar bgetch(void)
{
  DWORD NumRead = 0;
  WCHAR Buffer[10] = { 0 };

  refresh();
  if (!ReadConsoleW(hIn, Buffer, 1, &NumRead, NULL) || NumRead == 0)
    return 0;
  return (int)(Buffer[0]);
}

void standout(void)
{
}

void standend(void)
{
}

#else /* Code for Unix build */

/* 
 * Calls the curses getch() function; if the key pressed is Ctrl-L
 * then automatically clears and redraws the screen, otherwise just
 * passes the key back to the calling routine.
 */
gunichar bgetch()
{
  int c;

  c = getch();
  while (c == '\f') {
    wrefresh(curscr);
    c = getch();
  }
  /* Pass on Backspace and keypad Enter as the characters they stand for:
   * curses reports them as special keys when the terminal's description
   * says so (e.g. Backspace is ^? in most Linux terminfo entries) */
  if (c == KEY_BACKSPACE) {
    return 8;
  } else if (c == KEY_ENTER) {
    return '\n';
  }
  /* Ignore other special keys (e.g arrow keys) so we don't confuse them
   * with Unicode characters */
  if (c < 0 || c > 255) {
    return 0;
  }
  /* In UTF-8 locales we may need to read multiple bytes to assemble a
     complete Unicode character */
  if (LocaleIsUTF8 && (c & 192) == 192) {   /* First UTF-8 byte */
    char utf8_str[10];
    int i, utf8_width = c & 16 ? 4 : c & 32 ? 3 : 2;
    gunichar uch;
    utf8_str[0] = (guchar)c;
    for (i = 1; i < utf8_width; ++i) {
      int nextc = getch();
      if (nextc < 0 || nextc > 255)
        return 0;
      utf8_str[i] = (guchar)nextc;
    }
    uch = g_utf8_get_char_validated(utf8_str, utf8_width);
    return (uch == (gunichar)-1 || uch == (gunichar)-2) ? 0 : uch;
  }
  return c;
}

#endif /* CYGWIN */
