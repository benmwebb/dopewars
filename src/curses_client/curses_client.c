/************************************************************************
 * curses_client.c  dopewars client using the (n)curses console library *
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

#include <string.h>
#include <stdlib.h>
#include <sys/types.h>
#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif
#include <ctype.h>
#include <signal.h>
#include <assert.h>
#include <errno.h>
#include <glib.h>
#include "configfile.h"
#include "curses_client.h"
#include "cursesport/cursesport.h"
#include "dopewars.h"
#include "message.h"
#include "nls.h"
#include "serverside.h"
#include "sound.h"
#include "tstring.h"

static int ResizedFlag;
static SCREEN *cur_screen;

#define PromptAttr   (COLOR_PAIR(1))
#define TextAttr     (COLOR_PAIR(2))
#define LocationAttr (COLOR_PAIR(3)|A_BOLD)
#define TitleAttr    (COLOR_PAIR(4))
#define StatsAttr    (COLOR_PAIR(5))
#define DebtAttr     (COLOR_PAIR(6))

/* Current size of the screen */
static int Width, Depth;

/* Maximum number of messages to store (for scrollback etc.) */
const static int MaxMessages = 1000;

/* Maximum number of keys that GetKey() accepts */
#define MAX_GET_KEY 30

#ifdef NETWORKING
/* Data waiting to be sent to/read from the metaserver */
static CurlConnection MetaConn;

static enum {
  CM_SERVER, CM_PROMPT, CM_META, CM_SINGLE
} ConnectMethod = CM_SERVER;
#endif

static gboolean CanFire = FALSE, RunHere = FALSE;
static FightPoint fp;

/* Function definitions; make them static so as not to clash with
 * functions of the same name in different clients */
static void display_intro(void);
static void ResizeHandle(int sig);
static void CheckForResize(Player *Play);
static int GetKey(const char *orig_allowed, gboolean AllowOther,
                  gboolean PrintAllowed, gboolean ExpandOut);
static void clear_bottom(void), clear_screen(void);
static void clear_line(int line), clear_exceptfor(int skip);
static void nice_wait(void);
static void DisplayFightMessage(Player *Play, char *text);
static void DisplaySpyReports(char *Data, Player *From, Player *To);
static void display_message(const char *buf);
static void print_location(char *text);
static void print_status(Player *Play, gboolean DispDrug);
static char *nice_input(char *prompt, int sy, int sx, gboolean digitsonly,
                        char *displaystr, char passwdchar);
static Player *ListPlayers(Player *Play, gboolean Select, char *Prompt);
static void HandleClientMessage(char *buf, Player *Play);
static void PrintMessage(const gchar *text);
static void GunShop(Player *Play);
static void LoanShark(Player *Play);
static void Bank(Player *Play);
static void PrepareHighScoreScreen(void);
static void PrintHighScore(char *Data);
static void scroll_msg_area_up(void);
static void scroll_msg_area_down(void);


#ifdef NETWORKING
static void SocksAuthFunc(NetworkBuffer *netbuf, gpointer data);
#endif

static DispMode DisplayMode;
static gboolean QuitRequest, WantColor = TRUE, WantNetwork = TRUE;

/* 
 * Initializes the curses library for accessing the screen.
 */
static void start_curses(void)
{
  cur_screen = newterm(NULL, stdout, stdin);
  if (WantColor) {
    start_color();
    init_pair(1, COLOR_MAGENTA, COLOR_WHITE);
    init_pair(2, COLOR_BLACK, COLOR_WHITE);
    init_pair(3, COLOR_BLACK, COLOR_WHITE);
    init_pair(4, COLOR_BLUE, COLOR_WHITE);
    init_pair(5, COLOR_WHITE, COLOR_BLUE);
    init_pair(6, COLOR_RED, COLOR_WHITE);
  }
  cbreak();
  noecho();
  nodelay(stdscr, FALSE);
  keypad(stdscr, TRUE);
  curs_set(0);
}

/* 
 * Shuts down the curses screen library.
 */
static void end_curses(void)
{
  keypad(stdscr, FALSE);
  curs_set(1);
  erase();
  refresh();
  endwin();
}

/* 
 * Handles a SIGWINCH signal, which is sent to indicate that the
 * size of the curses screen has changed.
 */
void ResizeHandle(int sig)
{
  ResizedFlag = 1;
}

/*
 * Returns the topmost row of the message area
 */
static int get_msg_area_top(void)
{
  return 10;
}

static int get_separator_line(void)
{
  if (!Network) {
    return 14;
  } else if (Depth <= 20) {
    return 11;
  } else if (Depth <= 24) {
    return Depth - 9;
  } else {
    return 11 + (Depth - 20) * 2 / 3;
  }
}

/*
 * Returns the bottommost row of the message area
 */
static int get_msg_area_bottom(void)
{
  return get_separator_line() - 1;
}

static int get_ui_area_top(void)
{
  return get_separator_line() + (Network ? 1 : 2);
}

static int get_ui_area_bottom(void)
{
  return Depth - 1;
}

static int get_prompt_line(void)
{
  return Depth - 2;
}

/* 
 * Checks to see if the curses window needs to be resized - i.e. if a
 * SIGWINCH signal has been received.
 */
void CheckForResize(Player *Play)
{
#ifdef CYGWIN
  int sigset;
#else
  sigset_t sigset;
#endif

  sigemptyset(&sigset);
  sigaddset(&sigset, SIGWINCH);
  sigprocmask(SIG_BLOCK, &sigset, NULL);
  if (ResizedFlag) {
    ResizedFlag = 0;
    end_curses();
    start_curses();
    Width = COLS;
    Depth = LINES;
    attrset(TextAttr);
    clear_screen();
    display_message("");
    DisplayFightMessage(Play, "");
    print_status(Play, TRUE);
  }
  sigprocmask(SIG_UNBLOCK, &sigset, NULL);
}

static void LogMessage(const gchar *log_domain, GLogLevelFlags log_level,
                       const gchar *message, gpointer user_data)
{
  attrset(TextAttr);
  clear_bottom();
  PrintMessage(message);
  nice_wait();
  attrset(TextAttr);
  clear_bottom();
}

/* Return length of string in characters (not bytes, like strlen) */
static int strcharlen(const char *str)
{
  return LocaleIsUTF8 ? g_utf8_strlen(str, -1) : strlen(str);
}

/* Displays a string right-aligned at the given position (the last character
   in the string will be at the given row and column)
 */
static void mvaddrightstr(int row, int col, const gchar *str)
{
  int len = strcharlen(str);
  mvaddstr(row, MAX(col - len + 1, 0), str);
}

/* Append len spaces to the end of text */
static void g_string_pad(GString *text, int len)
{
  int curlen;

  if (len <= 0)
    return;
  curlen = text->len;
  g_string_set_size(text, curlen + len);
  memset(text->str + curlen, ' ', len);
}

/* Make the string the given number of characters, either by adding spaces
   to the end, or by truncating it */
static void g_string_pad_or_truncate_to_charlen(GString *text, int len)
{
  int curlen = strcharlen(text->str);
  if (len < 0) {
    return;
  }
  if (curlen < len) {
    g_string_pad(text, len - curlen);
  } else if (curlen > len) {
    if (LocaleIsUTF8) {
      /* Convert from number of characters to bytes */
      len = g_utf8_offset_to_pointer(text->str, len) - text->str;
    }
    g_string_truncate(text, len);
  }
}

/*
 * Displays a string, horizontally centred on the given row
 */
static void mvaddcentstr(const int row, const gchar *str)
{
  guint col, len;

  len = strcharlen(str);
  col = (len > (guint)Width ? 0 : ((guint)Width - len) / 2);
  mvaddstr(row, col, str);
}

/*
 * Displays a string at the given coordinates and with the given
 * attributes. If the string is longer than "wid" characters, it is truncated,
 * and if shorter, it is padded with spaces.
 */
static void mvaddfixwidstr(const int row, const int col, const int wid,
                           const gchar *str, const int attrs)
{
  int strwidch = str ? strcharlen(str) : 0;
  int i, strwidbyte;

  strwidch = MIN(strwidch, wid);
  if (LocaleIsUTF8) {
    strwidbyte = g_utf8_offset_to_pointer(str, strwidch) - str;
  } else {
    strwidbyte = strwidch;
  }

  move(row, col);
  for (i = 0; i < strwidbyte; ++i) {
    addch((guchar)str[i] | attrs);
  }
  for (i = strwidch; i < wid; ++i) {
    addch((guchar)' ' | attrs);
  }
}

/* 
 * Displays a dopewars introduction screen.
 */
void display_intro(void)
{
  const gchar *translation = N_("English Translation           Ben Webb");
  GString *text;

  attrset(TextAttr);
  clear_screen();
  attrset(TitleAttr);

  /* Curses client introduction screen */
  text = g_string_new(_("D O P E W A R S"));
  mvaddcentstr(0, text->str);

  attrset(TextAttr);

  mvaddcentstr(2, _("Based on John E. Dell's old Drug Wars game, dopewars "
                    "is a simulation of an"));
  mvaddcentstr(3, _("imaginary drug market.  dopewars is an All-American "
                    "game which features"));
  mvaddcentstr(4, _("buying, selling, and trying to get past the cops!"));

  mvaddcentstr(6, _("The first thing you need to do is pay off your "
                    "debt to the Loan Shark. After"));
  mvaddcentstr(7, _("that, your goal is to make as much money as "
                    "possible (and stay alive)!"));
  mvaddcentstr(8, _("You have one month of game time to make your fortune."));

  g_string_printf(text, _("Version %-8s Copyright (C) 1998-2026  Ben Webb "
                           "%s"), VERSION, DOPEWARS_EMAIL);
  mvaddcentstr(10, text->str);
  g_string_assign(text, _("dopewars is released under the GNU "
                          "General Public License"));
  mvaddcentstr(11, text->str);

  g_string_assign(text, _(translation));
  if (strcmp(text->str, translation) != 0) {
    mvaddstr(12, 7, text->str);
  }
  mvaddstr(13, 7, _("Icons and Graphics            Ocelot Mantis"));
  mvaddstr(14, 7, _("Sounds                        Robin Kohli, 19.5degs.com"));
  mvaddstr(15, 7, _("Drug Dealing and Research     Dan Wolf"));
  mvaddstr(16, 7, _("Play Testing                  Phil Davis           "
                    "Owen Walsh"));
  mvaddstr(17, 7, _("Extensive Play Testing        Katherine Holt       "
                    "Caroline Moore"));
  mvaddstr(18, 7, _("Constructive Criticism        Andrea Elliot-Smith  "
                    "Pete Winn"));
  mvaddstr(19, 7, _("Unconstructive Criticism      James Matthews"));

  mvaddcentstr(21, _("For information on the command line options, type "
                     "dopewars -h at your"));
  mvaddcentstr(22, _("Unix prompt. This will display a help screen, listing "
                     "the available options."));

  g_string_free(text, TRUE);
  nice_wait();
  attrset(TextAttr);
  clear_screen();
  refresh();
}

#ifdef NETWORKING
/* 
 * Prompts the user to enter a server name and port to connect to.
 */
static void SelectServerManually(void)
{
  gchar *text, *PortText;
  int top = get_ui_area_top();

  if (ServerName[0] == '(')
    AssignName(&ServerName, "localhost");
  attrset(TextAttr);
  clear_bottom();
  mvaddstr(top + 1, 1,
           /* Prompts for hostname and port when selecting a server
              manually */
           _("Please enter the hostname and port of a dopewars server:-"));
  text = nice_input(_("Hostname: "), top + 2, 1, FALSE, ServerName, '\0');
  AssignName(&ServerName, text);
  g_free(text);
  PortText = g_strdup_printf("%d", Port);
  text = nice_input(_("Port: "), top + 3, 1, TRUE, PortText, '\0');
  Port = atoi(text);
  g_free(text);
  g_free(PortText);
}

