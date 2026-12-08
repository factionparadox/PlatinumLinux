/* platina: Platinum Linux's terminal.
 *
 * An X11 terminal emulator in one file: a pseudo-terminal running the shell,
 * an xterm-compatible escape-sequence interpreter (TERM=xterm-256color),
 * scrollback, selection and the clipboard, and Platinum's Mac OS 9 scroll
 * bar and contextual menu. Box-drawing and block characters are drawn
 * rather than taken from the font, so lines meet and half-block pictures
 * (like fastfetch's penguin) have no seams.
 *
 * See config.h for the font, colours and the rest. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <pty.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>

#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>

#include "config.h"
#include "boxtab.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(x, a, b) ((x) < (a) ? (a) : (x) > (b) ? (b) : (x))
#define P(n) ((int)(n) * S)

typedef uint32_t Rune;

/* ------------------------------------------------------------ the grid */

enum {
	A_BOLD = 1, A_FAINT = 2, A_ITALIC = 4, A_UNDER = 8, A_BLINK = 16,
	A_REVERSE = 32, A_INVIS = 64, A_STRUCK = 128,
	A_WIDE = 256,   /* the left half of a double-width character */
	A_WDUMMY = 512, /* its right half */
	A_WRAP = 1024,  /* (on a line's last cell) the line runs on to the next */
};

/* a colour: an index into pal[], or TRUECOL | 0xRRGGBB */
#define TRUECOL (1u << 24)
enum { C_FG = 256, C_BG, C_CURSOR, NPAL };

typedef struct {
	Rune u;
	uint32_t fg, bg;
	uint16_t a;
} Cell;

enum { CS_USA, CS_GRAPHIC };

typedef struct {
	int x, y;
	Cell tmpl;     /* what's printed next looks like this */
	int wrapnext;  /* at the right edge; the next character wraps */
	int origin;    /* DECOM */
	int cs[4], gl; /* character sets G0-G3, which is in use */
} TCursor;

enum {
	M_WRAP = 1 << 0, M_INSERT = 1 << 1, M_APPCURSOR = 1 << 2,
	M_APPKEYPAD = 1 << 3, M_HIDE = 1 << 4, M_REVERSE = 1 << 5,
	M_LNM = 1 << 6, M_BRACKET = 1 << 7, M_FOCUS = 1 << 8,
	M_ALTSCROLL = 1 << 9, M_MX10 = 1 << 10, M_MBTN = 1 << 11,
	M_MDRAG = 1 << 12, M_MANY = 1 << 13, M_MSGR = 1 << 14,
	M_SYNC = 1 << 15,
};
#define M_MOUSE (M_MX10 | M_MBTN | M_MDRAG | M_MANY)

static struct {
	int rows, cols;
	Cell **line, **alt; /* the screen showing, and the other one */
	int isalt;
	TCursor c, saved[2]; /* DECSC, one per screen */
	int top, bot;       /* scrolling region */
	char *tabs;
	int mode;
	int cshape;         /* DECSCUSR: 0-1 blinking block, 2 block, 3-4 underline, 5-6 bar */
	Rune lastc;         /* for REP */
} t;

/* scrollback: a ring of lines, each as wide as the screen was */
typedef struct {
	Cell *c;
	int n;
} HLine;
static HLine *hist;
static int hcap, hn, hhead;
static int scr; /* lines scrolled back */

/* the palette, as 0xRRGGBB */
static uint32_t pal[NPAL];
static uint32_t rgb_select;

/* ------------------------------------------------------------ X */

static Display *dpy;
static int xscr, S = 1, W, H, depth;
static Visual *visual;
static Colormap cmap;
static Window win;
static Pixmap buf;
static GC gc;
static XftDraw *xd;
static XIM xim;
static XIC xic;
static Cursor ccur;
static Atom a_wmproto, a_wmdelete, a_netname, a_netpid, a_utf8, a_targets,
	a_clipboard, a_incr, a_text, a_textplain, a_selprop;
static Time lasttime;
static int focused = 1;

static XftFont *fonts[4];     /* regular, bold, italic, bold italic */
static FcPattern *fontpat[4]; /* what was asked for, to find fallbacks */
static XftFont *fchrome;
static double fontsize, deffontsize;
static int cw, ch, ascent;    /* the cell, and the baseline in it */

static struct {
	XftFont *f;
	int style;
} fallback[64];
static int nfallback;
static Rune missing[64];
static int nmissing;

static char *dirty;
static int fullredraw = 1, needdraw = 1;
static int ocx = -1, ocy = -1; /* where the cursor was drawn */
static int blinkon = 1;
static long long nextblink;

/* the scroll bar */
#define SBW P(16)
enum { SB_NONE, SB_UP, SB_DOWN, SB_PGUP, SB_PGDN, SB_THUMB };
static struct {
	int press, inside, grab;
	long long next;
} sb;

/* the contextual menu */
enum { MN_COPY = 1, MN_PASTE, MN_SELALL, MN_CLEAR, MN_RESET, MN_BIGGER, MN_SMALLER, MN_ACTUAL };
static struct {
	int open, x, y, w, h, n, hover, sticky;
	long long opened;
	const char *label[16];
	int act[16], on[16];
} menu;

/* the selection, in absolute line numbers: 0 is the screen's top line,
 * -1 the newest line of scrollback */
enum { SEL_CHAR, SEL_WORD, SEL_LINE };
typedef struct { int x, y; } Pt;
static struct {
	int on, mode, dragging;
	Pt ob, oe;    /* where it started and where it is */
	Pt nb, ne;    /* the same in order, snapped to words or lines */
} sel;
static long long lastclick;
static int clicks, clickx, clicky;
static int autoscroll;
static char *primary, *clipboard;
static struct {
	char *data;
	size_t len;
	int incr;
	Atom which;
} pasting;

/* the pseudo-terminal */
static int ttyfd = -1;
static pid_t child;
static volatile sig_atomic_t gotchld;
static char *outbuf;
static size_t outlen, outcap;
static long long drawdue, firstpending, syncstart;

/* the escape-sequence parser */
enum { S_GROUND, S_ESC, S_CSI, S_OSC, S_STR, S_CHARSET, S_HASH, S_SKIP1 };
static struct {
	int state;
	int priv, inter;
	int np, p[32];
	unsigned char sub[32];
	int csn;
	char str[8192];
	int slen, stresc, strbel;
} ps;
static struct {
	unsigned need;
	Rune cp;
} utf;

/* options */
static char *opt_class = "Platina", *opt_name = "platina", *opt_title = "Terminal",
            *opt_font, *opt_dir;
static char **opt_cmd;

static void draw(void);
static void tresize(int cols, int rows);
static void ttywrite(const char *s, size_t n);
static void selclear(void);
static void setselection(Atom which, char *text);

/* ------------------------------------------------------------ odds and ends */

