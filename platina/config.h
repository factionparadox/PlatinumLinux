/* platina settings. Edit, then rebuild: make && make install */

/* the text: a fontconfig name. The size is in points, so Xft.dpi scales it */
static const char *font = "Fira Mono:size=10:antialias=true:autohint=true";
/* the scroll bar and the menu: sizes at 1x, doubled on a HiDPI screen */
static const char *chromefont = "ChicagoFLF:pixelsize=12:antialias=true";

/* the space between the text and the window's edge, at 1x */
static const int pad = 4;

/* what programs are told the terminal is */
static const char *termname = "xterm-256color";

/* lines kept for scrolling back */
static const int scrollback = 10000;

static const int tabspaces = 8;

/* Platinum: black text on soft platinum grey, muted OS 9 colours */
static const char *palette[16] = {
	"#000000", "#AA0000", "#007700", "#806000",
	"#2222AA", "#882288", "#006677", "#555555",
	"#6E6E6E", "#DD2222", "#119911", "#AA8800",
	"#5555CC", "#7777DD", "#0099AA", "#222222",
};
static const char *col_fg     = "#000000";
static const char *col_bg     = "#E4E4E4";
static const char *col_cursor = "#000000";
static const char *col_select = "#CCCCFF"; /* Mac OS highlight lavender */

/* the scroll bar and the menu, as in Discovery */
static const char *col_face   = "#DDDDDD";
static const char *col_light  = "#FFFFFF";
static const char *col_shadow = "#888888";
static const char *col_dark   = "#555555";
static const char *col_track  = "#BBBBBB";
static const char *col_black  = "#000000";
static const char *col_hilite = "#CCCCFF";

/* a double click selects a word: these end one */
static const char *worddelim = " \t`'\"()[]{}<>|;,";

/* milliseconds */
static const int dbltime   = 400;  /* between clicks of a double click */
static const int blinktime = 600;  /* blinking cursors                 */

/* lines the mouse wheel scrolls */
static const int wheellines = 3;

/* 0 to 100; platinum-bell turns the bell into the alert sound */
static const int bellvolume = 100;