/* 
 * Contacts the dopewars metaserver, and obtains a list of valid
 * server/port pairs, one of which the user should select.
 * Returns TRUE on success; on failure FALSE is returned, and
 * errstr is assigned an error message.
 */
static gboolean SelectServerFromMetaServer(Player *Play, GString *errstr)
{
  int c;
  GError *tmp_error = NULL;
  GSList *ListPt;
  ServerData *ThisServer;
  GString *text;
  gint index;
  fd_set readfds, writefds, errorfds;
  int maxsock;
  int top = get_ui_area_top();

  attrset(TextAttr);
  clear_bottom();
  mvaddstr(top + 1, 1, _("Please wait... attempting to contact metaserver..."));
  refresh();

  if (!OpenMetaHttpConnection(&MetaConn, &tmp_error)) {
    g_string_assign(errstr, tmp_error->message);
    g_error_free(tmp_error);
    return FALSE;
  }

  ClearServerList(&ServerList);

  while(TRUE) {
    long mintime = -1;
    struct timeval timeout;
    int still_running;
    FD_ZERO(&readfds);
    FD_ZERO(&writefds);
    FD_ZERO(&errorfds);
    FD_SET(0, &readfds);
    curl_multi_fdset(MetaConn.multi, &readfds, &writefds, &errorfds, &maxsock);
    curl_multi_timeout(MetaConn.multi, &mintime);
    /* curl's timeout is in milliseconds; -1 means it has none set */
    if (mintime < 0) {
      timeout.tv_sec = 5;
      timeout.tv_usec = 0;
    } else {
      timeout.tv_sec = mintime / 1000;
      timeout.tv_usec = (mintime % 1000) * 1000;
    }
    maxsock = MAX(maxsock+1, 1);

    if (bselect(maxsock, &readfds, &writefds, &errorfds, &timeout) == -1) {
      if (errno == EINTR) {
        CheckForResize(Play);
        continue;
      }
      perror("bselect");
      exit(EXIT_FAILURE);
    }
    if (FD_ISSET(0, &readfds)) {
      /* So that Ctrl-L works */
      c = getch();
      if (c == '\f')
        wrefresh(curscr);
    }
    if (!CurlConnectionPerform(&MetaConn, &still_running, &tmp_error)) {
      g_string_assign(errstr, tmp_error->message);
      g_error_free(tmp_error);
      return FALSE;
    } else if (still_running == 0) {
      if (!HandleWaitingMetaServerData(&MetaConn, &ServerList, &tmp_error)) {
        CloseCurlConnection(&MetaConn);
        g_string_assign(errstr, tmp_error->message);
	g_error_free(tmp_error);
	return FALSE;
      }
      CloseCurlConnection(&MetaConn);
      break;
    }
  }

  text = g_string_new("");

  ListPt = ServerList;
  while (ListPt) {
    ThisServer = (ServerData *)(ListPt->data);
    attrset(TextAttr);
    clear_bottom();
    /* Printout of metaserver information in curses client */
    g_string_printf(text, _("Server : %s"), ThisServer->Name);
    mvaddstr(top + 1, 1, text->str);
    g_string_printf(text, _("Port   : %d"), ThisServer->Port);
    mvaddstr(top + 2, 1, text->str);
    g_string_printf(text, _("Version    : %s"), ThisServer->Version);
    mvaddstr(top + 2, 40, text->str);
    if (ThisServer->CurPlayers == -1) {
      g_string_printf(text, _("Players: -unknown- (maximum %d)"),
                       ThisServer->MaxPlayers);
    } else {
      g_string_printf(text, _("Players: %d (maximum %d)"),
                       ThisServer->CurPlayers, ThisServer->MaxPlayers);
    }
    mvaddstr(top + 3, 1, text->str);
    g_string_printf(text, _("Up since   : %s"), ThisServer->UpSince);
    mvaddstr(top + 3, 40, text->str);
    g_string_printf(text, _("Comment: %s"), ThisServer->Comment);
    mvaddstr(top + 4, 1, text->str);
    attrset(PromptAttr);
    mvaddstr(top + 5, 1,
             _("N>ext server; P>revious server; S>elect this server... "));

    /* The three keys that are valid responses to the previous question -
       if you translate them, keep the keys in the same order (N>ext,
       P>revious, S>elect) as they are here, otherwise they'll do the
       wrong things. */
    c = GetKey(N_("NPS"), FALSE, FALSE, FALSE);
    switch (c) {
    case 'S':
      AssignName(&ServerName, ThisServer->Name);
      Port = ThisServer->Port;
      ListPt = NULL;
      break;
    case 'N':
      ListPt = g_slist_next(ListPt);
      if (!ListPt)
        ListPt = ServerList;
      break;
    case 'P':
      index = g_slist_position(ServerList, ListPt) - 1;
      if (index >= 0)
        ListPt = g_slist_nth(ServerList, (guint)index);
      else
        ListPt = g_slist_last(ListPt);
      break;
    }
  }
  clear_line(top + 1);
  refresh();
  g_string_free(text, TRUE);
  return TRUE;
}

static void DisplayConnectStatus(NetworkBuffer *netbuf,
                                 NBStatus oldstatus,
                                 NBSocksStatus oldsocks)
{
  NBStatus status;
  NBSocksStatus sockstat;
  GString *text;

  status = netbuf->status;
  sockstat = netbuf->sockstat;

  if (oldstatus == status && oldsocks == sockstat)
    return;

  text = g_string_new("");

  switch (status) {
  case NBS_PRECONNECT:
    break;
  case NBS_SOCKSCONNECT:
    switch (sockstat) {
    case NBSS_METHODS:
      g_string_printf(text, _("Connected to SOCKS server %s..."),
                       Socks.name);
      break;
    case NBSS_USERPASSWD:
      g_string_assign(text, _("Authenticating with SOCKS server"));
      break;
    case NBSS_CONNECT:
      g_string_printf(text, _("Asking SOCKS for connect to %s..."),
                       ServerName);
      break;
    }
    break;
  case NBS_CONNECTED:
    break;
  }
  if (text->str[0]) {
    mvaddstr(17, 1, text->str);
    refresh();
  }
  g_string_free(text, TRUE);
}

void SocksAuthFunc(NetworkBuffer *netbuf, gpointer data)
{
  gchar *user, *password = NULL;

  attrset(TextAttr);
  clear_bottom();
  mvaddstr(17, 1, _("SOCKS authentication required (enter a blank "
                    "username to cancel)"));

  user = nice_input(_("User name: "), 18, 1, FALSE, NULL, '\0');
  if (user && user[0]) {
    password = nice_input(_("Password: "), 19, 1, FALSE, NULL, '*');
  }

  SendSocks5UserPasswd(netbuf, user, password);
  g_free(user);
  g_free(password);
}

static gboolean DoConnect(Player *Play, GString *errstr)
{
  NetworkBuffer *netbuf;
  fd_set readfds, writefds, errorfds;
  int maxsock, c;
  gboolean doneOK = TRUE;
  NBStatus oldstatus;
  NBSocksStatus oldsocks;

  netbuf = &Play->NetBuf;
  oldstatus = netbuf->status;
  oldsocks = netbuf->sockstat;

  if (!StartNetworkBufferConnect(netbuf, NULL, ServerName, Port)) {
    doneOK = FALSE;
  } else {
    SetNetworkBufferUserPasswdFunc(netbuf, SocksAuthFunc, NULL);
    doneOK = TRUE;
    while (netbuf->status != NBS_CONNECTED && doneOK) {
      DisplayConnectStatus(netbuf, oldstatus, oldsocks);
      oldstatus = netbuf->status;
      oldsocks = netbuf->sockstat;
      FD_ZERO(&readfds);
      FD_ZERO(&writefds);
      FD_ZERO(&errorfds);
      FD_SET(0, &readfds);
      maxsock = 1;
      SetSelectForNetworkBuffer(netbuf, &readfds, &writefds, &errorfds,
                                &maxsock);
      if (bselect(maxsock, &readfds, &writefds, &errorfds, NULL) == -1) {
        if (errno == EINTR) {
          CheckForResize(Play);
          continue;
        }
        perror("bselect");
        exit(EXIT_FAILURE);
      }
      if (FD_ISSET(0, &readfds)) {
        /* So that Ctrl-L works */
        c = getch();
#ifndef CYGWIN
        if (c == '\f')
          wrefresh(curscr);
#endif
      }
      RespondToSelect(netbuf, &readfds, &writefds, &errorfds, &doneOK);
    }
  }

  if (!doneOK)
    g_string_assign_error(errstr, netbuf->error);
  return doneOK;
}

/* 
 * Connects to a dopewars server. Prompts the user to select a server
 * if necessary. Returns TRUE, unless the user elected to quit the
 * program rather than choose a valid server.
 */
static gboolean ConnectToServer(Player *Play)
{
  gboolean MetaOK = TRUE, NetOK = TRUE, firstrun = FALSE;
  GString *errstr;
  gchar *text;
  int c, top = get_ui_area_top();

  errstr = g_string_new("");

  if (g_ascii_strncasecmp(ServerName, SN_META, strlen(SN_META)) == 0 || ConnectMethod == CM_META) {
    ConnectMethod = CM_META;
    MetaOK = SelectServerFromMetaServer(Play, errstr);
  } else if (g_ascii_strncasecmp(ServerName, SN_PROMPT, strlen(SN_PROMPT)) == 0 ||
             ConnectMethod == CM_PROMPT) {
    ConnectMethod = CM_PROMPT;
    SelectServerManually();
  } else if (g_ascii_strncasecmp(ServerName, SN_SINGLE, strlen(SN_SINGLE)) == 0 ||
             ConnectMethod == CM_SINGLE) {
    ConnectMethod = CM_SINGLE;
    g_string_free(errstr, TRUE);
    return TRUE;
  } else
    firstrun = TRUE;

  while (1) {
    attrset(TextAttr);
    clear_bottom();
    if (MetaOK && !firstrun) {
      mvaddstr(top + 1, 1, _("Please wait... attempting to contact "
                             "dopewars server..."));
      refresh();
      NetOK = DoConnect(Play, errstr);
    }
    if (!NetOK || !MetaOK || firstrun) {
      firstrun = FALSE;
      clear_line(top);
      clear_line(top + 1);
      if (!MetaOK) {
        /* Display of an error while contacting the metaserver */
        mvaddstr(top, 1, _("Cannot get metaserver details"));
        text = g_strdup_printf("   (%s)", errstr->str);
        mvaddstr(top + 1, 1, text);
        g_free(text);
      } else if (!NetOK) {
        /* Display of an error message while trying to contact a dopewars
           server (the error message itself is displayed on the next
           screen line) */
        mvaddstr(top, 1, _("Could not start multiplayer dopewars"));
        text = g_strdup_printf("   (%s)",
                               errstr->str[0] ? errstr->str
                                  : _("connection to server failed"));
        mvaddstr(top + 1, 1, text);
        g_free(text);
      }
      MetaOK = NetOK = TRUE;
      attrset(PromptAttr);
      mvaddstr(top + 2, 1,
               _("Will you... C>onnect to a named dopewars server"));
      mvaddstr(top + 3, 1,
               _("            L>ist the servers on the metaserver, and "
                 "select one"));
      mvaddstr(top + 4, 1,
               _("            Q>uit (where you can start a server "
                 "by typing \"dopewars -s\")"));
      mvaddstr(top + 5, 1, _("         or P>lay single-player ? "));
      attrset(TextAttr);

      /* Translate these 4 keys in line with the above options, keeping
         the order the same (C>onnect, L>ist, Q>uit, P>lay single-player) */
      c = GetKey(N_("CLQP"), FALSE, FALSE, FALSE);
      switch (c) {
      case 'Q':
        g_string_free(errstr, TRUE);
        return FALSE;
      case 'P':
        g_string_free(errstr, TRUE);
        return TRUE;
      case 'L':
        MetaOK = SelectServerFromMetaServer(Play, errstr);
        break;
      case 'C':
        SelectServerManually();
        break;
      }
    } else
      break;
  }
  g_string_free(errstr, TRUE);
  Client = Network = TRUE;
  return TRUE;
}
#endif /* NETWORKING */