static void __attribute__((noreturn))
die(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

static void *
xmalloc(size_t n)
{
	void *p = malloc(n ? n : 1);
	if (!p)
		die("platina: out of memory");
	return p;
}

static void *
xrealloc(void *p, size_t n)
{
	if (!(p = realloc(p, n ? n : 1)))
		die("platina: out of memory");
	return p;
}

static long long
nowms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static int
utf8enc(Rune u, char *s)
{
	if (u < 0x80) { s[0] = u; return 1; }
	if (u < 0x800) { s[0] = 0xc0 | u >> 6; s[1] = 0x80 | (u & 0x3f); return 2; }
	if (u < 0x10000) {
		s[0] = 0xe0 | u >> 12; s[1] = 0x80 | (u >> 6 & 0x3f); s[2] = 0x80 | (u & 0x3f);
		return 3;
	}
	s[0] = 0xf0 | u >> 18; s[1] = 0x80 | (u >> 12 & 0x3f);
	s[2] = 0x80 | (u >> 6 & 0x3f); s[3] = 0x80 | (u & 0x3f);
	return 4;
}

static uint32_t
parsecolour(const char *spec, int *ok)
{
	XColor c;
	*ok = XParseColor(dpy, cmap, spec, &c);
	return (c.red >> 8) << 16 | (c.green >> 8) << 8 | c.blue >> 8;
}

static void
resetpalette(int i)
{
	static const int lv[6] = { 0, 95, 135, 175, 215, 255 };
	int ok;
	if (i < 16)
		pal[i] = parsecolour(palette[i], &ok);
	else if (i < 232) {
		int n = i - 16;
		pal[i] = lv[n / 36] << 16 | lv[n / 6 % 6] << 8 | lv[n % 6];
	} else if (i < 256) {
		int g = 8 + (i - 232) * 10;
		pal[i] = g << 16 | g << 8 | g;
	} else if (i == C_FG)
		pal[i] = parsecolour(col_fg, &ok);
	else if (i == C_BG)
		pal[i] = parsecolour(col_bg, &ok);
	else if (i == C_CURSOR)
		pal[i] = parsecolour(col_cursor, &ok);
}

static uint32_t
rgbof(uint32_t c)
{
	if (c & TRUECOL)
		return c & 0xffffff;
	if (t.mode & M_REVERSE) {
		if (c == C_FG)
			return pal[C_BG];
		if (c == C_BG)
			return pal[C_FG];
	}
	return pal[c < NPAL ? c : C_FG];
}

static uint32_t
blend(uint32_t a, uint32_t b, int pct) /* pct% of a over b */
{
	uint32_t r = 0;
	int sh;
	for (sh = 0; sh <= 16; sh += 8) {
		int x = a >> sh & 255, y = b >> sh & 255;
		r |= (uint32_t)((x * pct + y * (100 - pct)) / 100) << sh;
	}
	return r;
}

static XftColor
xcol(uint32_t rgb)
{
	XRenderColor rc = {
		(rgb >> 16 & 255) * 257, (rgb >> 8 & 255) * 257, (rgb & 255) * 257, 0xffff
	};
	XftColor c;
	XftColorAllocValue(dpy, visual, cmap, &rc, &c);
	return c;
}

static void
rect(int x, int y, int w, int h, uint32_t rgb)
{
	XftColor c;
	if (w <= 0 || h <= 0)
		return;
	c = xcol(rgb);
	XftDrawRect(xd, &c, x, y, w, h);
}

static uint32_t
hexrgb(const char *s)
{
	int ok;
	return parsecolour(s, &ok);
}

/* ------------------------------------------------------------ scrollback */

static Cell *
lineat(int a, int *n)
{
	if (a >= 0 && a < t.rows) {
		*n = t.cols;
		return t.line[a];
	}
	if (a < 0 && -a <= hn) {
		HLine *h = &hist[(hhead + a + hcap) % hcap];
		*n = h->n;
		return h->c;
	}
	*n = 0;
	return NULL;
}

static void
pushhist(Cell *src)
{
	HLine *h;
	if (!hcap)
		return;
	h = &hist[hhead];
	if (h->n != t.cols) {
		h->c = xrealloc(h->c, t.cols * sizeof(Cell));
		h->n = t.cols;
	}
	memcpy(h->c, src, t.cols * sizeof(Cell));
	hhead = (hhead + 1) % hcap;
	if (hn < hcap)
		hn++;
	/* everything moved up a line */
	if (sel.on || sel.dragging) {
		sel.ob.y--; sel.oe.y--; sel.nb.y--; sel.ne.y--;
		if (sel.nb.y < -hn)
			selclear();
	}
	if (scr > 0)
		scr = MIN(scr + 1, hn);
}

static void
clearhist(void)
{
	hn = 0;
	scr = 0;
	selclear();
	fullredraw = 1;
}

/* ------------------------------------------------------------ the terminal */

static void
setdirty(int y0, int y1)
{
	int y;
	for (y = MAX(y0, 0); y <= y1 && y < t.rows; y++)
		dirty[y] = 1;
	needdraw = 1;
}

static void
alldirty(void)
{
	setdirty(0, t.rows - 1);
}

/* output touched lines y0..y1 of the screen: a selection there is stale */
static void
touched(int y0, int y1)
{
	if (sel.on && !(sel.ne.y < y0 || sel.nb.y > y1))
		selclear();
}

static Cell
blank(void)
{
	Cell c = { ' ', t.c.tmpl.fg, t.c.tmpl.bg, 0 };
	return c;
}

static void
clearregion(int x0, int y0, int x1, int y1)
{
	int x, y;
	Cell b = blank();
	x0 = CLAMP(x0, 0, t.cols - 1); x1 = CLAMP(x1, 0, t.cols - 1);
	y0 = CLAMP(y0, 0, t.rows - 1); y1 = CLAMP(y1, 0, t.rows - 1);
	if (x0 > x1 || y0 > y1)
		return;
	touched(y0, y1);
	for (y = y0; y <= y1; y++)
		for (x = x0; x <= x1; x++)
			t.line[y][x] = b;
	setdirty(y0, y1);
}

static void
scrollup(int orig, int n, int tohist)
{
	int i;
	Cell *tmp[n > 0 ? n : 1];
	if (orig < t.top || orig > t.bot)
		return;
	n = CLAMP(n, 0, t.bot - orig + 1);
	if (!n)
		return;
	if (tohist && orig == 0 && !t.isalt) {
		for (i = 0; i < n; i++)
			pushhist(t.line[i]);
	} else
		touched(orig, t.bot);
	for (i = 0; i < n; i++)
		tmp[i] = t.line[orig + i];
	memmove(&t.line[orig], &t.line[orig + n], (t.bot - orig + 1 - n) * sizeof(Cell *));
	for (i = 0; i < n; i++)
		t.line[t.bot - n + 1 + i] = tmp[i];
	clearregion(0, t.bot - n + 1, t.cols - 1, t.bot);
	setdirty(orig, t.bot);
}

static void
scrolldown(int orig, int n)
{
	int i;
	Cell *tmp[n > 0 ? n : 1];
	if (orig < t.top || orig > t.bot)
		return;
	n = CLAMP(n, 0, t.bot - orig + 1);
	if (!n)
		return;
	touched(orig, t.bot);
	for (i = 0; i < n; i++)
		tmp[i] = t.line[t.bot - n + 1 + i];
	memmove(&t.line[orig + n], &t.line[orig], (t.bot - orig + 1 - n) * sizeof(Cell *));
	for (i = 0; i < n; i++)
		t.line[orig + i] = tmp[i];
	clearregion(0, orig, t.cols - 1, orig + n - 1);
	setdirty(orig, t.bot);
}

static void
moveto(int x, int y)
{
	int lo = 0, hi = t.rows - 1;
	if (t.c.origin) {
		lo = t.top;
		hi = t.bot;
	}
	setdirty(t.c.y, t.c.y);
	t.c.x = CLAMP(x, 0, t.cols - 1);
	t.c.y = CLAMP(y, lo, hi);
	t.c.wrapnext = 0;
	setdirty(t.c.y, t.c.y);
}

/* CUP and friends: rows count from the region's top in origin mode */
static void
moveabs(int x, int y)
{
	moveto(x, y + (t.c.origin ? t.top : 0));
}

/* CUU/CUD: stop at the region's edges if the cursor is inside it */
static void
movevert(int dy)
{
	int lo = 0, hi = t.rows - 1, y = t.c.y + dy;
	if (t.c.y >= t.top && t.c.y <= t.bot) {
		lo = t.top;
		hi = t.bot;
	}
	setdirty(t.c.y, t.c.y);
	t.c.y = CLAMP(y, lo, hi);
	t.c.wrapnext = 0;
	setdirty(t.c.y, t.c.y);
}

static void
newline(int cr)
{
	if (t.c.y == t.bot)
		scrollup(t.top, 1, 1);
	else if (t.c.y < t.rows - 1)
		moveto(t.c.x, t.c.y + 1);
	if (cr)
		t.c.x = 0;
	t.c.wrapnext = 0;
	setdirty(t.c.y, t.c.y);
}

static void
revindex(void)
{
	if (t.c.y == t.top)
		scrolldown(t.top, 1);
	else
		moveto(t.c.x, t.c.y - 1);
}

static void
savecursor(void)
{
	t.saved[t.isalt] = t.c;
}

static void
restorecursor(void)
{
	TCursor c = t.saved[t.isalt];
	t.c = c;
	moveto(c.x, c.y);
	t.c.wrapnext = c.wrapnext;
}

static void
resettabs(void)
{
	int i;
	for (i = 0; i < t.cols; i++)
		t.tabs[i] = i && i % tabspaces == 0;
}

static void
swapscreen(void)
{
	Cell **tmp = t.line;
	t.line = t.alt;
	t.alt = tmp;
	t.isalt ^= 1;
	scr = 0;
	selclear();
	fullredraw = 1;
	alldirty();
}

static void
treset(void)
{
	Cell d = { ' ', C_FG, C_BG, 0 };
	int i;
	memset(&t.c, 0, sizeof t.c);
	t.c.tmpl = d;
	t.mode = M_WRAP | M_ALTSCROLL;
	t.cshape = 2;
	t.top = 0;
	t.bot = t.rows - 1;
	resettabs();
	for (i = 0; i < NPAL; i++)
		resetpalette(i);
	if (t.isalt)
		swapscreen();
	clearregion(0, 0, t.cols - 1, t.rows - 1);
	swapscreen();
	clearregion(0, 0, t.cols - 1, t.rows - 1);
	swapscreen();
	t.saved[0] = t.saved[1] = t.c;
	fullredraw = 1;
}

/* a character, written where the cursor is; tidies up any double-width
 * character it lands on half of */
static void
setchar(Rune u, int wide)
{
	Cell *l = t.line[t.c.y];
	int x = t.c.x;
	touched(t.c.y, t.c.y);
	if (l[x].a & A_WDUMMY && x > 0) {
		l[x - 1].u = ' ';
		l[x - 1].a &= ~A_WIDE;
	}
	if (l[x].a & A_WIDE && x + 1 < t.cols) {
		l[x + 1].u = ' ';
		l[x + 1].a &= ~A_WDUMMY;
	}
	l[x] = t.c.tmpl;
	l[x].u = u;
	l[x].a &= ~(A_WIDE | A_WDUMMY | A_WRAP);
	if (wide) {
		l[x].a |= A_WIDE;
		if (x + 1 < t.cols) {
			if (l[x + 1].a & A_WIDE && x + 2 < t.cols) {
				l[x + 2].u = ' ';
				l[x + 2].a &= ~A_WDUMMY;
			}
			l[x + 1] = l[x];
			l[x + 1].u = 0;
			l[x + 1].a = (l[x].a & ~A_WIDE) | A_WDUMMY;
		}
	}
	setdirty(t.c.y, t.c.y);
}

static const Rune decgraphic[32] = { /* 0x5f to 0x7e */
	' ', 0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0,
	0x00b1, 0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c,
	0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534,
	0x252c, 0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7,
};

static void
tprint(Rune u)
{
	int w;
	if (t.c.cs[t.c.gl] == CS_GRAPHIC && u >= 0x5f && u <= 0x7e)
		u = decgraphic[u - 0x5f];
	w = wcwidth(u);
	if (w == 0)
		return; /* combining marks: not kept */
	if (w < 0)
		w = 1;
	if (t.c.wrapnext && t.mode & M_WRAP) {
		t.line[t.c.y][t.cols - 1].a |= A_WRAP;
		newline(1);
	}
	if (w == 2 && t.c.x == t.cols - 1) {
		if (t.mode & M_WRAP) {
			t.line[t.c.y][t.cols - 1] = blank();
			t.line[t.c.y][t.cols - 1].a |= A_WRAP;
			newline(1);
		} else
			w = 1;
	}
	if (t.mode & M_INSERT && t.c.x + w < t.cols) {
		Cell *l = t.line[t.c.y];
		memmove(&l[t.c.x + w], &l[t.c.x], (t.cols - t.c.x - w) * sizeof(Cell));
	}
	setchar(u, w == 2);
	t.lastc = u;
	if (t.c.x + w < t.cols) {
		t.c.x += w;
		t.c.wrapnext = 0;
	} else {
		t.c.x = t.cols - 1;
		t.c.wrapnext = 1;
	}
}

static void
tab(int n)
{
	int x = t.c.x;
	if (n > 0)
		while (n-- && x < t.cols - 1)
			for (x++; x < t.cols - 1 && !t.tabs[x]; x++)
				;
	else
		while (n++ && x > 0)
			for (x--; x > 0 && !t.tabs[x]; x--)
				;
	moveto(x, t.c.y);
}

static void
bell(void)
{
	XWMHints *h;
	XkbBell(dpy, win, bellvolume, None);
	if (!focused && (h = XGetWMHints(dpy, win))) {
		h->flags |= XUrgencyHint;
		XSetWMHints(dpy, win, h);
		XFree(h);
	}
}

static void
settitle(const char *s)
{
	XTextProperty p;
	char *list = (char *)s;
	if (Xutf8TextListToTextProperty(dpy, &list, 1, XUTF8StringStyle, &p) == Success) {
		XSetWMName(dpy, win, &p);
		XFree(p.value);
	}
	XChangeProperty(dpy, win, a_netname, a_utf8, 8, PropModeReplace,
	                (unsigned char *)s, strlen(s));
}

/* ------------------------------------------------------------ escape sequences */

static void
reply(const char *fmt, ...)
{
	char b[256];
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	if (n > 0)
		ttywrite(b, MIN(n, (int)sizeof b - 1));
}

#define ARG(i, d) ((i) < ps.np && ps.p[i] ? ps.p[i] : (d))

static void
sgr(void)
{
	int i;
	Cell *c = &t.c.tmpl;
	for (i = 0; i < ps.np; i++) {
		int p = ps.p[i];
		switch (p) {
		case 0: c->a = 0; c->fg = C_FG; c->bg = C_BG; break;
		case 1: c->a |= A_BOLD; break;
		case 2: c->a |= A_FAINT; break;
		case 3: c->a |= A_ITALIC; break;
		case 4:
			/* 4:0 is no underline; 4:1 to 4:5 are kinds of it */
			if (i + 1 < ps.np && ps.sub[i + 1]) {
				if (ps.p[++i])
					c->a |= A_UNDER;
				else
					c->a &= ~A_UNDER;
			} else
				c->a |= A_UNDER;
			break;
		case 5: case 6: c->a |= A_BLINK; break;
		case 7: c->a |= A_REVERSE; break;
		case 8: c->a |= A_INVIS; break;
		case 9: c->a |= A_STRUCK; break;
		case 21: c->a |= A_UNDER; break;
		case 22: c->a &= ~(A_BOLD | A_FAINT); break;
		case 23: c->a &= ~A_ITALIC; break;
		case 24: c->a &= ~A_UNDER; break;
		case 25: c->a &= ~A_BLINK; break;
		case 27: c->a &= ~A_REVERSE; break;
		case 28: c->a &= ~A_INVIS; break;
		case 29: c->a &= ~A_STRUCK; break;
		case 39: c->fg = C_FG; break;
		case 49: c->bg = C_BG; break;
		case 38: case 48: case 58: {
			uint32_t v = 0;
			int ok = 0;
			if (i + 1 < ps.np && ps.p[i + 1] == 5 && i + 2 < ps.np) {
				v = CLAMP(ps.p[i + 2], 0, 255);
				ok = 1;
				i += 2;
			} else if (i + 1 < ps.np && ps.p[i + 1] == 2) {
				/* 38;2;r;g;b, or 38:2:cs:r:g:b with a colour space */
				int j = i + 2, k, nsub = 0;
				for (k = i + 2; k < ps.np && ps.sub[k]; k++)
					nsub++;
				if (ps.sub[i + 1] && nsub >= 4)
					j++;
				if (j + 2 < ps.np) {
					v = TRUECOL | (CLAMP(ps.p[j], 0, 255) << 16) |
					    (CLAMP(ps.p[j + 1], 0, 255) << 8) | CLAMP(ps.p[j + 2], 0, 255);
					ok = 1;
					i = j + 2;
				} else
					i = ps.np;
			} else
				i = ps.np;
			if (ok && p == 38)
				c->fg = v;
			else if (ok && p == 48)
				c->bg = v;
			break;
		}
		case 59: break;
		default:
			if (p >= 30 && p <= 37)
				c->fg = p - 30;
			else if (p >= 40 && p <= 47)
				c->bg = p - 40;
			else if (p >= 90 && p <= 97)
				c->fg = p - 90 + 8;
			else if (p >= 100 && p <= 107)
				c->bg = p - 100 + 8;
		}
	}
}

static void
setmousemode(int m, int on)
{
	t.mode &= ~(M_MX10 | M_MBTN | M_MDRAG | M_MANY);
	if (on)
		t.mode |= m;
}

/* DEC private modes: 1 set, 0 reset; returns the state for DECRQM */
static int
decmode(int m, int set, int query)
{
	int flag = 0;
	switch (m) {
	case 1: flag = M_APPCURSOR; break;
	case 5: flag = M_REVERSE; break;
	case 7: flag = M_WRAP; break;
	case 1004: flag = M_FOCUS; break;
	case 1006: flag = M_MSGR; break;
	case 1007: flag = M_ALTSCROLL; break;
	case 2004: flag = M_BRACKET; break;
	case 2026: flag = M_SYNC; break;
	case 9: flag = M_MX10; break;
	case 1000: flag = M_MBTN; break;
	case 1002: flag = M_MDRAG; break;
	case 1003: flag = M_MANY; break;
	case 25:
		if (query)
			return t.mode & M_HIDE ? 2 : 1;
		if (set) t.mode &= ~M_HIDE; else t.mode |= M_HIDE;
		setdirty(t.c.y, t.c.y);
		return 0;
	case 6:
		if (query)
			return t.c.origin ? 1 : 2;
		t.c.origin = set;
		moveabs(0, 0);
		return 0;
	case 12:
		if (query)
			return t.cshape == 0 || t.cshape & 1 ? 1 : 2;
		if (set && t.cshape && !(t.cshape & 1))
			t.cshape--;
		else if (!set && (t.cshape == 0 || t.cshape & 1))
			t.cshape = t.cshape ? t.cshape + 1 : 2;
		return 0;
	case 47: case 1047: case 1049:
		if (query)
			return t.isalt ? 1 : 2;
		if (m == 1049 && set)
			savecursor();
		if (set && !t.isalt) {
			swapscreen();
			if (m != 47)
				clearregion(0, 0, t.cols - 1, t.rows - 1);
		} else if (!set && t.isalt) {
			if (m == 1047)
				clearregion(0, 0, t.cols - 1, t.rows - 1);
			swapscreen();
		}
		if (m == 1049 && !set)
			restorecursor();
		return 0;
	case 1048:
		if (query)
			return 0;
		if (set) savecursor(); else restorecursor();
		return 0;
	default:
		return 0;
	}
	if (query)
		return t.mode & flag ? 1 : 2;
	if (flag & M_MOUSE)
		setmousemode(flag, set);
	else if (set)
		t.mode |= flag;
	else
		t.mode &= ~flag;
	if (flag == M_REVERSE)
		fullredraw = 1;
	if (flag == M_SYNC && set)
		syncstart = nowms();
	return 0;
}

static void
csi(int f)
{
	int n = ARG(0, 1), i;
	if (ps.priv == '?') {
		switch (f) {
		case 'h': case 'l':
			for (i = 0; i < ps.np; i++)
				decmode(ps.p[i], f == 'h', 0);
			return;
		case 'p':
			if (ps.inter == '$')
				reply("\033[?%d;%d$y", ps.p[0], decmode(ps.p[0], 0, 1));
			return;
		case 'n':
			if (ps.p[0] == 6)
				reply("\033[?%d;%dR", t.c.y + 1 - (t.c.origin ? t.top : 0), t.c.x + 1);
			return;
		case 'J': case 'K':
			break; /* selective erase: as the plain kind */
		default:
			return;
		}
	} else if (ps.priv == '>') {
		if (f == 'c')
			reply("\033[>1;10;0c");
		else if (f == 'q')
			reply("\033P>|platina " VERSION "\033\\");
		return;
	} else if (ps.priv)
		return;

	if (ps.inter == ' ') {
		if (f == 'q') {
			t.cshape = CLAMP(ps.p[0], 0, 6);
			setdirty(t.c.y, t.c.y);
		}
		return;
	}
	if (ps.inter == '!') {
		if (f == 'p') { /* DECSTR, a soft reset */
			Cell d = { ' ', C_FG, C_BG, 0 };
			t.mode = (t.mode & ~(M_INSERT | M_APPCURSOR | M_APPKEYPAD | M_HIDE)) | M_WRAP;
			t.c.tmpl = d;
			t.c.origin = 0;
			t.top = 0;
			t.bot = t.rows - 1;
			t.saved[t.isalt] = t.c;
		}
		return;
	}
	if (ps.inter == '$') {
		if (f == 'p')
			reply("\033[%d;%d$y", ps.p[0],
			      ps.p[0] == 4 ? (t.mode & M_INSERT ? 1 : 2) :
			      ps.p[0] == 20 ? (t.mode & M_LNM ? 1 : 2) : 0);
		return;
	}
	if (ps.inter)
		return;

	switch (f) {
	case '@': { /* ICH */
		Cell *l = t.line[t.c.y];
		n = MIN(n, t.cols - t.c.x);
		touched(t.c.y, t.c.y);
		memmove(&l[t.c.x + n], &l[t.c.x], (t.cols - t.c.x - n) * sizeof(Cell));
		clearregion(t.c.x, t.c.y, t.c.x + n - 1, t.c.y);
		break;
	}
	case 'A': movevert(-n); break;
	case 'B': case 'e': movevert(n); break;
	case 'C': case 'a': moveto(t.c.x + n, t.c.y); break;
	case 'D': moveto(t.c.x - n, t.c.y); break;
	case 'E': movevert(n); t.c.x = 0; break;
	case 'F': movevert(-n); t.c.x = 0; break;
	case 'G': case '`': moveto(n - 1, t.c.y); break;
	case 'H': case 'f': moveabs(ARG(1, 1) - 1, n - 1); break;
	case 'I': tab(n); break;
	case 'Z': tab(-n); break;
	case 'J':
		switch (ps.p[0]) {
		case 0:
			clearregion(t.c.x, t.c.y, t.cols - 1, t.c.y);
			clearregion(0, t.c.y + 1, t.cols - 1, t.rows - 1);
			break;
		case 1:
			clearregion(0, 0, t.cols - 1, t.c.y - 1);
			clearregion(0, t.c.y, t.c.x, t.c.y);
			break;
		case 2:
			clearregion(0, 0, t.cols - 1, t.rows - 1);
			break;
		case 3:
			clearhist();
			break;
		}
		break;
	case 'K':
		switch (ps.p[0]) {
		case 0: clearregion(t.c.x, t.c.y, t.cols - 1, t.c.y); break;
		case 1: clearregion(0, t.c.y, t.c.x, t.c.y); break;
		case 2: clearregion(0, t.c.y, t.cols - 1, t.c.y); break;
		}
		break;
	case 'L':
		if (t.c.y >= t.top && t.c.y <= t.bot) {
			scrolldown(t.c.y, n);
			t.c.x = 0;
		}
		break;
	case 'M':
		if (t.c.y >= t.top && t.c.y <= t.bot) {
			scrollup(t.c.y, n, 0);
			t.c.x = 0;
		}
		break;
	case 'P': { /* DCH */
		Cell *l = t.line[t.c.y];
		n = MIN(n, t.cols - t.c.x);
		touched(t.c.y, t.c.y);
		memmove(&l[t.c.x], &l[t.c.x + n], (t.cols - t.c.x - n) * sizeof(Cell));
		clearregion(t.cols - n, t.c.y, t.cols - 1, t.c.y);
		break;
	}
	case 'S': scrollup(t.top, n, 0); break;
	case 'T': if (ps.np <= 1) scrolldown(t.top, n); break;
	case 'X': clearregion(t.c.x, t.c.y, t.c.x + n - 1, t.c.y); break;
	case 'b':
		if (t.lastc)
			for (n = MIN(n, 65535); n > 0; n--)
				tprint(t.lastc);
		break;
	case 'c':
		if (!ps.p[0])
			reply("\033[?62;22c");
		break;
	case 'd': moveabs(t.c.x, n - 1); break;
	case 'g':
		if (ps.p[0] == 0)
			t.tabs[t.c.x] = 0;
		else if (ps.p[0] == 3)
			memset(t.tabs, 0, t.cols);
		break;
	case 'h': case 'l':
		for (i = 0; i < ps.np; i++) {
			int flag = ps.p[i] == 4 ? M_INSERT : ps.p[i] == 20 ? M_LNM : 0;
			if (f == 'h') t.mode |= flag; else t.mode &= ~flag;
		}
		break;
	case 'm': sgr(); break;
	case 'n':
		if (ps.p[0] == 5)
			reply("\033[0n");
		else if (ps.p[0] == 6)
			reply("\033[%d;%dR", t.c.y + 1 - (t.c.origin ? t.top : 0), t.c.x + 1);
		break;
	case 'r': {
		int top = ARG(0, 1) - 1, bot = ARG(1, t.rows) - 1;
		top = CLAMP(top, 0, t.rows - 1);
		bot = CLAMP(bot, 0, t.rows - 1);
		if (top < bot) {
			t.top = top;
			t.bot = bot;
			moveabs(0, 0);
		}
		break;
	}
	case 's': savecursor(); break;
	case 'u': restorecursor(); break;
	case 't':
		switch (ps.p[0]) {
		case 14: reply("\033[4;%d;%dt", t.rows * ch, t.cols * cw); break;
		case 16: reply("\033[6;%d;%dt", ch, cw); break;
		case 18: reply("\033[8;%d;%dt", t.rows, t.cols); break;
		}
		break;
	}
}

static const char b64tab[] =
	"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static char *
b64decode(const char *s)
{
	char *out = xmalloc(strlen(s) * 3 / 4 + 4), *o = out;
	unsigned v = 0;
	int bits = 0;
	for (; *s; s++) {
		const char *p = strchr(b64tab, *s);
		if (*s == '=' || !p)
			continue;
		v = v << 6 | (p - b64tab);
		if ((bits += 6) >= 8) {
			bits -= 8;
			*o++ = v >> bits & 255;
		}
	}
	*o = 0;
	return out;
}

static void
oscreplycolour(int num, int idx, uint32_t rgb)
{
	int r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255;
	const char *end = ps.strbel ? "\007" : "\033\\";
	if (idx >= 0)
		reply("\033]%d;%d;rgb:%02x%02x/%02x%02x/%02x%02x%s", num, idx, r, r, g, g, b, b, end);
	else
		reply("\033]%d;rgb:%02x%02x/%02x%02x/%02x%02x%s", num, r, r, g, g, b, b, end);
}

static void
osc(void)
{
	char *s = ps.str, *arg;
	int num, ok;
	s[ps.slen] = 0;
	num = atoi(s);
	if (!(arg = strchr(s, ';')))
		arg = s + ps.slen;
	else
		arg++;
	switch (num) {
	case 0: case 2:
		settitle(arg);
		break;
	case 4: { /* 4;index;colour[;index;colour...] */
		char *save, *idx = strtok_r(arg, ";", &save), *spec;
		while (idx && (spec = strtok_r(NULL, ";", &save))) {
			int i = atoi(idx);
			if (i >= 0 && i < 256) {
				if (!strcmp(spec, "?"))
					oscreplycolour(4, i, pal[i]);
				else {
					uint32_t v = parsecolour(spec, &ok);
					if (ok)
						pal[i] = v;
					fullredraw = 1;
				}
			}
			idx = strtok_r(NULL, ";", &save);
		}
		break;
	}
	case 10: case 11: case 12: {
		int i = num == 10 ? C_FG : num == 11 ? C_BG : C_CURSOR;
		if (!strcmp(arg, "?"))
			oscreplycolour(num, -1, rgbof(i));
		else {
			uint32_t v = parsecolour(arg, &ok);
			if (ok)
				pal[i] = v;
			fullredraw = 1;
		}
		break;
	}
	case 104:
		if (!*arg) {
			int i;
			for (i = 0; i < 256; i++)
				resetpalette(i);
		} else {
			char *save, *p;
			for (p = strtok_r(arg, ";", &save); p; p = strtok_r(NULL, ";", &save))
				if (atoi(p) >= 0 && atoi(p) < 256)
					resetpalette(atoi(p));
		}
		fullredraw = 1;
		break;
	case 110: resetpalette(C_FG); fullredraw = 1; break;
	case 111: resetpalette(C_BG); fullredraw = 1; break;
	case 112: resetpalette(C_CURSOR); fullredraw = 1; break;
	case 52: { /* 52;where;base64: a program setting the clipboard */
		char *data = strchr(arg, ';');
		if (data && strcmp(data + 1, "?")) {
			char *text = b64decode(data + 1);
			if (strchr(arg, 'p') && strchr(arg, 'p') < data)
				setselection(XA_PRIMARY, strdup(text));
			setselection(a_clipboard, text);
		}
		break;
	}
	}
}

static void
escape(Rune u)
{
	ps.state = S_GROUND;
	switch (u) {
	case '[':
		ps.state = S_CSI;
		ps.priv = ps.inter = 0;
		ps.np = 0;
		memset(ps.p, 0, sizeof ps.p);
		memset(ps.sub, 0, sizeof ps.sub);
		break;
	case ']':
		ps.state = S_OSC;
		ps.slen = ps.stresc = 0;
		break;
	case 'P': case '_': case '^': case 'X':
		ps.state = S_STR;
		ps.slen = ps.stresc = 0;
		break;
	case '(': case ')': case '*': case '+':
		ps.csn = u - '(';
		ps.state = S_CHARSET;
		break;
	case '#': ps.state = S_HASH; break;
	case '%': case ' ': ps.state = S_SKIP1; break;
	case '7': savecursor(); break;
	case '8': restorecursor(); break;
	case 'D': newline(0); break;
	case 'E': newline(1); break;
	case 'M': revindex(); break;
	case 'H': t.tabs[t.c.x] = 1; break;
	case 'c': treset(); settitle(opt_title); break;
	case '=': t.mode |= M_APPKEYPAD; break;
	case '>': t.mode &= ~M_APPKEYPAD; break;
	case 'Z': reply("\033[?62;22c"); break;
	}
}

static void
control(Rune u)
{
	switch (u) {
	case 7: bell(); break;
	case 8:
		moveto(t.c.x - (t.c.wrapnext ? 0 : 1), t.c.y);
		break;
	case 9: tab(1); break;
	case 10: case 11: case 12: newline(t.mode & M_LNM); break;
	case 13: moveto(0, t.c.y); break;
	case 14: t.c.gl = 1; break;
	case 15: t.c.gl = 0; break;
	case 0x18: case 0x1a: ps.state = S_GROUND; break;
	case 0x1b: ps.state = S_ESC; break;
	}
}

static void
csibyte(Rune u)
{
	if (u >= '0' && u <= '9') {
		if (ps.np == 0)
			ps.np = 1;
		ps.p[ps.np - 1] = MIN(ps.p[ps.np - 1] * 10 + (u - '0'), 65535);
	} else if (u == ';' || u == ':') {
		if (ps.np == 0)
			ps.np = 1;
		if (ps.np < 32) {
			ps.p[ps.np] = 0;
			ps.sub[ps.np] = u == ':';
			ps.np++;
		}
	} else if (u >= '<' && u <= '?') {
		ps.priv = u;
	} else if (u >= 0x20 && u <= 0x2f) {
		ps.inter = u;
	} else if (u >= 0x40 && u <= 0x7e) {
		if (ps.np == 0)
			ps.np = 1; /* ps.p[0] is 0: "the default" */
		ps.state = S_GROUND;
		csi(u);
	} else
		ps.state = S_GROUND;
}

static void
feed(Rune u)
{
	if (ps.state == S_OSC || ps.state == S_STR) {
		if (ps.stresc) {
			ps.stresc = 0;
			if (u == '\\') {
				ps.strbel = 0;
				if (ps.state == S_OSC)
					osc();
				ps.state = S_GROUND;
				return;
			}
			/* an ESC that isn't the end: a new sequence */
			if (ps.state == S_OSC)
				osc();
			escape(u);
			return;
		}
		if (u == 7) {
			ps.strbel = 1;
			if (ps.state == S_OSC)
				osc();
			ps.state = S_GROUND;
		} else if (u == 0x1b)
			ps.stresc = 1;
		else if (u == 0x18 || u == 0x1a)
			ps.state = S_GROUND;
		else if (ps.state == S_OSC && u >= 0x20 && ps.slen < (int)sizeof ps.str - 5)
			ps.slen += utf8enc(u, ps.str + ps.slen);
		return;
	}
	if (u < 0x20) {
		control(u);
		return;
	}
	if (u == 0x7f || (u >= 0x80 && u < 0xa0))
		return;
	switch (ps.state) {
	case S_GROUND: tprint(u); break;
	case S_ESC: escape(u); break;
	case S_CSI: csibyte(u); break;
	case S_CHARSET:
		t.c.cs[ps.csn] = u == '0' ? CS_GRAPHIC : CS_USA;
		ps.state = S_GROUND;
		break;
	case S_HASH:
		if (u == '8') { /* DECALN: a screen full of E */
			int x, y;
			for (y = 0; y < t.rows; y++)
				for (x = 0; x < t.cols; x++) {
					Cell c = { 'E', C_FG, C_BG, 0 };
					t.line[y][x] = c;
				}
			alldirty();
		}
		ps.state = S_GROUND;
		break;
	default: ps.state = S_GROUND;
	}
}

static void
feedbytes(const unsigned char *s, size_t n)
{
	size_t i;
	for (i = 0; i < n; i++) {
		unsigned char b = s[i];
		if (utf.need) {
			if ((b & 0xc0) == 0x80) {
				utf.cp = utf.cp << 6 | (b & 0x3f);
				if (--utf.need == 0)
					feed(utf.cp > 0x10ffff ? 0xfffd : utf.cp);
				continue;
			}
			utf.need = 0;
			feed(0xfffd);
		}
		if (b < 0x80)
			feed(b);
		else if ((b & 0xe0) == 0xc0) { utf.cp = b & 0x1f; utf.need = 1; }
		else if ((b & 0xf0) == 0xe0) { utf.cp = b & 0x0f; utf.need = 2; }
		else if ((b & 0xf8) == 0xf0) { utf.cp = b & 0x07; utf.need = 3; }
		else
			feed(0xfffd);
	}
}

/* ------------------------------------------------------------ resizing */

static Cell **
newscreen(Cell **old, int ocols, int orows, int cols, int rows, int shift)
{
	Cell **l = xmalloc(rows * sizeof(Cell *));
	Cell d = { ' ', C_FG, C_BG, 0 };
	int x, y;
	for (y = 0; y < rows; y++) {
		l[y] = xmalloc(cols * sizeof(Cell));
		for (x = 0; x < cols; x++)
			l[y][x] = d;
		if (old && y + shift < orows)
			memcpy(l[y], old[y + shift], MIN(cols, ocols) * sizeof(Cell));
		/* a double-width character cut in half at the edge */
		if (old && cols < ocols && l[y][cols - 1].a & A_WIDE)
			l[y][cols - 1] = d;
	}
	if (old) {
		for (y = 0; y < orows; y++)
			free(old[y]);
		free(old);
	}
	return l;
}

static void
tresize(int cols, int rows)
{
	int shift = 0, ocols = t.cols, orows = t.rows, i;
	cols = MAX(cols, 2);
	rows = MAX(rows, 1);
	if (cols == t.cols && rows == t.rows)
		return;
	/* keep the cursor on screen: the lines above it go into scrollback */
	if (t.line && t.c.y >= rows) {
		shift = t.c.y - rows + 1;
		if (!t.isalt)
			for (i = 0; i < shift; i++)
				pushhist(t.line[i]);
	}
	t.line = newscreen(t.line, ocols, orows, cols, rows, shift);
	t.alt = newscreen(t.alt, ocols, orows, cols, rows, 0);
	t.tabs = xrealloc(t.tabs, cols);
	dirty = xrealloc(dirty, rows);
	t.cols = cols;
	t.rows = rows;
	resettabs();
	t.top = 0;
	t.bot = rows - 1;
	t.c.y -= shift;
	t.c.x = CLAMP(t.c.x, 0, cols - 1);
	t.c.y = CLAMP(t.c.y, 0, rows - 1);
	t.c.wrapnext = 0;
	for (i = 0; i < 2; i++) {
		t.saved[i].x = CLAMP(t.saved[i].x, 0, cols - 1);
		t.saved[i].y = CLAMP(t.saved[i].y - (i == t.isalt ? shift : 0), 0, rows - 1);
	}
	selclear();
	scr = MIN(scr, hn);
	fullredraw = 1;
	alldirty();
}

/* ------------------------------------------------------------ the pty */

static void
sigchld(int s)
{
	(void)s;
	gotchld = 1;
}

static void
ttyresize(void)
{
	struct winsize ws = { t.rows, t.cols, t.cols * cw, t.rows * ch };
	if (ttyfd >= 0)
		ioctl(ttyfd, TIOCSWINSZ, &ws);
}

static void
ttynew(void)
{
	int m, s;
	struct winsize ws = { t.rows, t.cols, t.cols * cw, t.rows * ch };
	if (openpty(&m, &s, NULL, NULL, &ws) < 0)
		die("platina: openpty: %s", strerror(errno));
	switch ((child = fork())) {
	case -1:
		die("platina: fork: %s", strerror(errno));
	case 0: {
		const struct passwd *pw = getpwuid(getuid());
		char *sh = getenv("SHELL"), wid[32];
		char *def[] = { NULL, NULL };
		setsid();
		dup2(s, 0); dup2(s, 1); dup2(s, 2);
		if (ioctl(s, TIOCSCTTY, NULL) < 0)
			die("platina: TIOCSCTTY: %s", strerror(errno));
		if (s > 2)
			close(s);
		close(m);
		if (!sh || !*sh)
			sh = pw && pw->pw_shell && *pw->pw_shell ? pw->pw_shell : "/bin/sh";
		if (pw) {
			setenv("USER", pw->pw_name, 1);
			setenv("LOGNAME", pw->pw_name, 1);
			if (!getenv("HOME"))
				setenv("HOME", pw->pw_dir, 1);
		}
		snprintf(wid, sizeof wid, "%lu", (unsigned long)win);
		setenv("WINDOWID", wid, 1);
		setenv("TERM", termname, 1);
		setenv("COLORTERM", "truecolor", 1);
		setenv("TERM_PROGRAM", "platina", 1);
		unsetenv("COLUMNS");
		unsetenv("LINES");
		unsetenv("TERMCAP");
		signal(SIGCHLD, SIG_DFL);
		signal(SIGHUP, SIG_DFL);
		signal(SIGINT, SIG_DFL);
		signal(SIGQUIT, SIG_DFL);
		signal(SIGTERM, SIG_DFL);
		signal(SIGALRM, SIG_DFL);
		signal(SIGPIPE, SIG_DFL);
		if (opt_dir && chdir(opt_dir) < 0)
			fprintf(stderr, "platina: %s: %s\n", opt_dir, strerror(errno));
		if (opt_cmd) {
			execvp(opt_cmd[0], opt_cmd);
			fprintf(stderr, "platina: %s: %s\n", opt_cmd[0], strerror(errno));
			sleep(3);
			_exit(127);
		}
		setenv("SHELL", sh, 1);
		def[0] = sh;
		execvp(sh, def);
		execl("/bin/sh", "sh", (char *)NULL);
		_exit(127);
	}
	}
	close(s);
	ttyfd = m;
	fcntl(ttyfd, F_SETFL, fcntl(ttyfd, F_GETFL) | O_NONBLOCK);
	fcntl(ttyfd, F_SETFD, FD_CLOEXEC);
	signal(SIGCHLD, sigchld);
}

static void
childgone(void)
{
	int st = 0;
	pid_t p = waitpid(child, &st, WNOHANG);
	if (p == child || (p < 0 && errno == ECHILD))
		exit(WIFEXITED(st) ? WEXITSTATUS(st) : 0);
}

static void
ttyflush(void)
{
	while (outlen) {
		ssize_t r = write(ttyfd, outbuf, outlen);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			return; /* EAGAIN: select tells us when */
		}
		memmove(outbuf, outbuf + r, outlen - r);
		outlen -= r;
	}
}