/*
 * Displays the list of null-terminated names given by the "names"
 * parameter in the bottom part of the screen. The names are spaced
 * in columns so as to attempt to make best use of the available space.
 * After displaying the names, the list is freed.
 */
void display_select_list(GSList *names)
{
  int top = get_ui_area_top() + 1, maxrows;
  guint maxlen = 0;
  int numcols, numrows, xoff, count, numlist;
  GSList *listpt;

  maxrows = get_prompt_line() - top;

  for (listpt = names, numlist = 0; listpt;
       listpt = g_slist_next(listpt), numlist++) {
    maxlen = MAX(maxlen, strcharlen(listpt->data));
  }

  maxlen += 3;
  numcols = Width / maxlen;
  numcols = MAX(numcols, 1);

  /* Try and make the list reasonably "square" */
  while(numcols > 1) {
    numrows = (numlist + numcols - 2) / (numcols - 1);
    if (numrows <= maxrows && numrows <= numcols && numcols > 1) {
      numcols--;
    } else {
      break;
    }
  }

  xoff = (Width - numcols * maxlen + 3) / 2;
  xoff = MAX(xoff, 0);

  count = 0;
  for (listpt = names; listpt; listpt = g_slist_next(listpt), count++) {
    mvaddstr(top + count / numcols, xoff + maxlen * (count % numcols),
             listpt->data);
    g_free(listpt->data);
  }
  g_slist_free(names);
}

/* 
 * Displays the list of locations and prompts the user to select one.
 * If "AllowReturn" is TRUE, then if the current location is selected
 * simply drop back to the main game loop, otherwise send a request
 * to the server to move to the new location. If FALSE, the user MUST
 * choose a new location to move to. The active client player is
 * passed in "Play".
 * N.B. May set the global variable DisplayMode.
 * Returns: TRUE if the user chose to jet to a new location,
 *          FALSE if the action was canceled instead.
 */
static gboolean jet(Player *Play, gboolean AllowReturn)
{
  int i, c;
  GSList *names = NULL;
  GString *str;

  str = g_string_new("");
  attrset(TextAttr);
  clear_bottom();
  for (i = 0; i < NumLocation; i++) {
    gchar *text;
    /* Display of shortcut keys and locations to jet to */
    text = dpg_strdup_printf(_("%d. %tde"), i + 1, Location[i].Name);
    names = g_slist_append(names, text);
  }
  display_select_list(names);
  attrset(PromptAttr);

  /* Prompt when the player chooses to "jet" to a new location */
  mvaddstr(get_prompt_line(), 22, _("Where to, dude ? "));
  attrset(TextAttr);
  curs_set(1);
  do {
    c = bgetch();
    if (c >= '1' && c < '1' + NumLocation) {
      dpg_string_printf(str, _("%/Location display/%tde"),
                         Location[c - '1'].Name);
      addstr(str->str);
      if (Play->IsAt != c - '1') {
        g_string_printf(str, "%d", c - '1');
        DisplayMode = DM_NONE;
        SendClientMessage(Play, C_NONE, C_REQUESTJET, NULL, str->str);
      } else {
        c = 0;
      }
    } else {
      c = 0;
    }
  } while (c == 0 && !AllowReturn);

  curs_set(0);
  g_string_free(str, TRUE);

  return (c != 0);
}

/* 
 * Prompts the user "Play" to drop some of the currently carried drugs.
 */
static void DropDrugs(Player *Play)
{
  int i, c, num, NumDrugs, top = get_ui_area_top();
  GString *text;
  gchar *buf;

  attrset(TextAttr);
  clear_bottom();
  text = g_string_new("");
  dpg_string_printf(text,
                     /* List of drugs that you can drop (%tde = "drugs" by 
                        default) */
                     _("You can\'t get any cash for the following "
                       "carried %tde :"), Names.Drugs);
  mvaddstr(top, 1, text->str);
  NumDrugs = 0;
  for (i = 0; i < NumDrug; i++) {
    if (Play->Drugs[i].Carried > 0 && Play->Drugs[i].Price == 0) {
      g_string_printf(text, "%c. %-10s %-8d", NumDrugs + 'A',
                       Drug[i].Name, Play->Drugs[i].Carried);
      mvaddstr(top + 1 + NumDrugs / 3, (NumDrugs % 3) * 25 + 4, text->str);
      NumDrugs++;
    }
  }
  attrset(PromptAttr);
  mvaddstr(get_prompt_line(), 20, _("What do you want to drop? "));
  curs_set(1);
  attrset(TextAttr);
  c = bgetch();
  c = toupper(c);
  for (i = 0; c >= 'A' && c < 'A' + NumDrugs && i < NumDrug; i++) {
    if (Play->Drugs[i].Carried > 0 && Play->Drugs[i].Price == 0) {
      c--;
      if (c < 'A') {
        addstr(Drug[i].Name);
        buf = nice_input(_("How many do you drop? "), get_prompt_line() + 1,
                         8, TRUE, NULL, '\0');
        num = atoi(buf);
        g_free(buf);
        if (num > 0) {
          g_string_printf(text, "drug^%d^%d", i, -num);
          SendClientMessage(Play, C_NONE, C_BUYOBJECT, NULL, text->str);
        }
      }
    }
  }
  g_string_free(text, TRUE);
}

/* 
 * Prompts the user (i.e. the owner of client "Play") to buy drugs if
 * "Buy" is TRUE, or to sell drugs otherwise. A list of available drugs
 * is displayed, and on receiving the selection, the user is prompted
 * for the number of drugs desired. Finally a message is sent to the
 * server to buy or sell the required quantity.
 */
static void DealDrugs(Player *Play, gboolean Buy)
{
  int i, c, NumDrugsHere;
  gchar *text, *input;
  int DrugNum, CanCarry, CanAfford;

  NumDrugsHere = 0;
  for (c = 0; c < NumDrug; c++)
    if (Play->Drugs[c].Price > 0)
      NumDrugsHere++;

  clear_line(get_prompt_line());
  attrset(PromptAttr);
  if (Buy) {
    /* Buy and sell prompts for dealing drugs or guns */
    mvaddstr(get_prompt_line(), 20, _("What do you wish to buy? "));
  } else {
    mvaddstr(get_prompt_line(), 20, _("What do you wish to sell? "));
  }
  curs_set(1);
  attrset(TextAttr);
  c = bgetch();
  c = toupper(c);
  if (c >= 'A' && c < 'A' + NumDrugsHere) {
    DrugNum = -1;
    c -= 'A';
    for (i = 0; i <= c; i++)
      DrugNum = GetNextDrugIndex(DrugNum, Play);
    addstr(Drug[DrugNum].Name);
    CanCarry = Play->CoatSize;
    CanAfford = Play->Cash / Play->Drugs[DrugNum].Price;

    if (Buy) {
      /* Display of number of drugs you could buy and/or carry, when
         buying drugs */
      text = g_strdup_printf(_("You can afford %d, and can carry %d. "),
                             CanAfford, CanCarry);
      mvaddstr(get_prompt_line() + 1, 2, text);
      input = nice_input(_("How many do you buy? "), get_prompt_line() + 1,
                         2 + strcharlen(text), TRUE, NULL, '\0');
      c = atoi(input);
      g_free(input);
      g_free(text);
      if (c >= 0) {
        text = g_strdup_printf("drug^%d^%d", DrugNum, c);
        SendClientMessage(Play, C_NONE, C_BUYOBJECT, NULL, text);
        g_free(text);
      }
    } else {
      /* Display of number of drugs you have, when selling drugs */
      text =
          g_strdup_printf(_("You have %d. "),
                          Play->Drugs[DrugNum].Carried);
      mvaddstr(get_prompt_line() + 1, 2, text);
      input = nice_input(_("How many do you sell? "), get_prompt_line() + 1,
                         2 + strcharlen(text), TRUE, NULL, '\0');
      c = atoi(input);
      g_free(input);
      g_free(text);
      if (c >= 0) {
        text = g_strdup_printf("drug^%d^%d", DrugNum, -c);
        SendClientMessage(Play, C_NONE, C_BUYOBJECT, NULL, text);
        g_free(text);
      }
    }
  }
  curs_set(0);
}

/* 
 * Prompts the user (player "Play") to give an errand to one of his/her
 * bitches. The decision is relayed to the server for implementation.
 */
static void GiveErrand(Player *Play)
{
  int c, y;
  GString *text;
  Player *To;

  text = g_string_new("");
  attrset(TextAttr);
  clear_bottom();
  y = get_ui_area_top() + 1;

  /* Prompt for sending your bitches out to spy etc. (%tde = "bitches" by
   * default) */
  dpg_string_printf(text,
                     _("Choose an errand to give one of your %tde..."),
                     Names.Bitches);
  mvaddstr(y++, 1, text->str);
  attrset(PromptAttr);
  if (Play->Bitches.Carried > 0) {
    dpg_string_printf(text,
                       _("   S>py on another dealer                  "
                         "(cost: %P)"), Prices.Spy);
    mvaddstr(y++, 2, text->str);
    dpg_string_printf(text,
                       _("   T>ip off the cops to another dealer     "
                         "(cost: %P)"), Prices.Tipoff);
    mvaddstr(y++, 2, text->str);
    mvaddstr(y++, 2, _("   G>et stuffed"));
  }
  if (Play->Flags & SPYINGON) {
    mvaddstr(y++, 2, _("   C>ontact your spies and receive reports"));
  }
  mvaddstr(y++, 2, _("or N>o errand ? "));
  curs_set(1);
  attrset(TextAttr);

  /* Translate these 5 keys to match the above options, keeping the
     original order the same (S>py, T>ip off, G>et stuffed, C>ontact spy,
     N>o errand) */
  c = GetKey(N_("STGCN"), TRUE, FALSE, FALSE);

  if (Play->Bitches.Carried > 0 || c == 'C')
    switch (c) {
    case 'S':
      To = ListPlayers(Play, TRUE, _("Whom do you want to spy on? "));
      if (To)
        SendClientMessage(Play, C_NONE, C_SPYON, To, NULL);
      break;
    case 'T':
      To = ListPlayers(Play, TRUE,
                       _("Whom do you want to tip the cops off to? "));
      if (To)
        SendClientMessage(Play, C_NONE, C_TIPOFF, To, NULL);
      break;
    case 'G':
      attrset(PromptAttr);
      /* Prompt for confirmation of sacking a bitch */
      addstr(_(" Are you sure? "));

      /* The two keys that are valid for answering Yes/No - if you
         translate them, keep them in the same order - i.e. "Yes" before
         "No" */
      c = GetKey(N_("YN"), FALSE, TRUE, FALSE);

      if (c == 'Y')
        SendClientMessage(Play, C_NONE, C_SACKBITCH, NULL, NULL);
      break;
    case 'C':
      if (Play->Flags & SPYINGON) {
        SendClientMessage(Play, C_NONE, C_CONTACTSPY, NULL, NULL);
      }
      break;
    }
}

/* 
 * Asks the user if he/she _really_ wants to quit dopewars.
 */
static int want_to_quit(void)
{
  attrset(TextAttr);
  clear_line(get_prompt_line());
  attrset(PromptAttr);
  mvaddstr(get_prompt_line(), 1, _("Are you sure you want to quit? "));
  attrset(TextAttr);
  return (GetKey(N_("YN"), FALSE, TRUE, FALSE) != 'N');
}

/* 
 * Prompts the user to change his or her name, and notifies the server.
 */
static void change_name(Player *Play, gboolean nullname)
{
  gchar *NewName;

  /* Prompt for player to change his/her name */
  NewName = nice_input(_("New name: "), get_prompt_line() + 1, 0, FALSE,
                       NULL, '\0');

  if (NewName[0]) {
    StripTerminators(NewName);
    if (nullname) {
      SendNullClientMessage(Play, C_NONE, C_NAME, NULL, NewName);
    } else {
      SendClientMessage(Play, C_NONE, C_NAME, NULL, NewName);
    }
    SetPlayerName(Play, NewName);
  }
  g_free(NewName);
}

/* 
 * Given a message "Message" coming in for player "Play", performs
 * processing and reacts properly; if a message indicates the end of the
 * game, the global variable QuitRequest is set. The global variable
 * DisplayMode may also be changed by this routine as a result of network
 * traffic.
 */
void HandleClientMessage(char *Message, Player *Play)
{
  char *pt, *Data, *wrd;
  AICode AI;
  MsgCode Code;
  Player *From, *tmp;
  GSList *list;
  gchar *text;
  char keys[MAX_GET_KEY + 1];
  int i, j;
  gboolean Handled;

  /* Ignore To: field - all messages will be for Player "Play" */
  if (ProcessMessage(Message, Play, &From, &AI, &Code, &Data, FirstClient)
      == -1) {
    return;
  }

  Handled =
      HandleGenericClientMessage(From, AI, Code, Play, Data, &DisplayMode);
  switch (Code) {
  case C_ENDLIST:
    if (FirstClient && g_slist_next(FirstClient)) {
      ListPlayers(Play, FALSE, NULL);
    }
    break;
  case C_STARTHISCORE:
    PrepareHighScoreScreen();
    break;
  case C_HISCORE:
    PrintHighScore(Data);
    break;
  case C_ENDHISCORE:
    if (strcmp(Data, "end") == 0) {
      QuitRequest = TRUE;
    } else {
      nice_wait();
      clear_screen();
      display_message("");
      print_status(Play, TRUE);
      refresh();
    }
    break;
  case C_PUSH:
    attrset(TextAttr);
    clear_line(get_prompt_line());
    mvaddstr(get_prompt_line(), 0, _("You have been pushed from the server. "
                                     "Reverting to single player mode."));
    nice_wait();
    SwitchToSinglePlayer(Play);
    print_status(Play, TRUE);
    break;
  case C_QUIT:
    attrset(TextAttr);
    clear_line(get_prompt_line());
    mvaddstr(get_prompt_line(), 0,
             _("The server has terminated. Reverting to "
               "single player mode."));
    nice_wait();
    SwitchToSinglePlayer(Play);
    print_status(Play, TRUE);
    break;
  case C_MSG:
    text = g_strdup_printf("%s: %s", GetPlayerName(From), Data);
    display_message(text);
    g_free(text);
    SoundPlay(Sounds.TalkToAll);
    break;
  case C_MSGTO:
    text = g_strdup_printf("%s->%s: %s", GetPlayerName(From),
                           GetPlayerName(Play), Data);
    display_message(text);
    g_free(text);
    SoundPlay(Sounds.TalkPrivate);
    break;
  case C_JOIN:
    text = g_strdup_printf(_("%s joins the game!"), Data);
    display_message(text);
    g_free(text);
    SoundPlay(Sounds.JoinGame);
    break;
  case C_LEAVE:
    if (From != &Noone && From != Play) {
      text = g_strdup_printf(_("%s has left the game."), Data);
      display_message(text);
      g_free(text);
      SoundPlay(Sounds.LeaveGame);
    }
    break;
  case C_RENAME:
    /* Displayed when a player changes his/her name */
    if (From != &Noone) {
      text = g_strdup_printf(_("%s will now be known as %s."),
                             GetPlayerName(From), Data);
      SetPlayerName(From, Data);
      mvaddstr(get_prompt_line(), 0, text);
      g_free(text);
      nice_wait();
    }
    break;
  case C_PRINTMESSAGE:
    PrintMessage(Data);
    nice_wait();
    break;
  case C_FIGHTPRINT:
    DisplayFightMessage(Play, Data);
    break;
  case C_SUBWAYFLASH:
    DisplayFightMessage(Play, NULL);
    for (list = FirstClient; list; list = g_slist_next(list)) {
      tmp = (Player *)list->data;
      tmp->Flags &= ~FIGHTING;
    }
    SoundPlay(Sounds.Jet);
    for (i = 0; i < 4; i++) {
      print_location(_("S U B W A Y"));
      refresh();
      MicroSleep(100000);
      print_location("");
      refresh();
      MicroSleep(100000);
    }
    text = dpg_strdup_printf(_("%/Current location/%tde"),
                             Location[Play->IsAt].Name);
    print_location(text);
    g_free(text);
    break;
  case C_QUESTION:
    pt = Data;
    wrd = GetNextWord(&pt, "");
    /* The keys that answer the question come from the server; keep only
     * as many plain ASCII characters as GetKey() can handle */
    for (i = j = 0; wrd[i] && j < MAX_GET_KEY; i++) {
      if (g_ascii_isgraph(wrd[i])) {
        keys[j++] = wrd[i];
      }
    }
    keys[j] = '\0';
    PrintMessage(pt);
    addch(' ');
    i = GetKey(keys, FALSE, TRUE, TRUE);
    wrd = g_strdup_printf("%c", i);
    SendClientMessage(Play, C_NONE, C_ANSWER,
                      From == &Noone ? NULL : From, wrd);
    g_free(wrd);
    break;
  case C_LOANSHARK:
    LoanShark(Play);
    SendClientMessage(Play, C_NONE, C_DONE, NULL, NULL);
    break;
  case C_BANK:
    Bank(Play);
    SendClientMessage(Play, C_NONE, C_DONE, NULL, NULL);
    break;
  case C_GUNSHOP:
    GunShop(Play);
    SendClientMessage(Play, C_NONE, C_DONE, NULL, NULL);
    break;
  case C_UPDATE:
    if (From == &Noone) {
      ReceivePlayerData(Play, Data, Play);
      print_status(Play, TRUE);
      refresh();
    } else {
      DisplaySpyReports(Data, From, Play);
    }
    break;
  case C_NEWNAME:
    clear_line(get_prompt_line());
    clear_line(get_prompt_line() + 1);
    attrset(TextAttr);
    mvaddstr(get_prompt_line(), 0,
             _("Unfortunately, somebody else is already "
               "using \"your\" name. Please change it."));
    change_name(Play, TRUE);
    break;
  default:
    if (!Handled) {
      text = g_strdup_printf("%s^%c^%s^%s", GetPlayerName(From), Code,
                             GetPlayerName(Play), Data);
      mvaddstr(get_prompt_line(), 0, text);
      g_free(text);
      nice_wait();
    }
    break;
  }
}

/* 
 * Responds to a "starthiscore" message by clearing the screen and
 * displaying the title for the high scores screen.
 */
void PrepareHighScoreScreen(void)
{
  char *text;

  attrset(TextAttr);
  clear_screen();
  attrset(TitleAttr);
  text = _("H I G H   S C O R E S");
  mvaddstr(0, (Width - strcharlen(text)) / 2, text);
  attrset(TextAttr);
}

/* 
 * Prints a high score coded in "Data"; first word is the index of the
 * score (i.e. y screen coordinate), second word is the text, the first
 * letter of which identifies whether it's to be printed bold or not.
 */
void PrintHighScore(char *Data)
{
  char *cp;
  int index;

  cp = Data;
  index = GetNextInt(&cp, 0);
  if (index < 0 || index > NUMHISCORE || !cp || strlen(cp) < 2)
    return;
  move(index + 2, 0);
  attrset(TextAttr);
  if (cp[0] == 'B')
    standout();
  addstr(&cp[1]);
  if (cp[0] == 'B')
    standend();
}

/* 
 * Prints a message "text" received via. a "printmessage" message in the
 * bottom part of the screen.
 */
void PrintMessage(const gchar *text)
{
  guint i, line;

  attrset(TextAttr);
  clear_line(get_ui_area_top());

  line = 1;
  for (i = 0; i < strlen(text) && (text[i] == '^' || text[i] == '\n'); i++)
    line++;
  clear_exceptfor(line);

  line = get_ui_area_top() + 1;
  move(line, 1);
  for (i = 0; i < strlen(text); i++) {
    if (text[i] == '^' || text[i] == '\n') {
      line++;
      move(line, 1);
    } else if (text[i] != '\r')
      addch((guchar)text[i]);
  }
}

static void SellGun(Player *Play)
{
  gchar *text;
  gint gunind;

  clear_line(get_prompt_line());
  if (TotalGunsCarried(Play) == 0) {
    /* Error - player tried to sell guns that he/she doesn't have
       (%tde="guns" by default) */
    text = dpg_strdup_printf(_("You don't have any %tde to sell!"),
                             Names.Guns);
    mvaddcentstr(get_prompt_line(), text);
    g_free(text);
    nice_wait();
    clear_line(get_prompt_line() + 1);
  } else {
    attrset(PromptAttr);
    mvaddstr(get_prompt_line(), 20, _("What do you wish to sell? "));
    curs_set(1);
    attrset(TextAttr);
    gunind = bgetch();
    gunind = toupper(gunind);
    if (gunind >= 'A' && gunind < 'A' + NumGun) {
      gunind -= 'A';
      addstr(Gun[gunind].Name);
      if (Play->Guns[gunind].Carried == 0) {
        clear_line(get_prompt_line());
        /* Error - player tried to sell some guns that he/she doesn't have */
        mvaddstr(get_prompt_line(), 10, _("You don't have any to sell!"));
        nice_wait();
        clear_line(get_prompt_line() + 1);
      } else {
        Play->Cash += Gun[gunind].Price;
        Play->CoatSize += Gun[gunind].Space;
        Play->Guns[gunind].Carried--;
        text = g_strdup_printf("gun^%d^-1", gunind);
        SendClientMessage(Play, C_NONE, C_BUYOBJECT, NULL, text);
        g_free(text);
        print_status(Play, FALSE);
      }
    }
  }
}