static void
ttywrite(const char *s, size_t n)
{
	if (outlen + n > outcap) {
		outcap = (outlen + n) * 2;
		outbuf = xrealloc(outbuf, outcap);
	}
	memcpy(outbuf + outlen, s, n);
	outlen += n;
	ttyflush();
}

static int
ttyread(void)
{
	static unsigned char b[65536];
	int total = 0;
	for (;;) {
		ssize_t n = read(ttyfd, b, sizeof b);
		if (n > 0) {
			feedbytes(b, n);
			total += n;
			if (total > (1 << 20))
				break; /* draw now and then while a flood comes in */
			continue;
		}
		if (n < 0 && (errno == EAGAIN || errno == EINTR))
			break;
		/* EIO: the shell is gone */
		{
			int st = 0;
			waitpid(child, &st, 0);
			exit(WIFEXITED(st) ? WEXITSTATUS(st) : 0);
		}
	}
	return total;
}

/* ------------------------------------------------------------ fonts */

static XftFont *
openpattern(FcPattern *q)
{
	FcPattern *p = FcPatternDuplicate(q), *m;
	FcResult r;
	FcConfigSubstitute(NULL, p, FcMatchPattern);
	XftDefaultSubstitute(dpy, xscr, p);
	m = FcFontMatch(NULL, p, &r);
	FcPatternDestroy(p);
	return m ? XftFontOpenPattern(dpy, m) : NULL;
}