static void BuyGun(Player *Play)
{
  gchar *text;
  gint gunind;

  clear_line(get_prompt_line());
  if (TotalGunsCarried(Play) >= Play->Bitches.Carried + 2) {
    text = dpg_strdup_printf(
                              /* Error - player tried to buy more guns
                                 than his/her bitches can carry (1st
                                 %tde="bitches", 2nd %tde="guns" by
                                 default) */
                              _("You'll need more %tde to carry "
                                "any more %tde!"),
                              Names.Bitches, Names.Guns);
    mvaddcentstr(get_prompt_line(), text);
    g_free(text);
    nice_wait();
    clear_line(get_prompt_line() + 1);
  } else {
    attrset(PromptAttr);
    mvaddstr(get_prompt_line(), 20, _("What do you wish to buy? "));
    curs_set(1);
    attrset(TextAttr);
    gunind = bgetch();
    gunind = toupper(gunind);
    if (gunind >= 'A' && gunind < 'A' + NumGun) {
      gunind -= 'A';
      addstr(Gun[gunind].Name);
      if (Gun[gunind].Space > Play->CoatSize) {
        clear_line(get_prompt_line());
        /* Error - player tried to buy a gun that he/she doesn't have
           space for (%tde="gun" by default) */
        text = dpg_strdup_printf(_("You don't have enough space to "
                                   "carry that %tde!"), Names.Gun);
        mvaddcentstr(get_prompt_line(), text);
        g_free(text);
        nice_wait();
        clear_line(get_prompt_line() + 1);
      } else if (Gun[gunind].Price > Play->Cash) {
        clear_line(get_prompt_line());
        /* Error - player tried to buy a gun that he/she can't afford
           (%tde="gun" by default) */
        text = dpg_strdup_printf(_("You don't have enough cash to buy "
                                   "that %tde!"), Names.Gun);
	mvaddcentstr(get_prompt_line(), text);
        g_free(text);
        nice_wait();
        clear_line(get_prompt_line() + 1);
      } else {
        Play->Cash -= Gun[gunind].Price;
        Play->CoatSize -= Gun[gunind].Space;
        Play->Guns[gunind].Carried++;
        text = g_strdup_printf("gun^%d^1", gunind);
        SendClientMessage(Play, C_NONE, C_BUYOBJECT, NULL, text);
        g_free(text);
        print_status(Play, FALSE);
      }
    }
  }
}

/* 
 * Allows player "Play" to buy and sell guns interactively. Passes the
 * decisions on to the server for sanity checking and implementation.
 */
void GunShop(Player *Play)
{
  int i, action;
  GSList *names = NULL;
  gchar *text;

  print_status(Play, FALSE);
  attrset(TextAttr);
  clear_bottom();
  for (i = 0; i < NumGun; i++) {
    text = dpg_strdup_printf("%c. %-22tde %12P", 'A' + i, Gun[i].Name,
                             Gun[i].Price);
    names = g_slist_append(names, text);
  }
  display_select_list(names);
  do {
    /* Prompt for actions in the gun shop */
    text = _("Will you B>uy, S>ell, or L>eave? ");
    attrset(PromptAttr);
    clear_line(get_prompt_line());
    mvaddcentstr(get_prompt_line(), text);
    attrset(TextAttr);

    /* Translate these three keys in line with the above options, keeping
       the order (B>uy, S>ell, L>eave) the same - you can change the
       wording of the prompt, but if you change the order in this key
       list, the keys will do the wrong things! */
    action = GetKey(N_("BSL"), FALSE, FALSE, FALSE);
    if (action == 'S')
      SellGun(Play);
    else if (action == 'B')
      BuyGun(Play);
  } while (action != 'L');
  print_status(Play, TRUE);
}

/* 
 * Allows player "Play" to pay off loans interactively.
 */
void LoanShark(Player *Play)
{
  gchar *text, *prstr;
  price_t money;

  do {
    clear_bottom();
    attrset(PromptAttr);

    /* Prompt for paying back loans from the loan shark */
    text =
        nice_input(_("How much money do you pay back? "), 19, 1, TRUE,
                   NULL, '\0');
    attrset(TextAttr);
    money = strtoprice(text);
    g_free(text);
    if (money < 0)
      money = 0;
    if (money > Play->Debt)
      money = Play->Debt;
    if (money > Play->Cash) {
      /* Error - player doesn't have enough money to pay back the loan */
      mvaddstr(20, 1, _("You don't have that much money!"));
      nice_wait();
    } else {
      SendClientMessage(Play, C_NONE, C_PAYLOAN, NULL,
                        (prstr = pricetostr(money)));
      g_free(prstr);
      money = 0;
    }
  } while (money != 0);
}

/* 
 * Allows player "Play" to pay in or withdraw money from the bank
 * interactively.
 */
void Bank(Player *Play)
{
  gchar *text, *prstr;
  price_t money = 0;
  int action;

  do {
    clear_bottom();
    attrset(PromptAttr);
    /* Prompt for dealing with the bank in the curses client */
    mvaddstr(18, 1, _("Do you want to D>eposit money, W>ithdraw money, "
                      "or L>eave ? "));
    attrset(TextAttr);

    /* Make sure you keep the order the same if you translate these keys!
       (D>eposit, W>ithdraw, L>eave) */
    action = GetKey(N_("DWL"), FALSE, FALSE, FALSE);

    if (action == 'D' || action == 'W') {
      /* Prompt for putting money in or taking money out of the bank */
      text = nice_input(_("How much money? "), 19, 1, TRUE, NULL, '\0');

      money = strtoprice(text);
      g_free(text);
      if (money < 0)
        money = 0;
      if (action == 'W')
        money = -money;
      if (money > Play->Cash) {
        /* Error - player has tried to put more money into the bank than
           he/she has */
        mvaddstr(20, 1, _("You don't have that much money!"));
        nice_wait();
      } else if (-money > Play->Bank) {
        /* Error - player has tried to withdraw more money from the bank
           than there is in the account */
        mvaddstr(20, 1, _("There isn't that much money in the bank..."));
        nice_wait();
      } else if (money != 0) {
        SendClientMessage(Play, C_NONE, C_DEPOSIT, NULL,
                          (prstr = pricetostr(money)));
        g_free(prstr);
        money = 0;
      }
    }
  } while (action != 'L' && money != 0);
}

/* Output a single Unicode character */
static void addunich(gunichar ch, int attr)
{
  if (LocaleIsUTF8) {
    char utf8buf[20];
    gint utf8len = g_unichar_to_utf8(ch, utf8buf);
    utf8buf[utf8len] = '\0';
    attrset(attr);
    addstr(utf8buf);
  } else {
    addch((guchar)ch | attr);
  }
}

/* 
 * Waits for keyboard input; will only accept a key listed in the
 * translated form of the "orig_allowed" string.
 * Returns the untranslated key corresponding to the key pressed
 * (e.g. if translated(orig_allowed[2]) is pressed, orig_allowed[2] is returned)
 * Case insensitive. If "AllowOther" is TRUE, keys other than the
 * given selection are allowed, and cause a zero return value.
 * If "PrintAllowed" is TRUE, the allowed keys are printed after
 * the prompt. If "ExpandOut" is also TRUE, the full words for
 * the commands, rather than just their first letters, are displayed.
 */
int GetKey(const char *orig_allowed, gboolean AllowOther,
           gboolean PrintAllowed, gboolean ExpandOut)
{
  int ch, i, num_allowed;
  guint AllowInd, WordInd;
  gunichar allowed[MAX_GET_KEY];

  /* Expansions of the single-letter keypresses for the benefit of the
     user. i.e. "Yes" is printed for the key "Y" etc. You should indicate
     to the user which letter in the word corresponds to the keypress, by
     capitalising it or similar. */
  gchar *Words[] = { N_("Y:Yes"), N_("N:No"), N_("R:Run"),
    N_("F:Fight"), N_("A:Attack"), N_("E:Evade")
  };
  guint numWords = sizeof(Words) / sizeof(Words[0]);
  gchar *trWord;

  /* Translate allowed keys
   * Note that allowed is in the locale encoding, usually UTF-8, while
   * orig_allowed is plain ASCII */
  const char *allowed_str = _(orig_allowed);

  num_allowed = strlen(orig_allowed);
  assert(num_allowed <= MAX_GET_KEY);
  assert(strcharlen(allowed_str) == num_allowed);

  if (num_allowed == 0)
    return 0;

  /* Get Unicode allowed keys */
  if (LocaleIsUTF8) {
    const char *pt;
    for (pt = allowed_str, i = 0; pt && *pt; pt = g_utf8_next_char(pt), ++i) {
      allowed[i] = g_utf8_get_char(pt);
    }
  } else {
    for (i = 0; i < num_allowed; ++i) {
      allowed[i] = (guchar)allowed_str[i];
    }
  }

  curs_set(1);
  ch = '\0';

  if (PrintAllowed) {
    addch('[' | TextAttr);
    for (AllowInd = 0; AllowInd < num_allowed; AllowInd++) {
      if (AllowInd > 0)
        addch('/' | TextAttr);
      WordInd = 0;
      while (WordInd < numWords &&
             orig_allowed[AllowInd] != Words[WordInd][0])
        WordInd++;

      if (ExpandOut && WordInd < numWords) {
        trWord = strchr(_(Words[WordInd]), ':');
        /* Print everything after the colon */
        if (*trWord) trWord++;
        attrset(TextAttr);
        addstr(trWord);
      } else {
        addunich(allowed[AllowInd], TextAttr);
      }
    }
    addch(']' | TextAttr);
    addch(' ' | TextAttr);
  }

  do {
    ch = bgetch();
    ch = LocaleIsUTF8 ? g_unichar_toupper(ch) : toupper(ch);
    /* Handle scrolling of message window */
    if (ch == '-') {
      scroll_msg_area_up();
      continue;
    } else if (ch == '+') {
      scroll_msg_area_down();
      continue;
    }
    for (AllowInd = 0; AllowInd < num_allowed; AllowInd++) {
      if (allowed[AllowInd] == ch) {
        addunich(allowed[AllowInd], TextAttr);
        curs_set(0);
        return orig_allowed[AllowInd];
      }
    }
  } while (!AllowOther);

  curs_set(0);
  return 0;
}

/* 
 * Clears one whole line on the curses screen.
 */
void clear_line(int line)
{
  int i;

  move(line, 0);
  for (i = 0; i < Width; i++)
    addch(' ');
}

/* 
 * Clears the bottom of the screen (the user interface)
 * except for the top "skip" lines.
 */
void clear_exceptfor(int skip)
{
  int i, from = get_ui_area_top() + skip, to  = get_ui_area_bottom();

  for (i = from; i <= to; i++) {
    clear_line(i);
  }
}


/* 
 * Clears the bottom part of the screen (the user interface)
 */
void clear_bottom(void)
{
  int i, from = get_ui_area_top(), to = get_ui_area_bottom();

  for (i = from; i <= to; i++) {
    clear_line(i);
  }
}

/* 
 * Clears the entire screen
 */
void clear_screen(void)
{
  int i;

  for (i = 0; i < Depth; i++) {
    clear_line(i);
  }
}

/* 
 * Displays a prompt on the bottom screen line and waits for the user
 * to press a key.
 */
void nice_wait()
{
  attrset(PromptAttr);
  mvaddcentstr(get_prompt_line() + 1, _("Press any key..."));
  bgetch();
  attrset(TextAttr);
}

/* 
 * Handles the display of messages pertaining to player-player fights
 * in the lower part of screen (fighting sub-screen). Adds the new line
 * of text in "text" and scrolls up previous messages if necessary
 * If "text" is NULL, initializes the area
 * If "text" is a blank string, redisplays the message area
 * Messages are displayed from lines 16 to 20; line 22 is used for
 * the prompt for the user.
 */