static void
loadfonts(double size)
{
	FcPattern *q;
	XGlyphInfo g;
	int i;
	if (!(q = FcNameParse((const FcChar8 *)(opt_font ? opt_font : font))))
		die("platina: can't understand the font %s", opt_font ? opt_font : font);
	if (size <= 0) {
		double d;
		if (FcPatternGetDouble(q, FC_SIZE, 0, &d) == FcResultMatch)
			size = d;
		else if (FcPatternGetDouble(q, FC_PIXEL_SIZE, 0, &d) == FcResultMatch)
			size = d * 72.0 / 96.0;
		else
			size = 10;
		deffontsize = size;
	}
	fontsize = size;
	FcPatternDel(q, FC_SIZE);
	FcPatternDel(q, FC_PIXEL_SIZE);
	FcPatternAddDouble(q, FC_SIZE, size);
	for (i = 0; i < 4; i++) {
		FcPattern *p = FcPatternDuplicate(q);
		if (i & 1) {
			FcPatternDel(p, FC_WEIGHT);
			FcPatternAddInteger(p, FC_WEIGHT, FC_WEIGHT_BOLD);
		}
		if (i & 2) {
			FcPatternDel(p, FC_SLANT);
			FcPatternAddInteger(p, FC_SLANT, FC_SLANT_ITALIC);
		}
		if (fonts[i])
			XftFontClose(dpy, fonts[i]);
		if (fontpat[i])
			FcPatternDestroy(fontpat[i]);
		fontpat[i] = p;
		if (!(fonts[i] = openpattern(p)))
			die("platina: can't open the font");
	}
	FcPatternDestroy(q);
	for (i = 0; i < nfallback; i++)
		XftFontClose(dpy, fallback[i].f);
	nfallback = nmissing = 0;
	XftTextExtentsUtf8(dpy, fonts[0], (const FcChar8 *)"M", 1, &g);
	cw = MAX(g.xOff, 1);
	ascent = fonts[0]->ascent;
	ch = MAX(fonts[0]->ascent + fonts[0]->descent, 1);
}

/* the font that has u in this style, and the glyph */
static XftFont *
fontfor(Rune u, int style, FT_UInt *glyph)
{
	XftFont *f = fonts[style];
	FcPattern *p;
	FcCharSet *cs;
	int i;
	if ((*glyph = XftCharIndex(dpy, f, u)))
		return f;
	for (i = 0; i < nfallback; i++)
		if (fallback[i].style == style && (*glyph = XftCharIndex(dpy, fallback[i].f, u)))
			return fallback[i].f;
	for (i = 0; i < nmissing; i++)
		if (missing[i] == u)
			return f;
	p = FcPatternDuplicate(fontpat[style]);
	FcPatternDel(p, FC_FAMILY);
	cs = FcCharSetCreate();
	FcCharSetAddChar(cs, u);
	FcPatternAddCharSet(p, FC_CHARSET, cs);
	FcPatternAddBool(p, FC_SCALABLE, FcTrue);
	FcCharSetDestroy(cs);
	f = openpattern(p);
	FcPatternDestroy(p);
	if (f && (*glyph = XftCharIndex(dpy, f, u))) {
		if (nfallback == (int)(sizeof fallback / sizeof *fallback)) {
			XftFontClose(dpy, fallback[0].f);
			memmove(fallback, fallback + 1, sizeof fallback - sizeof *fallback);
			nfallback--;
		}
		fallback[nfallback].f = f;
		fallback[nfallback++].style = style;
		return f;
	}
	if (f)
		XftFontClose(dpy, f);
	if (nmissing == (int)(sizeof missing / sizeof *missing))
		nmissing = 0;
	missing[nmissing++] = u;
	*glyph = 0;
	return fonts[style];
}