void DisplayFightMessage(Player *Play, char *text)
{
  static GList *msgs = NULL;
  gchar *textpt;
  gchar *AttackName, *DefendName, *BitchName;
  gint y, DefendHealth, DefendBitches, BitchesKilled, ArmPercent;
  gboolean Loot;
  int top = get_ui_area_top(), bottom = get_ui_area_bottom() - 4;

  if (text == NULL) {
    GList *pt;
    for (pt = msgs; pt; pt = g_list_next(pt)) {
      g_free(pt->data);
    }
    g_list_free(msgs);
    msgs = NULL;
  } else {
    GList *pt;
    if (text[0]) {
      if (HaveAbility(Play, A_NEWFIGHT)) {
        ReceiveFightMessage(text, &AttackName, &DefendName, &DefendHealth,
                            &DefendBitches, &BitchName, &BitchesKilled,
                            &ArmPercent, &fp, &RunHere, &Loot, &CanFire,
                            &textpt);
      } else {
        textpt = text;
        if (Play->Flags & FIGHTING)
          fp = F_MSG;
        else
          fp = F_LASTLEAVE;
        CanFire = (Play->Flags & CANSHOOT);
        RunHere = FALSE;
      }
      msgs = g_list_append(msgs, g_strdup(textpt));
    }
    attrset(TextAttr);
    clear_bottom();
    pt = g_list_last(msgs);
    y = bottom;
    while (pt && g_list_previous(pt) && y > top) {
      y--;
      pt = g_list_previous(pt);
    }
    y = top;
    while (pt) {
      mvaddstr(y++, 1, pt->data);
      pt = g_list_next(pt);
    }
  }
}

/* Number of lines that the message window is scrolled back by */
static int scrollpos = 0;

/*
 * Scrolls the message area up a page
 */
static void scroll_msg_area_up(void)
{
  scrollpos += (get_msg_area_bottom() - get_msg_area_top() + 1);
  display_message("");
}

/*
 * Scrolls the message area down a page
 */
static void scroll_msg_area_down(void)
{
  scrollpos -= (get_msg_area_bottom() - get_msg_area_top() + 1);
  display_message("");
}

/* 
 * Displays a network message "buf" in the message area
 * scrolling previous messages up.
 * If "buf" is NULL, clears the message area
 * If "buf" is a blank string, redisplays the message area
 */
void display_message(const char *buf)
{
  guint y, top, depth;
  guint wid;
  static GList *msgs = NULL;
  static int num_msgs = 0;

  top = get_msg_area_top();
  depth = get_msg_area_bottom() - top + 1;
  wid = Width - 4;

  if (wid < 0 || depth < 0 || !Network) {
    return;
  }

  if (!buf) {
    GList *pt;
    for (pt = msgs; pt; pt = g_list_next(pt)) {
      g_free(pt->data);
    }
    g_list_free(msgs);
    msgs = NULL;
    num_msgs = 0;
    scrollpos = 0;
    /* Display a blank message area */
    if (Network) {
      for (y = 0; y < depth; y++) {
        mvaddfixwidstr(y + top, 2, wid, NULL, StatsAttr);
      }
    }
  } else if (Network) {
    GList *pt, *nextpt;
    gchar *data;
    if (buf[0]) {
      /* Remove the first message if we've got to the limit */
      if (num_msgs == MaxMessages && msgs) {
	g_free(msgs->data);
	msgs = g_list_remove(msgs, msgs->data);
	--num_msgs;
      }
      msgs = g_list_append(msgs, g_strdup(buf));
      ++num_msgs;
    }

    nextpt = g_list_last(msgs);
    pt = NULL;
    data = NULL;
    if (nextpt) {
      int lines = 0, displines, total_lines = 0;
      
      /* Correct for having scrolled down too far */
      if (scrollpos < 0) {
	scrollpos = 0;
      }

      displines = depth + scrollpos;
      /* Find the message to display at the top of the message area */
      do {
	displines -= lines;
	pt = nextpt;
	nextpt = g_list_previous(pt);
        data = pt->data;
        lines = (strlen(data) + wid - 1) / wid;
	total_lines += lines;
      } while (displines > lines && nextpt);
      
      /* Correct for having scrolled up too far */
      if ((depth + scrollpos) > total_lines && total_lines > depth) {
	scrollpos = total_lines - depth;
      }

      /* Correct for the first line starting partway through a message */
      if (displines < lines) {
	data += wid * (lines - displines);
      }
    }

    /* Display the relevant messages, line by line */
    y = 0;
    while (y < depth && pt) {
      mvaddfixwidstr(y + top, 2, wid, data, StatsAttr);
      ++y;
      if (strlen(data) > wid) {
	data += wid;
      } else {
	pt = g_list_next(pt);
	if (pt) {
	  data = pt->data;
	}
      }
    }

    /* Blank out any remaining lines in the message area */
    for (; y < depth; ++y) {
      mvaddfixwidstr(y + top, 2, wid, NULL, StatsAttr);
    }
    refresh();
  }
}

/* 
 * Displays the string "text" at the top of the screen. Usually used for
 * displaying the current location or the "Subway" flash.
 */
void print_location(char *text)
{
  int i;

  if (!text)
    return;
  attrset(LocationAttr);
  move(0, Width / 2 - 9);
  for (i = 0; i < 18; i++)
    addch(' ');
  mvaddcentstr(0, text);
  attrset(TextAttr);
}

/* 
 * Displays the status of player "Play" - i.e. the current turn, the
 * location, bitches, available space, cash, guns, health and bank
 * details. If "DispDrugs" is TRUE, displays the carried drugs on the
 * right hand side of the screen; if FALSE, displays the carried guns.
 */
void print_status(Player *Play, gboolean DispDrug)
{
  int i, c;
  char *p;
  GString *text;

  text = g_string_new(NULL);
  attrset(TitleAttr);
  clear_line(0);
  GetDateString(text, Play);
  mvaddstr(0, 3, text->str);

  attrset(StatsAttr);
  for (i = get_separator_line() - 1; i >= 2; i--) {
    mvaddch(i, 1, ACS_VLINE);
    mvaddch(i, Width - 2, ACS_VLINE);
  }
  mvaddch(1, 1, ACS_ULCORNER);
  for (i = 0; i < Width - 4; i++)
    addch(ACS_HLINE);
  addch(ACS_URCORNER);

  mvaddch(1, Width / 2, ACS_TTEE);
  for (i = 2; i <= (Network ? 8 : 13); i++) {
    move(i, 2);
    for (c = 2; c < Width / 2; c++)
      addch(' ');
    addch(ACS_VLINE);
    for (c = Width / 2 + 1; c < Width - 2; c++)
      addch(' ');
  }
  if (!Network) {
    mvaddch(get_separator_line(), 1, ACS_LLCORNER);
    for (i = 0; i < Width - 4; i++)
      addch(ACS_HLINE);
    addch(ACS_LRCORNER);
    mvaddch(get_separator_line(), Width / 2, ACS_BTEE);
  } else {
    mvaddch(9, 1, ACS_LTEE);
    for (i = 0; i < Width - 4; i++)
      addch(ACS_HLINE);
    addch(ACS_RTEE);
    mvaddch(9, Width / 2, ACS_BTEE);

    /* Title of the "Messages" window in the curses client */
    mvaddstr(9, 9, _("Messages (-/+ scrolls up/down)"));

    mvaddch(get_separator_line(), 1, ACS_LLCORNER);
    for (i = 0; i < Width - 4; i++) {
      addch(ACS_HLINE);
    }
    addch(ACS_LRCORNER);
  }

  /* Title of the "Stats" window in the curses client */
  mvaddstr(1, Width / 4 - 2, _("Stats"));

  attrset(StatsAttr);

  /* Display of the player's cash in the stats window */
  mvaddstr(3, 9, _("Cash"));
  p = FormatPrice(Play->Cash);
  mvaddrightstr(3, 30, p);
  g_free(p);

  /* Display of the total number of guns carried (%Tde="Guns" by default) */
  dpg_string_printf(text, _("%/Stats: Guns/%Tde"), Names.Guns);
  mvaddstr(Network ? 4 : 5, 9, text->str);
  dpg_string_printf(text, "%d", TotalGunsCarried(Play));
  mvaddrightstr(Network ? 4 : 5, 30, text->str);

  /* Display of the player's health */
  mvaddstr(Network ? 5 : 7, 9, _("Health"));
  dpg_string_printf(text, "%d", Play->Health);
  mvaddrightstr(Network ? 5 : 7, 30, text->str);

  /* Display of the player's bank balance */
  mvaddstr(Network ? 6 : 9, 9, _("Bank"));
  p = FormatPrice(Play->Bank);
  mvaddrightstr(Network ? 6 : 9, 30, p);
  g_free(p);

  if (Play->Debt > 0)
    attrset(DebtAttr);
  /* Display of the player's debt */
  g_string_assign(text, _("Debt"));
  p = FormatPrice(Play->Debt);
  /* Put in one big string otherwise the DebtAttr won't be applied to the
     space between "Debt" and the price */
  g_string_pad(text,
               MAX(1, 22 - (int)strcharlen(text->str) - (int)strcharlen(p)));
  g_string_append(text, p);
  g_free(p);
  mvaddstr(Network ? 7 : 11, 9, text->str);
  attrset(TitleAttr);

  /* Display of the player's trenchcoat size (antique mode only) */
  if (WantAntique)
    g_string_printf(text, _("Space %6d"), Play->CoatSize);
  else {
    /* Display of the player's number of bitches, and available space
       (%Tde="Bitches" by default) */
    dpg_string_printf(text, _("%Tde %3d  Space %6d"), Names.Bitches,
                       Play->Bitches.Carried, Play->CoatSize);
  }
  mvaddrightstr(0, Width - 3, text->str);
  dpg_string_printf(text, _("%/Current location/%tde"),
                     Location[Play->IsAt].Name);
  print_location(text->str);
  attrset(StatsAttr);

  c = 0;
  if (DispDrug) {
    /* Title of the "trenchcoat" window (antique mode only) */
    if (WantAntique)
      mvaddstr(1, Width * 3 / 4 - 5, _("Trenchcoat"));
    else {
      /* Title of the "drugs" window (the only important bit in this
         string is the "%Tde" which is "Drugs" by default; the %/.../ part
         is ignored, so you don't need to translate it; see doc/i18n.html)
       */
      dpg_string_printf(text, _("%/Stats: Drugs/%Tde"), Names.Drugs);
      mvaddstr(1, Width * 3 / 4 - strcharlen(text->str) / 2, text->str);
    }
    for (i = 0; i < NumDrug; i++) {
      if (Play->Drugs[i].Carried > 0) {
        /* Display of carried drugs with price (%tde="Opium", etc. by
           default) */
        if (HaveAbility(Play, A_DRUGVALUE)) {
          dpg_string_printf(text, _("%-7tde  %3d @ %P"), Drug[i].Name,
                             Play->Drugs[i].Carried,
                             Play->Drugs[i].TotalValue /
                             Play->Drugs[i].Carried);
          mvaddstr(3 + c, Width / 2 + 3, text->str);
        } else {
          /* Display of carried drugs (%tde="Opium", etc. by default) */
          dpg_string_printf(text, _("%-7tde  %3d"), Drug[i].Name,
                             Play->Drugs[i].Carried);
          mvaddstr(3 + c / 2, Width / 2 + 3 + (c % 2) * 17, text->str);
        }
        c++;
      }
    }
  } else {
    /* Title of the "guns" window (the only important bit in this string
       is the "%Tde" which is "Guns" by default) */
    dpg_string_printf(text, _("%/Stats: Guns/%Tde"), Names.Guns);
    mvaddstr(1, Width * 3 / 4 - strcharlen(text->str) / 2, text->str);
    for (i = 0; i < NumGun; i++) {
      if (Play->Guns[i].Carried > 0) {
        /* Display of carried guns (%tde="Baretta", etc. by default) */
        dpg_string_printf(text, _("%-22tde %3d"), Gun[i].Name,
                           Play->Guns[i].Carried);
        mvaddstr(3 + c, Width / 2 + 3, text->str);
        c++;
      }
    }
  }
  attrset(TextAttr);
  if (!Network)
    clear_line(get_separator_line() + 1);
  refresh();
  g_string_free(text, TRUE);
}