/* ------------------------------------------------------------ drawing */

/* box-drawing lines and block elements, drawn to fill the cell exactly */
static int
boxdraw(Rune u, int x, int y, uint32_t fg, uint32_t bg)
{
	if (u >= 0x2500 && u < 0x2580 && boxarms[u - 0x2500]) {
		int arms = boxarms[u - 0x2500], lt = MAX(1, (cw + 5) / 10), th[4], k = 0, i;
		int cx = x + cw / 2, cy = y + ch / 2;
		for (i = 0; i < 4; i++) {
			int w = arms >> (i * 2) & 3;
			th[i] = w == 2 ? lt * 2 + (lt == 1) : w ? lt : 0;
			k = MAX(k, th[i]);
		}
		/* each arm runs from the edge to past the middle, so they join */
		if (th[0]) rect(cx - th[0] / 2, y, th[0], cy - y + (k + 1) / 2, fg);
		if (th[2]) rect(cx - th[2] / 2, cy - k / 2, th[2], y + ch - (cy - k / 2), fg);
		if (th[3]) rect(x, cy - th[3] / 2, cx - x + (k + 1) / 2, th[3], fg);
		if (th[1]) rect(cx - k / 2, cy - th[1] / 2, x + cw - (cx - k / 2), th[1], fg);
		return 1;
	}
	if (u >= 0x2580 && u <= 0x259f) {
		int h8[9], w8[9], i, q = 0;
		for (i = 0; i <= 8; i++) {
			h8[i] = (ch * i + 4) / 8;
			w8[i] = (cw * i + 4) / 8;
		}
		if (u == 0x2580)
			rect(x, y, cw, h8[4], fg);
		else if (u <= 0x2588)
			rect(x, y + h8[8 - (u - 0x2580)], cw, ch - h8[8 - (u - 0x2580)], fg);
		else if (u <= 0x258f)
			rect(x, y, w8[8 - (u - 0x2588)], ch, fg);
		else if (u == 0x2590)
			rect(x + w8[4], y, cw - w8[4], ch, fg);
		else if (u <= 0x2593)
			rect(x, y, cw, ch, blend(fg, bg, (u - 0x2590) * 25));
		else if (u == 0x2594)
			rect(x, y, cw, h8[1], fg);
		else if (u == 0x2595)
			rect(x + w8[7], y, cw - w8[7], ch, fg);
		else {
			/* quadrants: 1 upper left, 2 upper right, 4 lower left, 8 lower right */
			static const int quad[10] = { 4, 8, 1, 1 | 4 | 8, 1 | 8, 1 | 2 | 4, 1 | 2 | 8, 2, 2 | 4, 2 | 4 | 8 };
			q = quad[u - 0x2596];
			if (q & 1) rect(x, y, w8[4], h8[4], fg);
			if (q & 2) rect(x + w8[4], y, cw - w8[4], h8[4], fg);
			if (q & 4) rect(x, y + h8[4], w8[4], ch - h8[4], fg);
			if (q & 8) rect(x + w8[4], y + h8[4], cw - w8[4], ch - h8[4], fg);
		}
		return 1;
	}
	return 0;
}

static int
selected(int x, int a)
{
	if (!sel.on)
		return 0;
	if (a < sel.nb.y || a > sel.ne.y)
		return 0;
	if (a == sel.nb.y && x < sel.nb.x)
		return 0;
	if (a == sel.ne.y && x > sel.ne.x)
		return 0;
	return 1;
}

static int
cursorshown(void)
{
	return !(t.mode & M_HIDE) && scr == 0 && (blinkon || !focused || !(t.cshape == 0 || t.cshape & 1));
}

static int
blinking(void)
{
	return t.cshape == 0 || t.cshape & 1;
}

static void
drawrow(int r)
{
	int a = r - scr, n, x, x0 = P(pad), y0 = P(pad) + r * ch, cols = t.cols;
	Cell *l = lineat(a, &n), b = { ' ', C_FG, C_BG, 0 };
	uint32_t fgs[cols], bgs[cols];
	int curx = -1, cblock;
	XRectangle clip = { x0, y0, cols * cw, ch };
	XftGlyphFontSpec specs[cols];
	int nspec = 0;
	uint32_t specfg = 0;

	if (r == t.c.y && cursorshown())
		curx = t.c.x;
	cblock = focused && t.cshape <= 2;

	for (x = 0; x < cols; x++) {
		Cell c = x < n ? l[x] : b;
		uint32_t fg = rgbof(c.fg), bg = rgbof(c.bg), tmp;
		if (c.a & A_WDUMMY && x > 0 && x - 1 < n)
			c = l[x - 1];
		if (c.a & A_REVERSE) {
			tmp = fg; fg = bg; bg = tmp;
		}
		if (c.a & A_FAINT)
			fg = blend(fg, bg, 55);
		if (c.a & A_INVIS)
			fg = bg;
		if (selected(x, a))
			bg = rgb_select;
		if ((x == curx || (curx >= 0 && x == curx + 1 && l[curx].a & A_WIDE)) && cblock) {
			fg = bg;
			bg = pal[C_CURSOR];
			if (fg == bg)
				fg = rgbof(C_BG);
		}
		fgs[x] = fg;
		bgs[x] = bg;
	}

	XftDrawSetClipRectangles(xd, 0, 0, &clip, 1);
	/* the backgrounds, in runs */
	for (x = 0; x < cols;) {
		int e = x;
		while (e < cols && bgs[e] == bgs[x])
			e++;
		rect(x0 + x * cw, y0, (e - x) * cw, ch, bgs[x]);
		x = e;
	}
	/* the characters */
	for (x = 0; x < cols; x++) {
		Cell c = x < n ? l[x] : b;
		int style;
		FT_UInt g;
		XftFont *f;
		if (c.a & A_WDUMMY || c.u == ' ' || !c.u || c.a & A_INVIS)
			continue;
		if (boxdraw(c.u, x0 + x * cw, y0, fgs[x], bgs[x]))
			continue;
		style = (c.a & A_BOLD ? 1 : 0) | (c.a & A_ITALIC ? 2 : 0);
		f = fontfor(c.u, style, &g);
		if (!g)
			continue;
		if (nspec && fgs[x] != specfg) {
			XftColor fc = xcol(specfg);
			XftDrawGlyphFontSpec(xd, &fc, specs, nspec);
			nspec = 0;
		}
		specfg = fgs[x];
		specs[nspec].font = f;
		specs[nspec].glyph = g;
		specs[nspec].x = x0 + x * cw;
		specs[nspec].y = y0 + ascent;
		/* a narrower or wider fallback glyph: centred in its cell */
		if (f != fonts[style]) {
			XGlyphInfo gi;
			int span = (c.a & A_WIDE ? 2 : 1) * cw;
			XftGlyphExtents(dpy, f, &g, 1, &gi);
			if (gi.xOff < span)
				specs[nspec].x += (span - gi.xOff) / 2;
		}
		nspec++;
	}
	if (nspec) {
		XftColor fc = xcol(specfg);
		XftDrawGlyphFontSpec(xd, &fc, specs, nspec);
	}
	/* underlines and strikethrough */
	for (x = 0; x < cols; x++) {
		Cell c = x < n ? l[x] : b;
		int th = MAX(1, ch / 18);
		if (c.a & A_WDUMMY && x > 0)
			c = l[x - 1];
		if (c.a & A_UNDER)
			rect(x0 + x * cw, MIN(y0 + ascent + th, y0 + ch - th), cw, th, fgs[x]);
		if (c.a & A_STRUCK)
			rect(x0 + x * cw, y0 + ascent * 2 / 3, cw, th, fgs[x]);
	}
	/* the cursor, if it isn't a block */
	if (curx >= 0 && !cblock) {
		int cx = x0 + curx * cw, wd = cw * (curx < n && l[curx].a & A_WIDE ? 2 : 1);
		int th = MAX(2, S + cw / 12);
		uint32_t cc = pal[C_CURSOR];
		if (!focused) {
			rect(cx, y0, wd, 1 + S / 2, cc);
			rect(cx, y0 + ch - 1 - S / 2, wd, 1 + S / 2, cc);
			rect(cx, y0, 1 + S / 2, ch, cc);
			rect(cx + wd - 1 - S / 2, y0, 1 + S / 2, ch, cc);
		} else if (t.cshape <= 4)
			rect(cx, y0 + ch - th, wd, th, cc);
		else
			rect(cx, y0, th, ch, cc);
	}
	XftDrawSetClip(xd, NULL);
}

static uint32_t c_face, c_light, c_shadow, c_dark, c_track, c_black, c_hilite;

static void
bevel(int x, int y, int w, int h, uint32_t tl, uint32_t br)
{
	rect(x, y, w, S, tl);
	rect(x, y, S, h, tl);
	rect(x, y + h - S, w, S, br);
	rect(x + w - S, y, S, h, br);
}

static void
triangle(int cx, int cy, int up, uint32_t rgb)
{
	XPoint p[3];
	int s = P(3);
	if (up) {
		p[0].x = cx - s; p[0].y = cy + s / 2;
		p[1].x = cx + s + 1; p[1].y = cy + s / 2;
		p[2].x = cx; p[2].y = cy - s / 2 - 1;
	} else {
		p[0].x = cx - s; p[0].y = cy - s / 2;
		p[1].x = cx + s + 1; p[1].y = cy - s / 2;
		p[2].x = cx; p[2].y = cy + s / 2 + 1;
	}
	XSetForeground(dpy, gc, xcol(rgb).pixel);
	XFillPolygon(dpy, buf, gc, p, 3, Convex, CoordModeOrigin);
}

static int
scrollable(void)
{
	return !t.isalt && hn > 0;
}

static void
thumbrect(int *ty, int *th)
{
	int trackh = H - 2 * SBW, total = hn + t.rows;
	*th = MAX(P(16), trackh * t.rows / MAX(total, 1));
	*th = MIN(*th, trackh);
	*ty = SBW + (hn ? (trackh - *th) * (hn - scr) / hn : 0);
}

static void
drawscrollbar(void)
{
	int x = W - SBW, ty, th, i;
	rect(x, 0, SBW, H, c_face);
	rect(x, 0, S, H, c_dark);
	if (!scrollable())
		return;
	rect(x + S, SBW, SBW - S, H - 2 * SBW, c_track);
	/* the arrows */
	for (i = 0; i < 2; i++) {
		int y = i ? H - SBW : 0, down = sb.press == (i ? SB_DOWN : SB_UP) && sb.inside;
		rect(x + S, y, SBW - S, SBW, down ? c_shadow : c_face);
		if (down)
			bevel(x + S, y + S * i, SBW - S, SBW - S, c_dark, c_face);
		else
			bevel(x + S, y + S * i, SBW - S, SBW - S, c_light, c_shadow);
		rect(x, i ? y : y + SBW - S, SBW, S, c_dark);
		triangle(x + S + (SBW - S) / 2, y + SBW / 2, !i, c_dark);
	}
	/* the thumb, with its grip */
	thumbrect(&ty, &th);
	rect(x + S, ty, SBW - S, th, c_face);
	rect(x, ty, SBW, S, c_dark);
	rect(x, ty + th - S, SBW, S, c_dark);
	bevel(x + S, ty + S, SBW - S, th - 2 * S, c_light, c_shadow);
	if (th > P(14)) {
		int my = ty + th / 2 - P(3);
		for (i = 0; i < 3; i++) {
			rect(x + P(4), my + i * P(2), SBW - P(7), S, c_light);
			rect(x + P(4), my + i * P(2) + S, SBW - P(7), S, c_shadow);
		}
	}
}

static int
menurowh(void)
{
	return fchrome->ascent + fchrome->descent + P(6);
}

static void
drawmenu(void)
{
	int i, y, rh = menurowh();
	XftColor c;
	if (!menu.open)
		return;
	rect(menu.x + P(3), menu.y + P(3), menu.w, menu.h, c_shadow);
	rect(menu.x, menu.y, menu.w, menu.h, c_face);
	bevel(menu.x, menu.y, menu.w, menu.h, c_black, c_black);
	y = menu.y + P(3);
	for (i = 0; i < menu.n; i++) {
		if (!menu.label[i][0]) {
			rect(menu.x + S, y + P(3), menu.w - 2 * S, S, c_shadow);
			rect(menu.x + S, y + P(3) + S, menu.w - 2 * S, S, c_light);
			y += P(8);
			continue;
		}
		if (i == menu.hover && menu.on[i])
			rect(menu.x + S, y, menu.w - 2 * S, rh, c_hilite);
		c = xcol(menu.on[i] ? c_black : hexrgb("#808080"));
		XftDrawStringUtf8(xd, &c, fchrome, menu.x + P(14), y + P(3) + fchrome->ascent,
		                  (const FcChar8 *)menu.label[i], strlen(menu.label[i]));
		y += rh;
	}
}

static void
draw(void)
{
	int r, y0 = -1, y1 = -1;
	if (t.mode & M_SYNC && nowms() - syncstart < 150)
		return;
	if (fullredraw || scr > 0 || menu.open) {
		rect(0, 0, W - SBW, H, rgbof(C_BG));
		alldirty();
	}
	if (ocy >= 0 && ocy < t.rows && (ocy != t.c.y || ocx != t.c.x))
		dirty[ocy] = 1;
	dirty[t.c.y] = 1;
	for (r = 0; r < t.rows; r++)
		if (dirty[r]) {
			drawrow(r);
			dirty[r] = 0;
			if (y0 < 0)
				y0 = r;
			y1 = r;
		}
	ocx = t.c.x;
	ocy = t.c.y;
	drawscrollbar();
	drawmenu();
	if (fullredraw || menu.open || y0 < 0)
		XCopyArea(dpy, buf, win, gc, 0, 0, W, H, 0, 0);
	else {
		int top = P(pad) + y0 * ch;
		XCopyArea(dpy, buf, win, gc, 0, top, W - SBW, (y1 - y0 + 1) * ch, 0, top);
		XCopyArea(dpy, buf, win, gc, W - SBW, 0, SBW, H, W - SBW, 0);
	}
	fullredraw = needdraw = 0;
	firstpending = 0;
	XFlush(dpy);
}

/* ------------------------------------------------------------ selection */

static void
selclear(void)
{
	if (sel.on)
		fullredraw = needdraw = 1;
	sel.on = 0;
}

static int
isdelim(Rune u)
{
	return !u || (u < 0x80 && strchr(worddelim, u));
}

static Rune
runeat(int x, int a)
{
	int n;
	Cell *l = lineat(a, &n);
	if (!l || x < 0 || x >= n)
		return ' ';
	if (l[x].a & A_WDUMMY && x > 0)
		return l[x - 1].u;
	return l[x].u;
}

static int
wrapped(int a)
{
	int n;
	Cell *l = lineat(a, &n);
	return l && n && l[n - 1].a & A_WRAP;
}

static int
linelen(int a)
{
	int n;
	lineat(a, &n);
	return n;
}

static void
selnormalise(void)
{
	Pt b = sel.ob, e = sel.oe;
	if (b.y > e.y || (b.y == e.y && b.x > e.x)) {
		Pt tmp = b; b = e; e = tmp;
	}
	if (sel.mode == SEL_WORD) {
		int d = isdelim(runeat(b.x, b.y));
		while (1) {
			int px = b.x - 1, py = b.y;
			if (px < 0) {
				if (!wrapped(py - 1) || py - 1 < -hn)
					break;
				py--;
				px = linelen(py) - 1;
			}
			if (isdelim(runeat(px, py)) != d || (d && runeat(px, py) != runeat(b.x, b.y)))
				break;
			b.x = px; b.y = py;
		}
		d = isdelim(runeat(e.x, e.y));
		while (1) {
			int nx = e.x + 1, ny = e.y;
			if (nx >= linelen(ny)) {
				if (!wrapped(ny) || ny + 1 >= t.rows)
					break;
				ny++;
				nx = 0;
			}
			if (isdelim(runeat(nx, ny)) != d || (d && runeat(nx, ny) != runeat(e.x, e.y)))
				break;
			e.x = nx; e.y = ny;
		}
	} else if (sel.mode == SEL_LINE) {
		while (b.y > -hn && wrapped(b.y - 1))
			b.y--;
		while (e.y < t.rows - 1 && wrapped(e.y))
			e.y++;
		b.x = 0;
		e.x = MAX(linelen(e.y) - 1, 0);
	}
	/* a double-width character is taken whole */
	if (runeat(e.x, e.y) && e.x + 1 < linelen(e.y)) {
		int n;
		Cell *l = lineat(e.y, &n);
		if (l && l[e.x].a & A_WIDE)
			e.x++;
	}
	sel.nb = b;
	sel.ne = e;
	fullredraw = needdraw = 1;
}

static char *
seltext(void)
{
	size_t cap = 256, len = 0;
	char *s;
	int y;
	if (!sel.on)
		return NULL;
	s = xmalloc(cap);
	for (y = sel.nb.y; y <= sel.ne.y; y++) {
		int n, x, x0 = y == sel.nb.y ? sel.nb.x : 0, x1, last;
		Cell *l = lineat(y, &n);
		if (!l)
			continue;
		x1 = y == sel.ne.y ? MIN(sel.ne.x, n - 1) : n - 1;
		last = x1;
		if (!(l[n - 1].a & A_WRAP) || y == sel.ne.y)
			while (last >= x0 && (l[last].u == ' ' || !l[last].u) && !(l[last].a & A_WDUMMY))
				last--;
		for (x = x0; x <= last; x++) {
			if (l[x].a & A_WDUMMY)
				continue;
			if (len + 8 > cap)
				s = xrealloc(s, cap *= 2);
			len += utf8enc(l[x].u ? l[x].u : ' ', s + len);
		}
		if (y < sel.ne.y && !(l[n - 1].a & A_WRAP && x1 == n - 1)) {
			if (len + 2 > cap)
				s = xrealloc(s, cap *= 2);
			s[len++] = '\n';
		}
	}
	while (len && s[len - 1] == '\n') /* the empty rows under the last line */
		len--;
	s[len] = 0;
	return s;
}

static void
setselection(Atom which, char *text)
{
	if (which == XA_PRIMARY) {
		free(primary);
		primary = text;
	} else {
		free(clipboard);
		clipboard = text;
	}
	XSetSelectionOwner(dpy, which, win, lasttime ? lasttime : CurrentTime);
}

static void
copyto(Atom which)
{
	char *s = seltext();
	if (s)
		setselection(which, s);
}

static void
selrequest(XSelectionRequestEvent *r)
{
	XSelectionEvent ev = { 0 };
	char *text = r->selection == XA_PRIMARY ? primary : r->selection == a_clipboard ? clipboard : NULL;
	Atom prop = r->property == None ? r->target : r->property;
	ev.type = SelectionNotify;
	ev.requestor = r->requestor;
	ev.selection = r->selection;
	ev.target = r->target;
	ev.time = r->time;
	ev.property = None;
	if (r->target == a_targets) {
		Atom list[] = { a_targets, a_utf8, XA_STRING, a_text, a_textplain };
		XChangeProperty(dpy, r->requestor, prop, XA_ATOM, 32, PropModeReplace,
		                (unsigned char *)list, 5);
		ev.property = prop;
	} else if (text && (r->target == a_utf8 || r->target == XA_STRING ||
	                    r->target == a_text || r->target == a_textplain)) {
		XChangeProperty(dpy, r->requestor, prop, r->target == a_text ? a_utf8 : r->target,
		                8, PropModeReplace, (unsigned char *)text, strlen(text));
		ev.property = prop;
	}
	XSendEvent(dpy, r->requestor, True, 0, (XEvent *)&ev);
}

static void
pastetext(const char *s, size_t n)
{
	char *o = xmalloc(n + 16);
	size_t i, k = 0;
	for (i = 0; i < n; i++) {
		if (s[i] == '\r' && i + 1 < n && s[i + 1] == '\n')
			continue;
		if (s[i] == '\n')
			o[k++] = '\r';
		else if (s[i] == 0x1b && t.mode & M_BRACKET)
			continue; /* nothing in a paste ends the paste early */
		else
			o[k++] = s[i];
	}
	if (t.mode & M_BRACKET)
		ttywrite("\033[200~", 6);
	ttywrite(o, k);
	if (t.mode & M_BRACKET)
		ttywrite("\033[201~", 6);
	free(o);
	if (scr) {
		scr = 0;
		fullredraw = needdraw = 1;
	}
}

static void
paste(Atom which)
{
	if (which == XA_PRIMARY ? XGetSelectionOwner(dpy, which) == win && primary
	                        : XGetSelectionOwner(dpy, which) == win && clipboard) {
		const char *s = which == XA_PRIMARY ? primary : clipboard;
		pastetext(s, strlen(s));
		return;
	}
	pasting.which = which;
	XConvertSelection(dpy, which, a_utf8, a_selprop, win, lasttime ? lasttime : CurrentTime);
}

/* reads the property a selection arrived in; 1 when there was some */
static int
readprop(void)
{
	unsigned long off = 0, nitems, rest;
	unsigned char *data;
	Atom type;
	int format, got = 0;
	do {
		if (XGetWindowProperty(dpy, win, a_selprop, off, 65536, False, AnyPropertyType,
		                       &type, &format, &nitems, &rest, &data) != Success)
			break;
		if (type == a_incr) {
			pasting.incr = 1;
			XFree(data);
			XDeleteProperty(dpy, win, a_selprop);
			return 1;
		}
		if (nitems) {
			size_t n = nitems * format / 8;
			pasting.data = xrealloc(pasting.data, pasting.len + n + 1);
			memcpy(pasting.data + pasting.len, data, n);
			pasting.len += n;
			got = 1;
		}
		off += nitems * format / 32;
		XFree(data);
	} while (rest > 0);
	XDeleteProperty(dpy, win, a_selprop);
	return got;
}

static void
pastedone(void)
{
	if (pasting.len)
		pastetext(pasting.data, pasting.len);
	free(pasting.data);
	pasting.data = NULL;
	pasting.len = 0;
	pasting.incr = 0;
}

static void
selnotify(XSelectionEvent *e)
{
	if (e->property == None) {
		if (e->target == a_utf8) /* an old program: ask for plain text */
			XConvertSelection(dpy, e->selection, XA_STRING, a_selprop, win, e->time);
		return;
	}
	readprop();
	if (!pasting.incr)
		pastedone();
}

/* ------------------------------------------------------------ the menu */

static void
menuadd(const char *label, int act, int on)
{
	menu.label[menu.n] = label;
	menu.act[menu.n] = act;
	menu.on[menu.n++] = on;
}

static void
openmenu(int x, int y)
{
	int i, mw = 0;
	XGlyphInfo g;
	memset(&menu, 0, sizeof menu);
	menuadd("Copy", MN_COPY, sel.on);
	menuadd("Paste", MN_PASTE, 1);
	menuadd("Select All", MN_SELALL, 1);
	menuadd("", 0, 0);
	menuadd("Clear Scrollback", MN_CLEAR, hn > 0);
	menuadd("Reset Terminal", MN_RESET, 1);
	menuadd("", 0, 0);
	menuadd("Bigger Text", MN_BIGGER, 1);
	menuadd("Smaller Text", MN_SMALLER, fontsize > 5);
	menuadd("Actual Size", MN_ACTUAL, fontsize != deffontsize);
	for (i = 0; i < menu.n; i++) {
		XftTextExtentsUtf8(dpy, fchrome, (const FcChar8 *)menu.label[i], strlen(menu.label[i]), &g);
		mw = MAX(mw, g.xOff);
	}
	menu.w = mw + P(40);
	menu.h = P(6);
	for (i = 0; i < menu.n; i++)
		menu.h += menu.label[i][0] ? menurowh() : P(8);
	menu.x = MIN(x, W - menu.w - P(4));
	menu.y = MIN(y, H - menu.h - P(4));
	menu.hover = -1;
	menu.open = 1;
	menu.opened = nowms();
	fullredraw = needdraw = 1;
}

static int
menuitemat(int x, int y)
{
	int i, yy = menu.y + P(3);
	if (x < menu.x || x >= menu.x + menu.w)
		return -1;
	for (i = 0; i < menu.n; i++) {
		int h = menu.label[i][0] ? menurowh() : P(8);
		if (y >= yy && y < yy + h)
			return menu.label[i][0] && menu.on[i] ? i : -1;
		yy += h;
	}
	return -1;
}

static void zoom(double size);

static void
menuaction(int act)
{
	switch (act) {
	case MN_COPY: copyto(a_clipboard); break;
	case MN_PASTE: paste(a_clipboard); break;
	case MN_SELALL:
		sel.mode = SEL_CHAR;
		sel.ob.x = 0; sel.ob.y = t.isalt ? 0 : -hn;
		sel.oe.x = t.cols - 1; sel.oe.y = t.rows - 1;
		sel.on = 1;
		selnormalise();
		copyto(XA_PRIMARY);
		break;
	case MN_CLEAR: clearhist(); break;
	case MN_RESET:
		treset();
		settitle(opt_title);
		ttywrite("\014", 1); /* ^L: the shell redraws its prompt */
		break;
	case MN_BIGGER: zoom(fontsize + 1); break;
	case MN_SMALLER: zoom(MAX(fontsize - 1, 4)); break;
	case MN_ACTUAL: zoom(deffontsize); break;
	}
}

static void
closemenu(void)
{
	menu.open = 0;
	fullredraw = needdraw = 1;
}

/* ------------------------------------------------------------ input */

static void
fitgrid(void)
{
	tresize((W - SBW - 2 * P(pad)) / cw, (H - 2 * P(pad)) / ch);
	ttyresize();
}