/* 
 * Parses details about player "From" from string "Data" and then
 * displays the lot, drugs and guns.
 */
void DisplaySpyReports(char *Data, Player *From, Player *To)
{
  gchar *text;

  ReceivePlayerData(To, Data, From);

  clear_bottom();
  text = g_strdup_printf(_("Spy reports for %s"), GetPlayerName(From));
  mvaddstr(17, 1, text);
  g_free(text);

  /* Message displayed with a spy's list of drugs (%Tde="Drugs" by
     default) */
  text = dpg_strdup_printf(_("%/Spy: Drugs/%Tde..."), Names.Drugs);
  mvaddstr(19, 20, text);
  g_free(text);
  print_status(From, TRUE);
  nice_wait();
  clear_line(19);

  /* Message displayed with a spy's list of guns (%Tde="Guns" by default) */
  text = dpg_strdup_printf(_("%/Spy: Guns/%Tde..."), Names.Guns);
  mvaddstr(19, 20, text);
  g_free(text);
  print_status(From, FALSE);
  nice_wait();

  print_status(To, TRUE);
  refresh();
}

/* 
 * Displays the "Prompt" if non-NULL, and then lists all clients
 * currently playing dopewars, other than the current player "Play".
 * If "Select" is TRUE, gives each player a letter and asks the user
 * to select one, which is returned by the function.
 */
Player *ListPlayers(Player *Play, gboolean Select, char *Prompt)
{
  Player *tmp = NULL;
  GSList *list;
  int i, c, top = get_ui_area_top(), bottom = get_ui_area_bottom();
  gchar *text;
  GSList *names = NULL;

  attrset(TextAttr);
  clear_bottom();
  if (!FirstClient || (!g_slist_next(FirstClient) &&
                       FirstClient->data == Play)) {
    text = _("No other players are currently logged on!");
    mvaddcentstr((top + bottom) / 2, text);
    nice_wait();
    return 0;
  }
  mvaddstr(top, 1, _("Players currently logged on:-"));

  i = 0;
  for (list = FirstClient; list; list = g_slist_next(list)) {
    tmp = (Player *)list->data;
    if (strcmp(GetPlayerName(tmp), GetPlayerName(Play)) == 0)
      continue;
    if (Select) {
      text = g_strdup_printf("%c. %s", 'A' + i, GetPlayerName(tmp));
    } else {
      text = g_strdup(GetPlayerName(tmp));
    }
    names = g_slist_append(names, text);
    i++;
  }
  display_select_list(names);

  if (Prompt) {
    attrset(PromptAttr);
    mvaddstr(get_prompt_line(), 10, Prompt);
    attrset(TextAttr);
  }
  if (Select) {
    curs_set(1);
    attrset(TextAttr);
    c = 0;
    while (c < 'A' || c >= 'A' + i) {
      c = bgetch();
      c = toupper(c);
    }
    if (Prompt)
      addch((guint)c);
    list = FirstClient;
    while (c >= 'A') {
      if (list != FirstClient)
        list = g_slist_next(list);
      tmp = (Player *)list->data;
      while (strcmp(GetPlayerName(tmp), GetPlayerName(Play)) == 0) {
        list = g_slist_next(list);
        tmp = (Player *)list->data;
      }
      c--;
    }
    return tmp;
  } else {
    nice_wait();
  }
  return NULL;
}

/* 
 * Displays the given "prompt" (if non-NULL) at coordinates sx,sy and
 * allows the user to input a string, which is returned. This is a
 * dynamically allocated string, and so must be freed by the calling
 * routine. If "digitsonly" is TRUE, the user will be permitted only to
 * input numbers, although the suffixes m and k are allowed (the
 * strtoprice routine understands this notation for a 1000000 or 1000
 * multiplier) as well as a decimal point (. or ,)
 * If "displaystr" is non-NULL, it is taken as a default response.
 * If "passwdchar" is non-zero, it is displayed instead of the user's
 * keypresses (e.g. for entering passwords)
 */
char *nice_input(char *prompt, int sy, int sx, gboolean digitsonly,
                 char *displaystr, char passwdchar)
{
  int ibyte, ichar, x;
  gunichar c;
  gboolean DecimalPoint, Suffix;
  GString *text;

  DecimalPoint = Suffix = FALSE;

  x = sx;
  move(sy, x);
  if (prompt) {
    attrset(PromptAttr);
    addstr(prompt);
    x += strcharlen(prompt);
  }
  attrset(TextAttr);
  if (displaystr) {
    if (passwdchar) {
      int i;
      for (i = strcharlen(displaystr); i; i--)
        addch((guint)passwdchar);
    } else {
      addstr(displaystr);
    }
    ibyte = strlen(displaystr);
    ichar = strcharlen(displaystr);
    text = g_string_new(displaystr);
  } else {
    ibyte = ichar = 0;
    text = g_string_new("");
  }

  curs_set(1);
  do {
    move(sy + (x + ichar) / Width, (x + ichar) % Width);
    c = bgetch();
    if ((c == 8 || c == KEY_BACKSPACE || c == 127) && ichar > 0) {
      move(sy + (x + ichar - 1) / Width, (x + ichar - 1) % Width);
      addch(' ');
      ichar--;
      if (LocaleIsUTF8) {
        char *p = g_utf8_find_prev_char(text->str, text->str+ibyte);
        assert(p);
        ibyte = p - text->str;
      } else {
        ibyte--;
      }
      if (DecimalPoint && text->str[ibyte] == '.')
        DecimalPoint = FALSE;
      if (Suffix)
        Suffix = FALSE;
      g_string_truncate(text, ibyte);
    } else if (!Suffix) {
      if ((digitsonly && c >= '0' && c <= '9') ||
          (!digitsonly && c >= 32 && c != '^' && c != 127)) {
	if (LocaleIsUTF8) {
          char utf8buf[20];
          gint utf8len = g_unichar_to_utf8(c, utf8buf);
          utf8buf[utf8len] = '\0';
          ibyte += utf8len;
          g_string_append(text, utf8buf);
          if (passwdchar) {
            addch((guint)passwdchar);
          } else {
            addstr(utf8buf);
          }
        } else {
          g_string_append_c(text, c);
          ibyte++;
          addch((guint)passwdchar ? passwdchar : c);
        }
        ichar++;
      } else if (digitsonly && (c == '.' || c == ',') && !DecimalPoint) {
        g_string_append_c(text, '.');
        ibyte++;
        ichar++;
        addch((guint)passwdchar ? passwdchar : c);
        DecimalPoint = TRUE;
      } else if (digitsonly
                 && (c == 'M' || c == 'm' || c == 'k' || c == 'K')
                 && !Suffix) {
        g_string_append_c(text, c);
        ibyte++;
        ichar++;
        addch((guint)passwdchar ? passwdchar : c);
        Suffix = TRUE;
      }
    }
  } while (c != '\n' && c != KEY_ENTER);
  curs_set(0);
  move(sy, x);
  return g_string_free(text, FALSE);
}

static void DisplayDrugsHere(Player *Play)
{
  int NumDrugsHere, i, c;
  gchar *text;
  GSList *names = NULL;

  attrset(TextAttr);
  NumDrugsHere = 0;
  for (i = 0; i < NumDrug; i++) {
    if (Play->Drugs[i].Price > 0) {
      NumDrugsHere++;
    }
  }
  clear_bottom();
  /* Display of drug prices (%tde="drugs" by default) */
  text = dpg_strdup_printf(_("Hey dude, the prices of %tde here are:"),
                           Names.Drugs);
  mvaddstr(get_ui_area_top(), 1, text);
  g_free(text);
  for (c = 0, i = GetNextDrugIndex(-1, Play);
       c < NumDrugsHere && i != -1;
       c++, i = GetNextDrugIndex(i, Play)) {
    char *price = FormatPrice(Play->Drugs[i].Price);
    GString *str = g_string_new(NULL);
    /* List of individual drug names for selection (%tde="Opium" etc.
       by default) */
    dpg_string_printf(str, _("%/Drug Select/%c. %tde"), 'A' + c, Drug[i].Name);
    g_string_pad_or_truncate_to_charlen(str, 22 - strcharlen(price));
    g_string_append(str, price);
    g_free(price);
    names = g_slist_append(names, g_string_free(str, FALSE));
  }
  display_select_list(names);
  attrset(PromptAttr);
}

/* 
 * Loop which handles the user playing an interactive game (i.e. "Play"
 * is a client connected to a server, either locally or remotely)
 * dopewars is essentially server-driven, so this loop simply has to
 * make the screen look pretty, respond to user keypresses, and react
 * to messages from the server.
 */