static void
zoom(double size)
{
	loadfonts(size);
	fitgrid();
	fullredraw = needdraw = 1;
}

static void
snapdown(void)
{
	if (scr) {
		scr = 0;
		fullredraw = needdraw = 1;
	}
}

static void
scrollview(int n)
{
	int s = CLAMP(scr + n, 0, hn);
	if (t.isalt)
		s = 0;
	if (s != scr) {
		scr = s;
		fullredraw = needdraw = 1;
	}
}

static void
sendkey(const char *s)
{
	ttywrite(s, strlen(s));
}

/* a key with an xterm code: CSI n ~, or CSI 1 ; mods X, or SS3 X */
static void
keycode(int n, char final, int mods, int ss3)
{
	char b[32];
	if (n && mods > 1)
		snprintf(b, sizeof b, "\033[%d;%d%c", n, mods, final);
	else if (n)
		snprintf(b, sizeof b, "\033[%d%c", n, final);
	else if (mods > 1)
		snprintf(b, sizeof b, "\033[1;%d%c", mods, final);
	else
		snprintf(b, sizeof b, ss3 ? "\033O%c" : "\033[%c", final);
	sendkey(b);
}

static int
specialkey(KeySym ks, unsigned state)
{
	int mods = 1 + (state & ShiftMask ? 1 : 0) + (state & Mod1Mask ? 2 : 0) + (state & ControlMask ? 4 : 0);
	int app = t.mode & M_APPCURSOR;
	switch (ks) {
	case XK_Up: case XK_KP_Up: keycode(0, 'A', mods, app); return 1;
	case XK_Down: case XK_KP_Down: keycode(0, 'B', mods, app); return 1;
	case XK_Right: case XK_KP_Right: keycode(0, 'C', mods, app); return 1;
	case XK_Left: case XK_KP_Left: keycode(0, 'D', mods, app); return 1;
	case XK_Home: case XK_KP_Home: keycode(0, 'H', mods, app); return 1;
	case XK_End: case XK_KP_End: keycode(0, 'F', mods, app); return 1;
	case XK_KP_Begin: keycode(0, 'E', mods, app); return 1;
	case XK_Insert: case XK_KP_Insert: keycode(2, '~', mods, 0); return 1;
	case XK_Delete: case XK_KP_Delete: keycode(3, '~', mods, 0); return 1;
	case XK_Prior: case XK_KP_Prior: keycode(5, '~', mods, 0); return 1;
	case XK_Next: case XK_KP_Next: keycode(6, '~', mods, 0); return 1;
	case XK_F1: keycode(0, 'P', mods, 1); return 1;
	case XK_F2: keycode(0, 'Q', mods, 1); return 1;
	case XK_F3: keycode(0, 'R', mods, 1); return 1;
	case XK_F4: keycode(0, 'S', mods, 1); return 1;
	case XK_F5: keycode(15, '~', mods, 0); return 1;
	case XK_F6: keycode(17, '~', mods, 0); return 1;
	case XK_F7: keycode(18, '~', mods, 0); return 1;
	case XK_F8: keycode(19, '~', mods, 0); return 1;
	case XK_F9: keycode(20, '~', mods, 0); return 1;
	case XK_F10: keycode(21, '~', mods, 0); return 1;
	case XK_F11: keycode(23, '~', mods, 0); return 1;
	case XK_F12: keycode(24, '~', mods, 0); return 1;
	case XK_ISO_Left_Tab: sendkey("\033[Z"); return 1;
	case XK_BackSpace:
		if (state & ControlMask)
			sendkey(state & Mod1Mask ? "\033\010" : "\010");
		else
			sendkey(state & Mod1Mask ? "\033\177" : "\177");
		return 1;
	case XK_Return:
		sendkey(state & Mod1Mask ? (t.mode & M_LNM ? "\033\r\n" : "\033\r") : t.mode & M_LNM ? "\r\n" : "\r");
		return 1;
	case XK_KP_Enter:
		sendkey(t.mode & M_APPKEYPAD ? "\033OM" : t.mode & M_LNM ? "\r\n" : "\r");
		return 1;
	}
	return 0;
}

static void
keypress(XKeyEvent *e)
{
	char b[64];
	KeySym ks = NoSymbol;
	Status st = 0;
	int n;
	unsigned state = e->state;
	if (xic)
		n = Xutf8LookupString(xic, e, b, sizeof b - 1, &ks, &st);
	else
		n = XLookupString(e, b, sizeof b - 1, &ks, NULL);
	if (n < 0 || st == XBufferOverflow)
		n = 0;
	if (menu.open) {
		if (ks == XK_Escape)
			closemenu();
		return;
	}
	if ((state & (ControlMask | ShiftMask)) == (ControlMask | ShiftMask)) {
		switch (ks) {
		case XK_A: case XK_a: menuaction(MN_SELALL); return;
		case XK_C: case XK_c: copyto(a_clipboard); return;
		case XK_V: case XK_v: paste(a_clipboard); return;
		case XK_plus: case XK_equal: zoom(fontsize + 1); return;
		case XK_minus: case XK_underscore: zoom(MAX(fontsize - 1, 4)); return;
		case XK_0: case XK_parenright: zoom(deffontsize); return;
		}
	}
	if (state & ShiftMask && !(state & (ControlMask | Mod1Mask))) {
		switch (ks) {
		case XK_Insert: paste(XA_PRIMARY); return;
		case XK_Prior:
			if (!t.isalt) { scrollview(t.rows - 1); return; }
			break;
		case XK_Next:
			if (!t.isalt) { scrollview(-(t.rows - 1)); return; }
			break;
		case XK_Home:
			if (!t.isalt && hn) { scrollview(hn); return; }
			break;
		case XK_End:
			if (!t.isalt && scr) { scrollview(-hn); return; }
			break;
		}
	}
	blinkon = 1;
	nextblink = nowms() + blinktime;
	if (specialkey(ks, state)) {
		snapdown();
		return;
	}
	if (n <= 0)
		return;
	snapdown();
	if (state & Mod1Mask && n == 1)
		ttywrite("\033", 1);
	ttywrite(b, n);
}

/* ------------------------------------------------------------ the mouse */

static void
cellat(int px, int py, int *x, int *y)
{
	*x = CLAMP((px - P(pad)) / cw, 0, t.cols - 1);
	*y = CLAMP((py - P(pad)) / ch, 0, t.rows - 1);
	if (px < P(pad))
		*x = 0;
	if (py < P(pad))
		*y = 0;
}

static int mheld; /* buttons down, for motion reports: 1, 2, 4 */
static int lastmx = -1, lastmy = -1;

static void
mousereport(int button, unsigned state, int px, int py, int kind) /* 0 press, 1 release, 2 motion */
{
	int x, y, b;
	char s[64];
	cellat(px, py, &x, &y);
	if (kind == 2) {
		if (x == lastmx && y == lastmy)
			return;
		if (!(t.mode & M_MANY) && !(t.mode & M_MDRAG && mheld))
			return;
		b = mheld & 1 ? 0 : mheld & 2 ? 1 : mheld & 4 ? 2 : 3;
		b += 32;
	} else {
		if (button >= 4 && button <= 7) {
			if (kind == 1)
				return;
			b = 64 + button - 4;
		} else
			b = button - 1;
		if (kind == 1 && !(t.mode & M_MSGR))
			b = 3;
		if (t.mode & M_MX10 && kind == 1)
			return;
	}
	lastmx = x;
	lastmy = y;
	if (!(t.mode & M_MX10)) {
		if (state & ShiftMask) b += 4;
		if (state & Mod1Mask) b += 8;
		if (state & ControlMask) b += 16;
	}
	if (t.mode & M_MSGR)
		snprintf(s, sizeof s, "\033[<%d;%d;%d%c", b, x + 1, y + 1, kind == 1 ? 'm' : 'M');
	else {
		if (x > 222 || y > 222)
			return;
		snprintf(s, sizeof s, "\033[M%c%c%c", 32 + b, 33 + x, 33 + y);
	}
	sendkey(s);
}

static int
sbpart(int px, int py)
{
	int ty, th;
	if (px < W - SBW || !scrollable())
		return SB_NONE;
	if (py < SBW)
		return SB_UP;
	if (py >= H - SBW)
		return SB_DOWN;
	thumbrect(&ty, &th);
	if (py < ty)
		return SB_PGUP;
	if (py >= ty + th)
		return SB_PGDN;
	return SB_THUMB;
}

static void
sbstep(void)
{
	switch (sb.press) {
	case SB_UP: scrollview(1); break;
	case SB_DOWN: scrollview(-1); break;
	case SB_PGUP: scrollview(t.rows - 1); break;
	case SB_PGDN: scrollview(-(t.rows - 1)); break;
	}
}

static void
sbdrag(int py)
{
	int ty, th, trackh = H - 2 * SBW, top;
	thumbrect(&ty, &th);
	if (trackh - th <= 0)
		return;
	top = CLAMP(py - sb.grab - SBW, 0, trackh - th);
	scrollview(hn - (int)((long long)top * hn / (trackh - th)) - scr);
}

static void
buttonpress(XButtonEvent *e)
{
	int x, y, part;
	long long now = nowms();
	lasttime = e->time;
	if (menu.open) {
		int i = menuitemat(e->x, e->y);
		if (i >= 0) {
			menu.hover = i;
			menu.sticky = 0; /* chosen on release */
		} else
			closemenu();
		return;
	}
	if ((part = sbpart(e->x, e->y)) != SB_NONE) {
		if (e->button != Button1)
			return;
		sb.press = part;
		sb.inside = 1;
		if (part == SB_THUMB) {
			int ty, th;
			thumbrect(&ty, &th);
			sb.grab = e->y - ty;
		} else {
			sbstep();
			sb.next = now + 350;
		}
		needdraw = 1;
		return;
	}
	if (e->x >= W - SBW)
		return;
	if (t.mode & M_MOUSE && !(e->state & ShiftMask)) {
		if (e->button <= 3)
			mheld |= 1 << (e->button - 1);
		mousereport(e->button, e->state, e->x, e->y, 0);
		return;
	}
	switch (e->button) {
	case Button4: case Button5: {
		int up = e->button == Button4;
		if (t.isalt) {
			if (t.mode & M_ALTSCROLL) {
				int i;
				for (i = 0; i < wheellines; i++)
					sendkey(up ? (t.mode & M_APPCURSOR ? "\033OA" : "\033[A")
					           : (t.mode & M_APPCURSOR ? "\033OB" : "\033[B"));
			}
		} else
			scrollview(up ? wheellines : -wheellines);
		return;
	}
	case Button1:
		cellat(e->x, e->y, &x, &y);
		y -= scr;
		if (e->state & ShiftMask && sel.on) {
			sel.oe.x = x;
			sel.oe.y = y;
			sel.dragging = 1;
			selnormalise();
			return;
		}
		if (now - lastclick < dbltime && x == clickx && y == clicky)
			clicks = clicks % 3 + 1;
		else
			clicks = 1;
		lastclick = now;
		clickx = x;
		clicky = y;
		selclear();
		sel.mode = clicks == 3 ? SEL_LINE : clicks == 2 ? SEL_WORD : SEL_CHAR;
		sel.ob.x = sel.oe.x = x;
		sel.ob.y = sel.oe.y = y;
		sel.dragging = 1;
		if (clicks > 1) {
			sel.on = 1;
			selnormalise();
		}
		break;
	case Button2:
		paste(XA_PRIMARY);
		break;
	case Button3:
		openmenu(e->x, e->y);
		break;
	}
}

static void
buttonrelease(XButtonEvent *e)
{
	lasttime = e->time;
	if (menu.open) {
		int i = menuitemat(e->x, e->y);
		/* a quick click leaves the menu open, to choose from with another */
		if (e->button == Button3 && nowms() - menu.opened < 300 && menu.hover < 0) {
			menu.sticky = 1;
			return;
		}
		if (i >= 0) {
			int act = menu.act[i];
			closemenu();
			menuaction(act);
		} else if (!menu.sticky || e->button != Button3)
			closemenu();
		return;
	}
	if (sb.press) {
		sb.press = SB_NONE;
		needdraw = 1;
		return;
	}
	if (t.mode & M_MOUSE && !(e->state & ShiftMask) && e->button <= 3 && mheld) {
		mheld &= ~(1 << (e->button - 1));
		mousereport(e->button, e->state, e->x, e->y, 1);
		return;
	}
	mheld = 0;
	if (e->button == Button1 && sel.dragging) {
		sel.dragging = 0;
		autoscroll = 0;
		if (sel.on)
			copyto(XA_PRIMARY);
	}
}

static void
pointershape(int px)
{
	static int arrow = -1;
	static Cursor carrow;
	int want = px >= W - SBW || menu.open;
	if (!carrow)
		carrow = XCreateFontCursor(dpy, XC_left_ptr);
	if (want != arrow) {
		XDefineCursor(dpy, win, want ? carrow : ccur);
		arrow = want;
	}
}

static void
motion(XMotionEvent *e)
{
	int x, y;
	lasttime = e->time;
	pointershape(e->x);
	if (menu.open) {
		int i = menuitemat(e->x, e->y);
		if (i != menu.hover) {
			menu.hover = i;
			needdraw = 1;
		}
		return;
	}
	if (sb.press) {
		if (sb.press == SB_THUMB)
			sbdrag(e->y);
		else {
			int in = sbpart(e->x, e->y) == sb.press;
			if (in != sb.inside) {
				sb.inside = in;
				needdraw = 1;
			}
		}
		return;
	}
	if (t.mode & M_MOUSE && !(e->state & ShiftMask)) {
		mousereport(0, e->state, e->x, e->y, 2);
		return;
	}
	if (!sel.dragging)
		return;
	autoscroll = e->y < P(pad) ? 1 : e->y >= P(pad) + t.rows * ch ? -1 : 0;
	cellat(e->x, e->y, &x, &y);
	y -= scr;
	if (!sel.on && x == sel.ob.x && y == sel.ob.y)
		return;
	sel.on = 1;
	sel.oe.x = x;
	sel.oe.y = y;
	selnormalise();
}

/* ------------------------------------------------------------ X setup */

static void
setupx(void)
{
	XSetWindowAttributes wa;
	XClassHint ch_ = { opt_name, opt_class };
	XWMHints wmh = { .flags = InputHint, .input = True };
	XSizeHints *sh;
	pid_t pid = getpid();
	const char *chs;
	char cf[256], *p;
	int px = 12;

	if (!(dpy = XOpenDisplay(NULL)))
		die("platina: can't open the display");
	xscr = DefaultScreen(dpy);
	visual = DefaultVisual(dpy, xscr);
	cmap = DefaultColormap(dpy, xscr);
	depth = DefaultDepth(dpy, xscr);
	S = DisplayHeight(dpy, xscr) >= 2100 ? 3 : DisplayHeight(dpy, xscr) >= 1300 ? 2 : 1;
	if (getenv("PLATINA_SCALE") && atoi(getenv("PLATINA_SCALE")) > 0)
		S = atoi(getenv("PLATINA_SCALE"));
	if (!FcInit())
		die("platina: fontconfig failed");

	loadfonts(0);
	/* the chrome font, its pixel size scaled */
	snprintf(cf, sizeof cf, "%s", chromefont);
	if ((p = strstr(cf, "pixelsize="))) {
		char rest[200] = "", *q = strchr(p, ':');
		px = atoi(p + 10);
		if (q)
			snprintf(rest, sizeof rest, "%s", q);
		snprintf(p, sizeof cf - (p - cf), "pixelsize=%d%s", px * S, rest);
	}
	chs = cf;
	if (!(fchrome = XftFontOpenName(dpy, xscr, chs)))
		die("platina: can't open the font %s", chs);

	{
		int i;
		for (i = 0; i < NPAL; i++)
			resetpalette(i);
	}
	rgb_select = hexrgb(col_select);
	c_face = hexrgb(col_face); c_light = hexrgb(col_light); c_shadow = hexrgb(col_shadow);
	c_dark = hexrgb(col_dark); c_track = hexrgb(col_track); c_black = hexrgb(col_black);
	c_hilite = hexrgb(col_hilite);

	W = 80 * cw + 2 * P(pad) + SBW;
	H = 24 * ch + 2 * P(pad);
	wa.background_pixel = xcol(pal[C_BG]).pixel;
	wa.bit_gravity = NorthWestGravity;
	wa.event_mask = KeyPressMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
	                ExposureMask | StructureNotifyMask | FocusChangeMask | PropertyChangeMask;
	win = XCreateWindow(dpy, RootWindow(dpy, xscr), 0, 0, W, H, 0, depth, InputOutput, visual,
	                    CWBackPixel | CWBitGravity | CWEventMask, &wa);
	gc = XCreateGC(dpy, win, 0, NULL);
	XSetGraphicsExposures(dpy, gc, False);
	buf = XCreatePixmap(dpy, win, W, H, depth);
	xd = XftDrawCreate(dpy, buf, visual, cmap);

	a_wmproto = XInternAtom(dpy, "WM_PROTOCOLS", False);
	a_wmdelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	a_netname = XInternAtom(dpy, "_NET_WM_NAME", False);
	a_netpid = XInternAtom(dpy, "_NET_WM_PID", False);
	a_utf8 = XInternAtom(dpy, "UTF8_STRING", False);
	a_targets = XInternAtom(dpy, "TARGETS", False);
	a_clipboard = XInternAtom(dpy, "CLIPBOARD", False);
	a_incr = XInternAtom(dpy, "INCR", False);
	a_text = XInternAtom(dpy, "TEXT", False);
	a_textplain = XInternAtom(dpy, "text/plain;charset=utf-8", False);
	a_selprop = XInternAtom(dpy, "PLATINA_SELECTION", False);

	XSetWMProtocols(dpy, win, &a_wmdelete, 1);
	XSetClassHint(dpy, win, &ch_);
	XSetWMHints(dpy, win, &wmh);
	XChangeProperty(dpy, win, a_netpid, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1);
	sh = XAllocSizeHints();
	sh->flags = PResizeInc | PBaseSize | PMinSize;
	sh->width_inc = cw;
	sh->height_inc = ch;
	sh->base_width = sh->min_width = 2 * P(pad) + SBW;
	sh->base_height = sh->min_height = 2 * P(pad);
	XSetWMNormalHints(dpy, win, sh);
	XFree(sh);
	settitle(opt_title);

	ccur = XCreateFontCursor(dpy, XC_xterm);
	XDefineCursor(dpy, win, ccur);

	XSetLocaleModifiers("");
	if ((xim = XOpenIM(dpy, NULL, NULL, NULL)) ||
	    (XSetLocaleModifiers("@im=local"), (xim = XOpenIM(dpy, NULL, NULL, NULL))))
		xic = XCreateIC(xim, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
		                XNClientWindow, win, XNFocusWindow, win, NULL);

	tresize(80, 24);
	treset();
	XMapWindow(dpy, win);
	XSync(dpy, False);
}

static void
configure(int w, int h)
{
	if (w == W && h == H)
		return;
	W = w;
	H = h;
	XftDrawDestroy(xd);
	XFreePixmap(dpy, buf);
	buf = XCreatePixmap(dpy, win, W, H, depth);
	xd = XftDrawCreate(dpy, buf, visual, cmap);
	if (menu.open)
		menu.open = 0;
	fitgrid();
	fullredraw = needdraw = 1;
}

static void
xevent(XEvent *ev)
{
	switch (ev->type) {
	case KeyPress:
		lasttime = ev->xkey.time;
		keypress(&ev->xkey);
		break;
	case ButtonPress: buttonpress(&ev->xbutton); break;
	case ButtonRelease: buttonrelease(&ev->xbutton); break;
	case MotionNotify: motion(&ev->xmotion); break;
	case Expose:
		XCopyArea(dpy, buf, win, gc, ev->xexpose.x, ev->xexpose.y, ev->xexpose.width,
		          ev->xexpose.height, ev->xexpose.x, ev->xexpose.y);
		break;
	case ConfigureNotify:
		configure(ev->xconfigure.width, ev->xconfigure.height);
		break;
	case FocusIn: case FocusOut:
		if (ev->xfocus.mode == NotifyGrab)
			break;
		focused = ev->type == FocusIn;
		if (xic)
			(focused ? XSetICFocus : XUnsetICFocus)(xic);
		if (focused) {
			XWMHints *h = XGetWMHints(dpy, win);
			if (h && h->flags & XUrgencyHint) {
				h->flags &= ~XUrgencyHint;
				XSetWMHints(dpy, win, h);
			}
			if (h)
				XFree(h);
		}
		if (t.mode & M_FOCUS)
			sendkey(focused ? "\033[I" : "\033[O");
		blinkon = 1;
		setdirty(t.c.y, t.c.y);
		break;
	case SelectionRequest: selrequest(&ev->xselectionrequest); break;
	case SelectionNotify: selnotify(&ev->xselection); break;
	case SelectionClear:
		if (ev->xselectionclear.selection == XA_PRIMARY) {
			free(primary);
			primary = NULL;
			selclear();
		} else if (ev->xselectionclear.selection == a_clipboard) {
			free(clipboard);
			clipboard = NULL;
		}
		break;
	case PropertyNotify:
		/* the next piece of a large paste */
		if (pasting.incr && ev->xproperty.atom == a_selprop && ev->xproperty.state == PropertyNewValue)
			if (!readprop())
				pastedone();
		break;
	case ClientMessage:
		if (ev->xclient.message_type == a_wmproto && (Atom)ev->xclient.data.l[0] == a_wmdelete) {
			kill(child, SIGHUP);
			exit(0);
		}
		break;
	}
}

/* ------------------------------------------------------------ main */

static void
usage(void)
{
	die("usage: platina [-c class] [-n name] [-t title] [-f font] [-d dir] [-e command [args...]]");
}

int
main(int argc, char *argv[])
{
	int i, xfd;
	setlocale(LC_ALL, "");
	if (!strstr(setlocale(LC_CTYPE, NULL), "UTF-8") && !strstr(setlocale(LC_CTYPE, NULL), "utf8"))
		if (!setlocale(LC_CTYPE, "C.UTF-8"))
			setlocale(LC_CTYPE, "en_US.UTF-8");

	for (i = 1; i < argc; i++) {
		char *a = argv[i];
		if (!strcmp(a, "-e")) {
			if (i + 1 < argc)
				opt_cmd = &argv[i + 1];
			break;
		} else if (a[0] != '-') {
			opt_cmd = &argv[i];
			break;
		} else if (!strcmp(a, "-v")) {
			puts("platina " VERSION);
			return 0;
		} else if (i + 1 >= argc)
			usage();
		else if (!strcmp(a, "-c"))
			opt_class = argv[++i];
		else if (!strcmp(a, "-n"))
			opt_name = argv[++i];
		else if (!strcmp(a, "-t") || !strcmp(a, "-T"))
			opt_title = argv[++i];
		else if (!strcmp(a, "-f"))
			opt_font = argv[++i];
		else if (!strcmp(a, "-d"))
			opt_dir = argv[++i];
		else
			usage();
	}
	if (opt_cmd && !opt_cmd[0])
		opt_cmd = NULL;
	if (opt_cmd && !strcmp(opt_title, "Terminal"))
		opt_title = opt_cmd[0];

	hcap = MAX(scrollback, 0);
	hist = calloc(hcap ? hcap : 1, sizeof *hist);
	setupx();
	ttynew();
	xfd = ConnectionNumber(dpy);

	for (;;) {
		fd_set rf, wf;
		struct timeval tv, *tvp = NULL;
		long long now = nowms(), due = -1;
		int r;

		if (gotchld) {
			gotchld = 0;
			childgone();
		}
		FD_ZERO(&rf);
		FD_ZERO(&wf);
		FD_SET(xfd, &rf);
		FD_SET(ttyfd, &rf);
		if (outlen)
			FD_SET(ttyfd, &wf);

		if (needdraw)
			due = firstpending ? MIN(drawdue, firstpending + 25) : now;
		if (t.mode & M_SYNC && needdraw)
			due = MAX(due, syncstart + 150);
		if (blinking() && focused && !(t.mode & M_HIDE))
			due = due < 0 ? nextblink : MIN(due, nextblink);
		if (sb.press && sb.press != SB_THUMB && sb.inside)
			due = due < 0 ? sb.next : MIN(due, sb.next);
		if (autoscroll)
			due = due < 0 ? now + 50 : MIN(due, now + 50);
		if (XPending(dpy))
			due = now;
		if (due >= 0) {
			long long w = MAX(due - now, 0);
			tv.tv_sec = w / 1000;
			tv.tv_usec = (w % 1000) * 1000;
			tvp = &tv;
		}
		r = select(MAX(xfd, ttyfd) + 1, &rf, &wf, NULL, tvp);
		if (r < 0 && errno != EINTR)
			die("platina: select: %s", strerror(errno));
		now = nowms();
		if (r > 0 && FD_ISSET(ttyfd, &rf) && ttyread()) {
			if (!firstpending)
				firstpending = now;
			drawdue = now + 4;
			needdraw = 1;
			blinkon = 1;
			nextblink = now + blinktime;
		}
		if (r > 0 && FD_ISSET(ttyfd, &wf))
			ttyflush();
		while (XPending(dpy)) {
			XEvent ev;
			XNextEvent(dpy, &ev);
			if (XFilterEvent(&ev, None))
				continue;
			xevent(&ev);
			firstpending = 0; /* draw straight away after input */
		}
		now = nowms();
		if (blinking() && focused && now >= nextblink) {
			blinkon = !blinkon;
			nextblink = now + blinktime;
			setdirty(t.c.y, t.c.y);
		}
		if (sb.press && sb.press != SB_THUMB && sb.inside && now >= sb.next) {
			sbstep();
			sb.next = now + 50;
		}
		if (autoscroll && sel.dragging) {
			Window rw, cw_;
			int rx, ry, wx, wy, x, y;
			unsigned m;
			scrollview(autoscroll);
			if (XQueryPointer(dpy, win, &rw, &cw_, &rx, &ry, &wx, &wy, &m)) {
				cellat(wx, wy, &x, &y);
				sel.on = 1;
				sel.oe.x = x;
				sel.oe.y = y - scr;
				selnormalise();
			}
		}
		if (needdraw && (!firstpending || now >= drawdue || now >= firstpending + 25))
			draw();
	}
}