static void Curses_DoGame(Player *Play)
{
  gchar *buf, *OldName, *TalkMsg;
  GString *text;
  int i, c;
  char IsCarrying;

#if defined(NETWORKING) || defined(HAVE_SELECT)
  fd_set readfs;
#endif
#ifdef NETWORKING
  fd_set writefs;
  gboolean DoneOK;
  gchar *pt;
  gboolean justconnected = FALSE;
#endif
  int MaxSock;
  char HaveWorthless;
  Player *tmp;
  struct sigaction sact;

  DisplayMode = DM_NONE;
  QuitRequest = FALSE;

  ResizedFlag = 0;
  sact.sa_handler = ResizeHandle;
  sact.sa_flags = 0;
  sigemptyset(&sact.sa_mask);
  if (sigaction(SIGWINCH, &sact, NULL) == -1) {
    g_warning(_("Cannot install SIGWINCH interrupt handler!"));
  }
  OldName = g_strdup(GetPlayerName(Play));
  attrset(TextAttr);
  clear_screen();
  display_message(NULL);
  DisplayFightMessage(Play, NULL);
  print_status(Play, TRUE);

  attrset(TextAttr);
  clear_bottom();
  buf = NULL;
  if (PlayerName && PlayerName[0]) {
    buf = g_strdup(PlayerName);
  } else {
    do {
      g_free(buf);
      buf = nice_input(_("Hey dude, what's your name? "),
                       get_ui_area_top() + 1, 1, FALSE, OldName, '\0');
    } while (buf[0] == 0);
  }
#ifdef NETWORKING
  if (WantNetwork) {
    if (!ConnectToServer(Play)) {
      end_curses();
      exit(1);
    }
    justconnected = TRUE;
  }
#endif /* NETWORKING */
  print_status(Play, TRUE);
  display_message("");

  InitAbilities(Play);
  SendAbilities(Play);
  StripTerminators(buf);
  SetPlayerName(Play, buf);
  SendNullClientMessage(Play, C_NONE, C_NAME, NULL, buf);
  g_free(buf);
  g_free(OldName);
  SoundPlay(Sounds.StartGame);

  text = g_string_new("");

  while (1) {
    if (Play->Health == 0)
      DisplayMode = DM_NONE;
    HaveWorthless = 0;
    IsCarrying = 0;
    for (i = 0; i < NumDrug; i++) {
      if (Play->Drugs[i].Carried > 0) {
        IsCarrying = 1;
        if (Play->Drugs[i].Price == 0) {
          HaveWorthless = 1;
        }
      }
    }
    switch (DisplayMode) {
    case DM_STREET:
      DisplayDrugsHere(Play);
      /* Prompts for "normal" actions in curses client */
      g_string_assign(text, _("Will you B>uy"));
      if (IsCarrying)
        g_string_append(text, _(", S>ell"));
      if (HaveWorthless && !WantAntique)
        g_string_append(text, _(", D>rop"));
      if (Network)
        g_string_append(text, _(", T>alk, P>age"));
      g_string_append(text, _(", L>ist"));
      if (!WantAntique && (Play->Bitches.Carried > 0 ||
                           Play->Flags & SPYINGON)) {
        g_string_append(text, _(", G>ive"));
      }
      if (Play->Flags & FIGHTING) {
        g_string_append(text, _(", F>ight"));
      } else {
        g_string_append(text, _(", J>et"));
      }
      g_string_append(text, _(", or Q>uit? "));
      mvaddcentstr(get_prompt_line(), text->str);
      attrset(TextAttr);
      curs_set(1);
      break;
    case DM_FIGHT:
      DisplayFightMessage(Play, "");
      attrset(PromptAttr);
      /* Prompts for actions during fights in curses client */
      g_string_assign(text, _("Do you "));
      if (CanFire) {
        if (TotalGunsCarried(Play) > 0) {
          g_string_append(text, _("F>ight, "));
        } else {
          g_string_append(text, _("S>tand, "));
        }
      }
      if (fp != F_LASTLEAVE)
        g_string_append(text, _("R>un, "));
      if (!RunHere || fp == F_LASTLEAVE)
        /* (%tde = "drugs" by default here) */
        dpg_string_append_printf(text, _("D>eal %tde, "), Names.Drugs);
      g_string_append(text, _("or Q>uit? "));
      mvaddcentstr(get_prompt_line(), text->str);
      attrset(TextAttr);
      curs_set(1);
      break;
    case DM_DEAL:
      attrset(TextAttr);
      clear_bottom();
      mvaddstr(16, 1, "Your trade:-");
      mvaddstr(19, 1, "His trade:-");
      g_string_assign(text, "Do you A>dd, R>emove, O>K, D>eal ");
      g_string_append(text, Names.Drugs);
      g_string_append(text, ", or Q>uit? ");
      attrset(PromptAttr);
      mvaddcentstr(get_prompt_line(), text->str);
      attrset(TextAttr);
      curs_set(1);
      break;
    case DM_NONE:
      break;
    }
    refresh();

    if (QuitRequest)
      return;
#ifdef NETWORKING
    FD_ZERO(&readfs);
    FD_ZERO(&writefs);
    FD_SET(0, &readfs);
    MaxSock = 1;
    if (Client) {
      if (justconnected) {
        /* Deal with any messages that came in while we were connect()ing */
        justconnected = FALSE;
        while ((pt = GetWaitingPlayerMessage(Play)) != NULL) {
          HandleClientMessage(pt, Play);
          g_free(pt);
        }
        if (QuitRequest)
          return;
      }
      SetSelectForNetworkBuffer(&Play->NetBuf, &readfs, &writefs,
                                NULL, &MaxSock);
    }
    if (bselect(MaxSock, &readfs, &writefs, NULL, NULL) == -1) {
      if (errno == EINTR) {
        CheckForResize(Play);
        continue;
      }
      perror("bselect");
      exit(1);
    }
    if (Client) {
      if (RespondToSelect(&Play->NetBuf, &readfs, &writefs, NULL, &DoneOK)) {
        while ((pt = GetWaitingPlayerMessage(Play)) != NULL) {
          HandleClientMessage(pt, Play);
          g_free(pt);
        }
        if (QuitRequest)
          return;
      }
      if (!DoneOK) {
        attrset(TextAttr);
        clear_line(get_prompt_line());
        mvaddstr(get_prompt_line(), 0,
	         _("Connection to server lost! "
                   "Reverting to single player mode"));
        nice_wait();
        SwitchToSinglePlayer(Play);
        print_status(Play, TRUE);
      }
    }
    if (FD_ISSET(0, &readfs)) {
#elif defined(HAVE_SELECT)
    FD_ZERO(&readfs);
    FD_SET(0, &readfs);
    MaxSock = 1;
    if (bselect(MaxSock, &readfs, NULL, NULL, NULL) == -1) {
      if (errno == EINTR) {
        CheckForResize(Play);
        continue;
      }
      perror("bselect");
      exit(1);
    }
#endif /* NETWORKING */
    if (DisplayMode == DM_STREET) {
      /* N.B. You must keep the order of these keys the same as the
         original when you translate (B>uy, S>ell, D>rop, T>alk, P>age,
         L>ist, G>ive errand, F>ight, J>et, Q>uit) */
      c = GetKey(N_("BSDTPLGFJQ"), TRUE, FALSE, FALSE);

    } else if (DisplayMode == DM_FIGHT) {
      /* N.B. You must keep the order of these keys the same as the
         original when you translate (D>eal drugs, R>un, F>ight, S>tand,
         Q>uit) */
      c = GetKey(N_("DRFSQ"), TRUE, FALSE, FALSE);

    } else
      c = 0;
#if ! (defined(NETWORKING) || defined(HAVE_SELECT))
    CheckForResize(Play);
#endif
    if (DisplayMode == DM_STREET) {
      if (c == 'J' && !(Play->Flags & FIGHTING)) {
        jet(Play, TRUE);
      } else if (c == 'F' && Play->Flags & FIGHTING) {
        DisplayMode = DM_FIGHT;
      } else if (c == 'T' && Play->Flags & TRADING) {
        DisplayMode = DM_DEAL;
      } else if (c == 'B') {
        DealDrugs(Play, TRUE);
      } else if (c == 'S' && IsCarrying) {
        DealDrugs(Play, FALSE);
      } else if (c == 'D' && HaveWorthless && !WantAntique) {
        DropDrugs(Play);
      } else if (c == 'G' && !WantAntique &&
                 (Play->Bitches.Carried > 0 || Play->Flags & SPYINGON)) {
        GiveErrand(Play);
      } else if (c == 'Q') {
        if (want_to_quit() == 1) {
          DisplayMode = DM_NONE;
          clear_bottom();
          SendClientMessage(Play, C_NONE, C_WANTQUIT, NULL, NULL);
        }
      } else if (c == 'L') {
        if (Network) {
          attrset(PromptAttr);
          mvaddstr(get_prompt_line() + 1, 20,
                   _("List what? P>layers or S>cores? "));
          /* P>layers, S>cores */
          i = GetKey(N_("PS"), TRUE, FALSE, FALSE);
          if (i == 'P') {
            ListPlayers(Play, FALSE, NULL);
          } else if (i == 'S') {
            DisplayMode = DM_NONE;
            SendClientMessage(Play, C_NONE, C_REQUESTSCORE, NULL, NULL);
          }
        } else {
          DisplayMode = DM_NONE;
          SendClientMessage(Play, C_NONE, C_REQUESTSCORE, NULL, NULL);
        }
      } else if (c == 'P' && Network) {
        tmp = ListPlayers(Play, TRUE,
                          _("Whom do you want to page "
                            "(talk privately to) ? "));
        if (tmp) {
          attrset(TextAttr);
          clear_line(get_prompt_line());
          /* Prompt for sending player-player messages */
          TalkMsg = nice_input(_("Talk: "), get_prompt_line(), 0, FALSE,
                               NULL, '\0');
          if (TalkMsg[0]) {
            SendClientMessage(Play, C_NONE, C_MSGTO, tmp, TalkMsg);
            buf = g_strdup_printf("%s->%s: %s", GetPlayerName(Play),
                                  GetPlayerName(tmp), TalkMsg);
            display_message(buf);
            g_free(buf);
          }
          g_free(TalkMsg);
        }
      } else if (c == 'T' && Client) {
        attrset(TextAttr);
        clear_line(get_prompt_line());
        TalkMsg = nice_input(_("Talk: "), get_prompt_line(), 0,
                             FALSE, NULL, '\0');
        if (TalkMsg[0]) {
          SendClientMessage(Play, C_NONE, C_MSG, NULL, TalkMsg);
          buf = g_strdup_printf("%s: %s", GetPlayerName(Play), TalkMsg);
          display_message(buf);
          g_free(buf);
        }
        g_free(TalkMsg);
      }
    } else if (DisplayMode == DM_FIGHT) {
      switch (c) {
      case 'D':
        if (!RunHere || fp == F_LASTLEAVE) {
          DisplayMode = DM_STREET;
          if (!(Play->Flags & FIGHTING) && HaveAbility(Play, A_DONEFIGHT)) {
            SendClientMessage(Play, C_NONE, C_DONE, NULL, NULL);
          }
        }
        break;
      case 'R':
        if (RunHere) {
          SendClientMessage(Play, C_NONE, C_FIGHTACT, NULL, "R");
        } else {
          jet(Play, TRUE);
        }
        break;
      case 'F':
        if (TotalGunsCarried(Play) > 0 && CanFire) {
          buf = g_strdup_printf("%c", c);
          Play->Flags &= ~CANSHOOT;
          SendClientMessage(Play, C_NONE, C_FIGHTACT, NULL, buf);
          g_free(buf);
        }
        break;
      case 'S':
        if (TotalGunsCarried(Play) == 0 && CanFire) {
          buf = g_strdup_printf("%c", c);
          Play->Flags &= ~CANSHOOT;
          SendClientMessage(Play, C_NONE, C_FIGHTACT, NULL, buf);
          g_free(buf);
        }
        break;
      case 'Q':
        if (want_to_quit() == 1) {
          DisplayMode = DM_NONE;
          clear_bottom();
          SendClientMessage(Play, C_NONE, C_WANTQUIT, NULL, NULL);
        }
        break;
      }
    } else if (DisplayMode == DM_DEAL) {
      switch (c) {
      case 'D':
        DisplayMode = DM_STREET;
        break;
      case 'Q':
        if (want_to_quit() == 1) {
          DisplayMode = DM_NONE;
          clear_bottom();
          SendClientMessage(Play, C_NONE, C_WANTQUIT, NULL, NULL);
        }
        break;
      }
    }
#ifdef NETWORKING
    }
#endif
    curs_set(0);
  }
  g_string_free(text, TRUE);
}

void CursesLoop(struct CMDLINE *cmdline)
{
  char c;
  Player *Play;

#ifdef CYGWIN
  /* On Windows, force UTF-8 rather than the non-Unicode codepage */
  bind_textdomain_codeset(PACKAGE, "UTF-8");
  Conv_SetInternalCodeset("UTF-8");
  LocaleIsUTF8 = TRUE;
  WantUTF8Errors(TRUE);
#endif

  InitConfiguration(cmdline);
  if (!CheckHighScoreFileConfig())
    return;

  WantColor = cmdline->color;
  WantNetwork = cmdline->network;

  /* Save the configuration, so we can restore those elements that get
   * overwritten when we connect to a dopewars server */
  BackupConfig();

  start_curses();
#ifdef NETWORKING
  CurlInit(&MetaConn);
#endif
  Width = COLS;
  Depth = LINES;

  /* Set up message handlers */
  ClientMessageHandlerPt = HandleClientMessage;

  /* Make the GLib log messages display nicely */
  g_log_set_handler(NULL,
                    G_LOG_LEVEL_MESSAGE | G_LOG_LEVEL_WARNING,
                    LogMessage, NULL);

  SoundOpen(cmdline->plugin);
  SoundEnable(UseSounds);

  display_intro();

  Play = g_new(Player, 1);
  FirstClient = AddPlayer(0, Play, FirstClient);
  do {
    Curses_DoGame(Play);
    SoundPlay(Sounds.EndGame);
    ShutdownNetwork(Play);
    CleanUpServer();
    RestoreConfig();
    attrset(TextAttr);
    mvaddstr(get_prompt_line() + 1, 20, _("Play again? "));
    c = GetKey(N_("YN"), TRUE, TRUE, FALSE);
  } while (c == 'Y');
  FirstClient = RemovePlayer(Play, FirstClient);
  end_curses();
#ifdef NETWORKING
  CurlCleanup(&MetaConn);
#endif
}
