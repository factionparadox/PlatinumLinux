/*
 * platinum-wm - a HyperCard-style window manager for Platinum Linux.
 *
 * Every window is a card. Each workspace is a stack of cards, and only one
 * card is on screen at a time, fullscreen under a Platinum menu bar.
 * Dialogs float centred over their card. Hidden cards are unmapped, so
 * they cost nothing to draw, and a hook is told which apps are hidden so
 * the power policy can throttle them.
 *
 * Written in the style of dwm: one C file, settings in config.h.
 * See LICENSE for copyright and licence details.
 */
#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <X11/Xlib.h>
#include <X11/Xproto.h>
#include <X11/Xutil.h>
#include <X11/XF86keysym.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define LENGTH(X) (sizeof(X) / sizeof((X)[0]))
#define CLEANMASK(m) ((m) & (ShiftMask | ControlMask | Mod1Mask | Mod4Mask))
#define MAXWS 9

typedef union {
	int i;
	const void *v;
} Arg;

typedef struct {
	unsigned int mod;
	KeySym keysym;
	void (*func)(const Arg *);
	Arg arg;
} Key;

typedef struct Client Client;
struct Client {
	Window win;
	int ws;
	int isfloat, isfull;
	int x, y, w, h;          /* requested geometry, used for floats */
	int ignoreunmap;         /* unmaps we caused ourselves */
	pid_t pid;
	char name[256];
	Client *next;            /* card order, all workspaces */
};

enum { WMProtocols, WMDelete, WMState, WMTakeFocus, WMLast };
enum {
	NetSupported, NetWMName, NetWMState, NetWMCheck, NetWMFullscreen,
	NetActiveWindow, NetWMWindowType, NetWMWindowTypeDialog,
	NetWMWindowTypeUtility, NetWMWindowTypeSplash, NetClientList,
	NetCurrentDesktop, NetNumberOfDesktops, NetWMPid, NetLast
};

/* actions, used by config.h */
static void spawn(const Arg *arg);
static void view(const Arg *arg);
static void sendtows(const Arg *arg);
static void cardfirst(const Arg *arg);
static void cardprev(const Arg *arg);
static void cardnext(const Arg *arg);
static void cardlast(const Arg *arg);
static void back(const Arg *arg);
static void home(const Arg *arg);
static void killclient(const Arg *arg);
static void quit(const Arg *arg);

#include "config.h"

static Display *dpy;
static Window root, bar, wmcheck;
/* drag and drop: holding a drag over the menu bar flips through the cards,
 * like the Mac's spring-loaded folders, so you can drop on another card */
static Atom xdndaware, xdndenter, xdndposition, xdndstatus, xdndleave, xdnddrop,
            xdndfinished;
static Window springsrc;
static long springsince, springlast;
static int screen, sw, sh, bh;
static int curws;
static int running = 1;
static Client *clients;
static Client *sel[MAXWS];          /* current card per stack */
static Client *lastcard;            /* for Back */
static int lastws = -1;
static Atom wmatom[WMLast], netatom[NetLast];
static XftFont *font;
static XftDraw *draw;
static XftColor xcol_text, xcol_dim;
static unsigned long pix_bar, pix_stripe, pix_line, pix_border;
static GC gc;
static Pixmap barbuf;
static char status[256];
static unsigned int numlockmask;
static int (*xerrorxlib)(Display *, XErrorEvent *);

/* ---------- helpers ---------- */

static void
die(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

static unsigned long
getpixel(const char *hex)
{
	XColor c;
	Colormap cmap = DefaultColormap(dpy, screen);
	if (!XParseColor(dpy, cmap, hex, &c) || !XAllocColor(dpy, cmap, &c))
		die("platinum-wm: cannot allocate colour %s", hex);
	return c.pixel;
}

static void
getxftcolor(const char *hex, XftColor *out)
{
	if (!XftColorAllocName(dpy, DefaultVisual(dpy, screen),
	    DefaultColormap(dpy, screen), hex, out))
		die("platinum-wm: cannot allocate colour %s", hex);
}

static Client *
wintoclient(Window w)
{
	Client *c;
	for (c = clients; c; c = c->next)
		if (c->win == w)
			return c;
	return NULL;
}

/* cards (non-floating clients) on a stack, in order */
static Client *
firstcard(int ws)
{
	Client *c;
	for (c = clients; c; c = c->next)
		if (c->ws == ws && !c->isfloat)
			return c;
	return NULL;
}

static Client *
lastcardon(int ws)
{
	Client *c, *r = NULL;
	for (c = clients; c; c = c->next)
		if (c->ws == ws && !c->isfloat)
			r = c;
	return r;
}

static Client *
nextcard(Client *s)
{
	Client *c;
	for (c = s->next; c; c = c->next)
		if (c->ws == s->ws && !c->isfloat)
			return c;
	return firstcard(s->ws); /* wrap, like HyperCard */
}

static Client *
prevcard(Client *s)
{
	Client *c, *r = NULL;
	for (c = clients; c && c != s; c = c->next)
		if (c->ws == s->ws && !c->isfloat)
			r = c;
	return r ? r : lastcardon(s->ws);
}

static void
cardpos(int ws, int *pos, int *total)
{
	Client *c;
	*pos = *total = 0;
	for (c = clients; c; c = c->next)
		if (c->ws == ws && !c->isfloat) {
			(*total)++;
			if (c == sel[ws])
				*pos = *total;
		}
}

static int
gettextprop(Window w, Atom atom, char *text, unsigned int size)
{
	char **list = NULL;
	int n;
	XTextProperty name;

	if (!text || size == 0)
		return 0;
	text[0] = '\0';
	if (!XGetTextProperty(dpy, w, &name, atom) || !name.nitems)
		return 0;
	if (name.encoding == XA_STRING) {
		strncpy(text, (char *)name.value, size - 1);
	} else if (XmbTextPropertyToTextList(dpy, &name, &list, &n) >= Success
	    && n > 0 && *list) {
		strncpy(text, *list, size - 1);
		XFreeStringList(list);
	}
	text[size - 1] = '\0';
	XFree(name.value);
	return 1;
}

static void
updatetitle(Client *c)
{
	if (!gettextprop(c->win, netatom[NetWMName], c->name, sizeof c->name))
		gettextprop(c->win, XA_WM_NAME, c->name, sizeof c->name);
	if (!c->name[0])
		strcpy(c->name, "Untitled");
}

static Atom
getatomprop(Window w, Atom prop)
{
	int di;
	unsigned long dl, n;
	unsigned char *p = NULL;
	Atom da, atom = None;

	if (XGetWindowProperty(dpy, w, prop, 0L, sizeof atom, False, XA_ATOM,
	    &da, &di, &n, &dl, &p) == Success && p) {
		if (n)
			atom = *(Atom *)p;
		XFree(p);
	}
	return atom;
}

static pid_t
getpid_of(Window w)
{
	int di;
	unsigned long dl, n;
	unsigned char *p = NULL;
	Atom da;
	pid_t pid = 0;

	if (XGetWindowProperty(dpy, w, netatom[NetWMPid], 0L, 1L, False,
	    XA_CARDINAL, &da, &di, &n, &dl, &p) == Success && p) {
		if (n)
			pid = (pid_t)*(unsigned long *)p;
		XFree(p);
	}
	return pid;
}

static void
setwmstate(Client *c, long state)
{
	long data[] = { state, None };
	XChangeProperty(dpy, c->win, wmatom[WMState], wmatom[WMState], 32,
	    PropModeReplace, (unsigned char *)data, 2);
}

static int
sendevent(Client *c, Atom proto)
{
	int n, exists = 0;
	Atom *protocols;
	XEvent ev;

	if (XGetWMProtocols(dpy, c->win, &protocols, &n)) {
		while (!exists && n--)
			exists = protocols[n] == proto;
		XFree(protocols);
	}
	if (exists) {
		memset(&ev, 0, sizeof ev);
		ev.type = ClientMessage;
		ev.xclient.window = c->win;
		ev.xclient.message_type = wmatom[WMProtocols];
		ev.xclient.format = 32;
		ev.xclient.data.l[0] = proto;
		ev.xclient.data.l[1] = CurrentTime;
		XSendEvent(dpy, c->win, False, NoEventMask, &ev);
	}
	return exists;
}

static void
updateclientlist(void)
{
	Client *c;
	XDeleteProperty(dpy, root, netatom[NetClientList]);
	for (c = clients; c; c = c->next)
		XChangeProperty(dpy, root, netatom[NetClientList], XA_WINDOW, 32,
		    PropModeAppend, (unsigned char *)&c->win, 1);
}

static void
setcurrentdesktop(void)
{
	long d = curws;
	XChangeProperty(dpy, root, netatom[NetCurrentDesktop], XA_CARDINAL, 32,
	    PropModeReplace, (unsigned char *)&d, 1);
}

/* ---------- status ---------- */

static int
readint(const char *path, int *out)
{
	FILE *f = fopen(path, "r");
	int ok;
	if (!f)
		return 0;
	ok = fscanf(f, "%d", out) == 1;
	fclose(f);
	return ok;
}

static int
readword(const char *path, char *buf, size_t n)
{
	FILE *f = fopen(path, "r");
	if (!f)
		return 0;
	if (!fgets(buf, (int)n, f))
		buf[0] = '\0';
	buf[strcspn(buf, "\n")] = '\0';
	fclose(f);
	return 1;
}

static void
battery(char *out, size_t n)
{
	DIR *d = opendir("/sys/class/power_supply");
	struct dirent *e;
	char path[512], st[32];
	int cap;

	out[0] = '\0';
	if (!d)
		return;
	while ((e = readdir(d))) {
		if (strncmp(e->d_name, "BAT", 3))
			continue;
		snprintf(path, sizeof path, "/sys/class/power_supply/%s/capacity", e->d_name);
		if (!readint(path, &cap))
			continue;
		snprintf(path, sizeof path, "/sys/class/power_supply/%s/status", e->d_name);
		if (!readword(path, st, sizeof st))
			st[0] = '\0';
		snprintf(out, n, "%s %d%%",
		    !strcmp(st, "Charging") ? "Charging" :
		    !strcmp(st, "Full") ? "Full" : "Battery", cap);
		break;
	}
	closedir(d);
}

static void
wifi(char *out, size_t n)
{
	FILE *f = fopen("/proc/net/wireless", "r");
	char line[256], ifname[32];
	float link;
	int lines = 0;

	snprintf(out, n, "No Wi-Fi");
	if (!f)
		return;
	while (fgets(line, sizeof line, f)) {
		if (++lines <= 2)
			continue; /* headers */
		if (sscanf(line, " %31[^:]: %*s %f", ifname, &link) == 2) {
			int pct = (int)(link * 100 / 70);
			if (pct > 100)
				pct = 100;
			snprintf(out, n, "Wi-Fi %d%%", pct);
			break;
		}
	}
	fclose(f);
}

static void
updatestatus(void)
{
	char bat[64], net[64], clk[64];
	time_t t = time(NULL);

	battery(bat, sizeof bat);
	wifi(net, sizeof net);
	strftime(clk, sizeof clk, "%a %H:%M", localtime(&t));
	if (bat[0])
		snprintf(status, sizeof status, "%s    %s    %s", net, bat, clk);
	else
		snprintf(status, sizeof status, "%s    %s", net, clk);
}

/* ---------- bar ---------- */

static int
textwidth(const char *s)
{
	XGlyphInfo ext;
	XftTextExtentsUtf8(dpy, font, (const FcChar8 *)s, (int)strlen(s), &ext);
	return ext.xOff;
}

static void
drawtext(int x, const char *s, XftColor *col)
{
	int y = (bh - (font->ascent + font->descent)) / 2 + font->ascent;
	XftDrawStringUtf8(draw, col, font, x, y, (const FcChar8 *)s, (int)strlen(s));
}

static void
drawbar(void)
{
	char left[512], title[300];
	int pad = bh / 2, pos, total, y, lw, rw, sx, ex;
	Client *c = sel[curws];

	/* plain grey bar */
	XSetForeground(dpy, gc, pix_bar);
	XFillRectangle(dpy, barbuf, gc, 0, 0, sw, bh);

	cardpos(curws, &pos, &total);
	if (total)
		snprintf(left, sizeof left, "Stack %d   Card %d of %d", curws + 1, pos, total);
	else
		snprintf(left, sizeof left, "Stack %d   Empty", curws + 1);
	snprintf(title, sizeof title, "%s", c ? c->name : "");

	lw = textwidth(left);
	rw = textwidth(status);

	/* pinstripes between the left and right text, as on an OS 9 title bar */
	sx = pad + lw + pad;
	ex = sw - pad - rw - pad;
	if (ex > sx) {
		XSetForeground(dpy, gc, pix_stripe);
		for (y = 3; y < bh - 3; y += 2)
			XDrawLine(dpy, barbuf, gc, sx, y, ex, y);
	}

	drawtext(pad, left, &xcol_dim);
	drawtext(sw - pad - rw, status, &xcol_text);

	/* centred card title on a plain patch, cut to fit */
	if (title[0] && ex > sx) {
		int tw = textwidth(title), room = ex - sx - 2 * pad;
		size_t len = strlen(title);
		while (tw > room && len > 4) {
			title[--len] = '\0';
			memcpy(title + len - 3, "...", 3);
			tw = textwidth(title);
		}
		if (tw <= room) {
			int tx = sx + (ex - sx - tw) / 2;
			XSetForeground(dpy, gc, pix_bar);
			XFillRectangle(dpy, barbuf, gc, tx - pad / 2, 0, tw + pad, bh - 1);
			drawtext(tx, title, &xcol_text);
		}
	}

	XSetForeground(dpy, gc, pix_line);
	XDrawLine(dpy, barbuf, gc, 0, bh - 1, sw, bh - 1);
	XCopyArea(dpy, barbuf, bar, gc, 0, 0, sw, bh, 0, 0);
	XFlush(dpy);
}

/* ---------- power hook ---------- */

static void
runnaphook(void)
{
	char *argv[2 + 64];
	char bufs[64][16], vis[16];
	int n = 0;
	Client *c;

	if (!naphook || !naphook[0])
		return;
	snprintf(vis, sizeof vis, "%d", sel[curws] ? (int)sel[curws]->pid : 0);
	argv[n++] = (char *)naphook;
	argv[n++] = vis;
	for (c = clients; c && n < (int)LENGTH(argv) - 1; c = c->next) {
		if (c == sel[curws] || !c->pid || c->isfloat)
			continue;
		if (sel[curws] && c->pid == sel[curws]->pid)
			continue; /* same process as the visible card */
		snprintf(bufs[n - 2], sizeof bufs[0], "%d", (int)c->pid);
		argv[n] = bufs[n - 2];
		n++;
	}
	argv[n] = NULL;
	if (fork() == 0) {
		if (dpy)
			close(ConnectionNumber(dpy));
		setsid();
		signal(SIGCHLD, SIG_DFL);
		execvp(argv[0], argv);
		_exit(0); /* a missing hook is fine */
	}
}

/* ---------- layout ---------- */

static void
configure(Client *c)
{
	XConfigureEvent ce;
	memset(&ce, 0, sizeof ce);
	ce.type = ConfigureNotify;
	ce.display = dpy;
	ce.event = c->win;
	ce.window = c->win;
	ce.x = c->x;
	ce.y = c->y;
	ce.width = c->w;
	ce.height = c->h;
	ce.border_width = c->isfloat ? floatborder : 0;
	XSendEvent(dpy, c->win, False, StructureNotifyMask, (XEvent *)&ce);
}

static void
place(Client *c)
{
	if (c->isfull) {
		c->x = 0; c->y = 0; c->w = sw; c->h = sh;
	} else if (!c->isfloat) {
		c->x = 0; c->y = bh; c->w = sw; c->h = sh - bh;
	} else {
		if (c->w > sw) c->w = sw - 2 * floatborder;
		if (c->h > sh - bh) c->h = sh - bh - 2 * floatborder;
		c->x = (sw - c->w) / 2;
		c->y = bh + (sh - bh - c->h) / 2;
	}
	XSetWindowBorderWidth(dpy, c->win, c->isfloat && !c->isfull ? floatborder : 0);
	XMoveResizeWindow(dpy, c->win, c->x, c->y, c->w, c->h);
	configure(c);
}

static void
hide(Client *c)
{
	XWindowAttributes wa;
	if (XGetWindowAttributes(dpy, c->win, &wa) && wa.map_state == IsViewable) {
		c->ignoreunmap++;
		XUnmapWindow(dpy, c->win);
	}
	setwmstate(c, IconicState);
}

static void
show(Client *c)
{
	place(c);
	XMapWindow(dpy, c->win);
	setwmstate(c, NormalState);
}

static void
focus(Client *c)
{
	if (!c) {
		XSetInputFocus(dpy, root, RevertToPointerRoot, CurrentTime);
		XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
		return;
	}
	XSetInputFocus(dpy, c->win, RevertToPointerRoot, CurrentTime);
	XChangeProperty(dpy, root, netatom[NetActiveWindow], XA_WINDOW, 32,
	    PropModeReplace, (unsigned char *)&c->win, 1);
	sendevent(c, wmatom[WMTakeFocus]);
}

/* Show exactly one card on the current stack, plus its floating dialogs. */
static void
arrange(void)
{
	Client *c, *top = NULL;
	Client *card = sel[curws];

	if (card && (card->ws != curws || card->isfloat))
		card = sel[curws] = firstcard(curws);
	if (!card)
		card = sel[curws] = firstcard(curws);

	for (c = clients; c; c = c->next)
		if (c != card && !(c->isfloat && c->ws == curws))
			hide(c);
	if (card) {
		show(card);
		XRaiseWindow(dpy, card->win);
		top = card;
	}
	if (!card || !card->isfull)
		XRaiseWindow(dpy, bar);
	for (c = clients; c; c = c->next)
		if (c->isfloat && c->ws == curws) {
			show(c);
			XRaiseWindow(dpy, c->win);
			top = c;
		}
	focus(top);
	setcurrentdesktop();
	drawbar();
	runnaphook();
	XSync(dpy, False);
}

static void
gotocard(Client *c)
{
	if (!c)
		return;
	if (sel[curws] && sel[curws] != c) {
		lastcard = sel[curws];
		lastws = curws;
	}
	curws = c->ws;
	if (!c->isfloat)
		sel[curws] = c;
	arrange();
}

/* ---------- actions ---------- */

static void
spawn(const Arg *arg)
{
	char *const *cmd = (char *const *)arg->v;
	if (fork() == 0) {
		if (dpy)
			close(ConnectionNumber(dpy));
		setsid();
		signal(SIGCHLD, SIG_DFL);
		execvp(cmd[0], cmd);
		fprintf(stderr, "platinum-wm: cannot run %s\n", cmd[0]);
		_exit(1);
	}
}

static void
view(const Arg *arg)
{
	if (arg->i < 0 || arg->i >= nworkspaces || arg->i == curws)
		return;
	lastcard = sel[curws];
	lastws = curws;
	curws = arg->i;
	arrange();
}

static void
sendtows(const Arg *arg)
{
	Client *c = sel[curws];
	if (!c || arg->i < 0 || arg->i >= nworkspaces || arg->i == curws)
		return;
	sel[curws] = prevcard(c) != c ? prevcard(c) : NULL;
	c->ws = arg->i;
	sel[c->ws] = c;
	arrange();
}

static void
cardfirst(const Arg *arg)
{
	(void)arg;
	gotocard(firstcard(curws));
}

static void
cardlast(const Arg *arg)
{
	(void)arg;
	gotocard(lastcardon(curws));
}

static void
cardnext(const Arg *arg)
{
	(void)arg;
	if (sel[curws])
		gotocard(nextcard(sel[curws]));
}

static void
cardprev(const Arg *arg)
{
	(void)arg;
	if (sel[curws])
		gotocard(prevcard(sel[curws]));
}

static void
back(const Arg *arg)
{
	Client *c;
	(void)arg;
	for (c = clients; c; c = c->next)
		if (c == lastcard)
			break;
	if (c) {
		gotocard(c);
	} else if (lastws >= 0 && lastws != curws) {
		Arg a = { .i = lastws };
		view(&a);
	}
}

static void
home(const Arg *arg)
{
	Client *c;
	XClassHint ch = { NULL, NULL };
	Arg a = { .v = homecmd };

	(void)arg;
	for (c = clients; c; c = c->next) {
		int ishome = 0;
		if (XGetClassHint(dpy, c->win, &ch)) {
			ishome = ch.res_class && !strcmp(ch.res_class, "platinum-home");
			if (ch.res_class) XFree(ch.res_class);
			if (ch.res_name) XFree(ch.res_name);
		}
		if (ishome) {
			gotocard(c);
			return;
		}
	}
	if (curws != 0) {
		Arg w = { .i = 0 };
		view(&w);
	}
	spawn(&a);
}

static void
killclient(const Arg *arg)
{
	Client *c = sel[curws], *f;
	(void)arg;
	/* a floating dialog on top closes first */
	for (f = clients; f; f = f->next)
		if (f->isfloat && f->ws == curws)
			c = f;
	if (!c)
		return;
	if (!sendevent(c, wmatom[WMDelete])) {
		XGrabServer(dpy);
		XSetCloseDownMode(dpy, DestroyAll);
		XKillClient(dpy, c->win);
		XSync(dpy, False);
		XUngrabServer(dpy);
	}
}

static void
quit(const Arg *arg)
{
	(void)arg;
	running = 0;
}

/* ---------- client management ---------- */

static void
setfullscreen(Client *c, int full)
{
	if (full && !c->isfull) {
		XChangeProperty(dpy, c->win, netatom[NetWMState], XA_ATOM, 32,
		    PropModeReplace, (unsigned char *)&netatom[NetWMFullscreen], 1);
		c->isfull = 1;
	} else if (!full && c->isfull) {
		XChangeProperty(dpy, c->win, netatom[NetWMState], XA_ATOM, 32,
		    PropModeReplace, (unsigned char *)0, 0);
		c->isfull = 0;
	}
	arrange();
}

static void
manage(Window w, XWindowAttributes *wa)
{
	Client *c, *t = NULL, **tail;
	Window trans = None;
	Atom type, state;

	c = calloc(1, sizeof *c);
	if (!c)
		die("platinum-wm: out of memory");
	c->win = w;
	c->ws = curws;
	c->x = wa->x; c->y = wa->y; c->w = wa->width; c->h = wa->height;
	c->pid = getpid_of(w);
	updatetitle(c);

	type = getatomprop(w, netatom[NetWMWindowType]);
	if (XGetTransientForHint(dpy, w, &trans) && (t = wintoclient(trans))) {
		c->isfloat = 1;
		c->ws = t->ws;
	}
	if (type == netatom[NetWMWindowTypeDialog] ||
	    type == netatom[NetWMWindowTypeUtility] ||
	    type == netatom[NetWMWindowTypeSplash])
		c->isfloat = 1;
	if (c->isfloat) {
		XSetWindowBorder(dpy, w, pix_border);
		if (c->w < 1) c->w = 300;
		if (c->h < 1) c->h = 200;
	}

	/* new cards go straight after the current one, like a new HyperCard card */
	if (!c->isfloat && sel[c->ws]) {
		c->next = sel[c->ws]->next;
		sel[c->ws]->next = c;
	} else {
		for (tail = &clients; *tail; tail = &(*tail)->next)
			;
		*tail = c;
	}

	XSelectInput(dpy, w, PropertyChangeMask | StructureNotifyMask);
	updateclientlist();

	state = getatomprop(w, netatom[NetWMState]);
	if (state == netatom[NetWMFullscreen])
		c->isfull = 1;

	if (!c->isfloat) {
		if (sel[c->ws] && c->ws == curws) {
			lastcard = sel[c->ws];
			lastws = curws;
		}
		sel[c->ws] = c;
	}
	curws = c->ws;
	arrange();
}

static void
unmanage(Client *c, int destroyed)
{
	Client **pc;
	int ws = c->ws;

	if (sel[ws] == c) {
		Client *n = prevcard(c);
		sel[ws] = (n && n != c) ? n : NULL;
	}
	if (lastcard == c)
		lastcard = NULL;
	for (pc = &clients; *pc && *pc != c; pc = &(*pc)->next)
		;
	if (*pc)
		*pc = c->next;
	if (!destroyed) {
		XGrabServer(dpy);
		setwmstate(c, WithdrawnState);
		XSync(dpy, False);
		XUngrabServer(dpy);
	}
	free(c);
	updateclientlist();
	arrange();
}

/* ---------- events ---------- */

static void
maprequest(XEvent *e)
{
	XWindowAttributes wa;
	XMapRequestEvent *ev = &e->xmaprequest;

	if (!XGetWindowAttributes(dpy, ev->window, &wa) || wa.override_redirect)
		return;
	if (!wintoclient(ev->window))
		manage(ev->window, &wa);
}

static void
configurerequest(XEvent *e)
{
	XConfigureRequestEvent *ev = &e->xconfigurerequest;
	Client *c = wintoclient(ev->window);
	XWindowChanges wc;

	if (c) {
		if (c->isfloat && !c->isfull) {
			if (ev->value_mask & CWWidth) c->w = ev->width;
			if (ev->value_mask & CWHeight) c->h = ev->height;
			if (c->ws == curws)
				place(c);
		} else {
			configure(c); /* cards stay fullscreen */
		}
	} else {
		wc.x = ev->x; wc.y = ev->y;
		wc.width = ev->width; wc.height = ev->height;
		wc.border_width = ev->border_width;
		wc.sibling = ev->above;
		wc.stack_mode = ev->detail;
		XConfigureWindow(dpy, ev->window, ev->value_mask, &wc);
	}
	XSync(dpy, False);
}

static void
destroynotify(XEvent *e)
{
	Client *c = wintoclient(e->xdestroywindow.window);
	if (c)
		unmanage(c, 1);
}

static void
unmapnotify(XEvent *e)
{
	Client *c = wintoclient(e->xunmap.window);
	/* each unmap is reported twice: once to the root, once to the window
	 * itself (we select StructureNotify on clients). Count only the root's. */
	if (!c || (e->xunmap.event != root && !e->xunmap.send_event))
		return;
	if (c->ignoreunmap > 0) {
		c->ignoreunmap--;
		return;
	}
	unmanage(c, 0);
}

static void
propertynotify(XEvent *e)
{
	XPropertyEvent *ev = &e->xproperty;
	Client *c;

	if (ev->state == PropertyDelete)
		return;
	if (!(c = wintoclient(ev->window)))
		return;
	if (ev->atom == XA_WM_NAME || ev->atom == netatom[NetWMName]) {
		updatetitle(c);
		if (c == sel[curws])
			drawbar();
	} else if (ev->atom == netatom[NetWMPid]) {
		c->pid = getpid_of(c->win);
	}
}

static long
nowms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

static void
xdndreply(Window to, Atom type, long l1)
{
	XEvent ev;
	memset(&ev, 0, sizeof ev);
	ev.xclient.type = ClientMessage;
	ev.xclient.window = to;
	ev.xclient.message_type = type;
	ev.xclient.format = 32;
	ev.xclient.data.l[0] = bar;
	ev.xclient.data.l[1] = l1;
	XSendEvent(dpy, to, False, NoEventMask, &ev);
}

/* a drag over the menu bar: never accepted here, but while it stays, the
 * cards on this stack come up one after another (springtick) */
static void
barxdnd(XClientMessageEvent *cme)
{
	Window src = (Window)cme->data.l[0];
	if (cme->message_type == xdndposition) {
		if (springsrc != src) {
			springsrc = src;
			springsince = nowms();
			springlast = 0;
		}
		/* not accepted; and keep the positions coming */
		xdndreply(src, xdndstatus, 2);
	} else if (cme->message_type == xdndleave) {
		springsrc = 0;
	} else if (cme->message_type == xdnddrop) {
		springsrc = 0;
		xdndreply(src, xdndfinished, 0);
	}
}

static void
springtick(void)
{
	long t = nowms();
	Client *c = sel[curws], *n;
	/* the first card after 0.7s on the bar, then one every 1.5s: time to
	 * move down onto the card you want */
	if (!springsrc || t - springsince < 700 || (springlast && t - springlast < 1500))
		return;
	n = c ? nextcard(c) : firstcard(curws);
	if (n && n != c) {
		gotocard(n);
		drawbar();
	}
	springlast = t;
}

static void
clientmessage(XEvent *e)
{
	XClientMessageEvent *cme = &e->xclient;
	Client *c = wintoclient(cme->window);

	if (cme->window == bar) {
		barxdnd(cme);
		return;
	}
	if (!c)
		return;
	if (cme->message_type == netatom[NetWMState]) {
		if ((Atom)cme->data.l[1] == netatom[NetWMFullscreen] ||
		    (Atom)cme->data.l[2] == netatom[NetWMFullscreen])
			setfullscreen(c, cme->data.l[0] == 1 ||
			    (cme->data.l[0] == 2 && !c->isfull));
	} else if (cme->message_type == netatom[NetActiveWindow]) {
		if (c != sel[curws])
			gotocard(c);
	}
}

static void
keypress(XEvent *e)
{
	unsigned int i;
	KeySym keysym = XkbKeycodeToKeysym(dpy, (KeyCode)e->xkey.keycode, 0, 0);
	unsigned int state = CLEANMASK(e->xkey.state & ~numlockmask);

	for (i = 0; i < LENGTH(keys); i++)
		if (keysym == keys[i].keysym && CLEANMASK(keys[i].mod) == state
		    && keys[i].func)
			keys[i].func(&keys[i].arg);
}

static void
expose(XEvent *e)
{
	if (e->xexpose.window == bar && e->xexpose.count == 0)
		drawbar();
}

static void
handle(XEvent *e)
{
	switch (e->type) {
	case MapRequest:       maprequest(e); break;
	case ConfigureRequest: configurerequest(e); break;
	case DestroyNotify:    destroynotify(e); break;
	case UnmapNotify:      unmapnotify(e); break;
	case PropertyNotify:   propertynotify(e); break;
	case ClientMessage:    clientmessage(e); break;
	case KeyPress:         keypress(e); break;
	case Expose:           expose(e); break;
	default: break;
	}
}

/* ---------- setup ---------- */

static int
xerror(Display *d, XErrorEvent *ee)
{
	/* windows vanish all the time; ignore the usual races */
	if (ee->error_code == BadWindow
	    || (ee->request_code == X_SetInputFocus && ee->error_code == BadMatch)
	    || (ee->request_code == X_ConfigureWindow && ee->error_code == BadMatch)
	    || (ee->request_code == X_GrabKey && ee->error_code == BadAccess))
		return 0;
	fprintf(stderr, "platinum-wm: X error: request %d, error %d\n",
	    ee->request_code, ee->error_code);
	return xerrorxlib(d, ee);
}

static int
xerrorstart(Display *d, XErrorEvent *ee)
{
	(void)d; (void)ee;
	die("platinum-wm: another window manager is already running");
	return -1;
}

static void
updatenumlockmask(void)
{
	unsigned int i, j;
	XModifierKeymap *modmap = XGetModifierMapping(dpy);

	numlockmask = 0;
	for (i = 0; i < 8; i++)
		for (j = 0; j < (unsigned int)modmap->max_keypermod; j++)
			if (modmap->modifiermap[i * modmap->max_keypermod + j]
			    == XKeysymToKeycode(dpy, XK_Num_Lock))
				numlockmask = (1 << i);
	XFreeModifiermap(modmap);
}

static void
grabkeys(void)
{
	unsigned int i, j;
	unsigned int mods[] = { 0, LockMask, 0, LockMask };
	KeyCode code;

	updatenumlockmask();
	mods[2] = numlockmask;
	mods[3] = numlockmask | LockMask;
	XUngrabKey(dpy, AnyKey, AnyModifier, root);
	for (i = 0; i < LENGTH(keys); i++)
		if ((code = XKeysymToKeycode(dpy, keys[i].keysym)))
			for (j = 0; j < LENGTH(mods); j++)
				XGrabKey(dpy, code, keys[i].mod | mods[j], root,
				    True, GrabModeAsync, GrabModeAsync);
}

static void
setup(void)
{
	XSetWindowAttributes wa;
	long ndesk = nworkspaces;
	Atom utf8;

	signal(SIGCHLD, SIG_IGN); /* children are reaped automatically */
	screen = DefaultScreen(dpy);
	sw = DisplayWidth(dpy, screen);
	sh = DisplayHeight(dpy, screen);
	root = RootWindow(dpy, screen);

	if (nworkspaces > MAXWS)
		die("platinum-wm: at most %d workspaces", MAXWS);

	/* fontconfig always returns some font, so check we got the one asked for */
	if (!(font = XftFontOpenName(dpy, screen, barfont))
	    && !(font = XftFontOpenName(dpy, screen, "sans:size=10")))
		die("platinum-wm: cannot load font %s", barfont);
	bh = font->ascent + font->descent + (font->ascent + font->descent) / 2;

	pix_bar = getpixel(col_bar);
	pix_stripe = getpixel(col_stripe);
	pix_line = getpixel(col_line);
	pix_border = getpixel(col_border);
	getxftcolor(col_text, &xcol_text);
	getxftcolor(col_dim, &xcol_dim);

	wmatom[WMProtocols] = XInternAtom(dpy, "WM_PROTOCOLS", False);
	wmatom[WMDelete] = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	wmatom[WMState] = XInternAtom(dpy, "WM_STATE", False);
	wmatom[WMTakeFocus] = XInternAtom(dpy, "WM_TAKE_FOCUS", False);
	netatom[NetSupported] = XInternAtom(dpy, "_NET_SUPPORTED", False);
	netatom[NetWMName] = XInternAtom(dpy, "_NET_WM_NAME", False);
	netatom[NetWMState] = XInternAtom(dpy, "_NET_WM_STATE", False);
	netatom[NetWMCheck] = XInternAtom(dpy, "_NET_SUPPORTING_WM_CHECK", False);
	netatom[NetWMFullscreen] = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
	netatom[NetActiveWindow] = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
	netatom[NetWMWindowType] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
	netatom[NetWMWindowTypeDialog] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DIALOG", False);
	netatom[NetWMWindowTypeUtility] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_UTILITY", False);
	netatom[NetWMWindowTypeSplash] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_SPLASH", False);
	netatom[NetClientList] = XInternAtom(dpy, "_NET_CLIENT_LIST", False);
	netatom[NetCurrentDesktop] = XInternAtom(dpy, "_NET_CURRENT_DESKTOP", False);
	netatom[NetNumberOfDesktops] = XInternAtom(dpy, "_NET_NUMBER_OF_DESKTOPS", False);
	netatom[NetWMPid] = XInternAtom(dpy, "_NET_WM_PID", False);
	utf8 = XInternAtom(dpy, "UTF8_STRING", False);

	/* bar */
	wa.override_redirect = True;
	wa.background_pixel = pix_bar;
	wa.event_mask = ExposureMask;
	bar = XCreateWindow(dpy, root, 0, 0, sw, bh, 0, DefaultDepth(dpy, screen),
	    CopyFromParent, DefaultVisual(dpy, screen),
	    CWOverrideRedirect | CWBackPixel | CWEventMask, &wa);
	barbuf = XCreatePixmap(dpy, root, sw, bh, DefaultDepth(dpy, screen));
	gc = XCreateGC(dpy, root, 0, NULL);
	draw = XftDrawCreate(dpy, barbuf, DefaultVisual(dpy, screen),
	    DefaultColormap(dpy, screen));
	XMapRaised(dpy, bar);
	xdndaware = XInternAtom(dpy, "XdndAware", False);
	xdndenter = XInternAtom(dpy, "XdndEnter", False);
	xdndposition = XInternAtom(dpy, "XdndPosition", False);
	xdndstatus = XInternAtom(dpy, "XdndStatus", False);
	xdndleave = XInternAtom(dpy, "XdndLeave", False);
	xdnddrop = XInternAtom(dpy, "XdndDrop", False);
	xdndfinished = XInternAtom(dpy, "XdndFinished", False);
	{
		long v = 5;
		XChangeProperty(dpy, bar, xdndaware, XA_ATOM, 32, PropModeReplace,
		    (unsigned char *)&v, 1);
	}

	/* EWMH */
	wmcheck = XCreateSimpleWindow(dpy, root, 0, 0, 1, 1, 0, 0, 0);
	XChangeProperty(dpy, wmcheck, netatom[NetWMCheck], XA_WINDOW, 32,
	    PropModeReplace, (unsigned char *)&wmcheck, 1);
	XChangeProperty(dpy, wmcheck, netatom[NetWMName], utf8, 8,
	    PropModeReplace, (unsigned char *)"platinum-wm", 11);
	XChangeProperty(dpy, root, netatom[NetWMCheck], XA_WINDOW, 32,
	    PropModeReplace, (unsigned char *)&wmcheck, 1);
	XChangeProperty(dpy, root, netatom[NetSupported], XA_ATOM, 32,
	    PropModeReplace, (unsigned char *)netatom, NetLast);
	XChangeProperty(dpy, root, netatom[NetNumberOfDesktops], XA_CARDINAL, 32,
	    PropModeReplace, (unsigned char *)&ndesk, 1);
	XDeleteProperty(dpy, root, netatom[NetClientList]);
	setcurrentdesktop();

	wa.event_mask = SubstructureRedirectMask | SubstructureNotifyMask
	    | StructureNotifyMask | PropertyChangeMask;
	XChangeWindowAttributes(dpy, root, CWEventMask, &wa);
	grabkeys();
	updatestatus();
	drawbar();
}

/* adopt windows that were open before the WM started */
static void
scan(void)
{
	unsigned int i, n;
	Window d1, d2, *wins = NULL;
	XWindowAttributes wa;

	if (!XQueryTree(dpy, root, &d1, &d2, &wins, &n))
		return;
	for (i = 0; i < n; i++) {
		if (wins[i] == bar || wins[i] == wmcheck)
			continue;
		if (!XGetWindowAttributes(dpy, wins[i], &wa) || wa.override_redirect)
			continue;
		if (wa.map_state == IsViewable)
			manage(wins[i], &wa);
	}
	if (wins)
		XFree(wins);
}

static void
run(void)
{
	XEvent ev;
	int fd = ConnectionNumber(dpy);
	time_t last = time(NULL);

	while (running) {
		fd_set fds;
		struct timeval tv = { 1, 0 };

		while (running && XPending(dpy)) {
			XNextEvent(dpy, &ev);
			handle(&ev);
		}
		if (!running)
			break;
		FD_ZERO(&fds);
		FD_SET(fd, &fds);
		/* wake at most once a second, refresh the status every few;
		 * ten times a second while a drag waits on the menu bar */
		tv.tv_sec = statusevery;
		if (springsrc) {
			tv.tv_sec = 0;
			tv.tv_usec = 100000;
		}
		if (select(fd + 1, &fds, NULL, NULL, &tv) == -1 && errno != EINTR)
			die("platinum-wm: select failed");
		springtick();
		if (time(NULL) - last >= statusevery) {
			last = time(NULL);
			updatestatus();
			drawbar();
		}
	}
}

static void
cleanup(void)
{
	Client *c;
	for (c = clients; c; c = c->next)
		XMapWindow(dpy, c->win); /* leave nothing hidden behind */
	XUngrabKey(dpy, AnyKey, AnyModifier, root);
	XftDrawDestroy(draw);
	XftFontClose(dpy, font);
	XFreePixmap(dpy, barbuf);
	XFreeGC(dpy, gc);
	XDestroyWindow(dpy, bar);
	XDestroyWindow(dpy, wmcheck);
	XSetInputFocus(dpy, PointerRoot, RevertToPointerRoot, CurrentTime);
	XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
	XSync(dpy, False);
}

int
main(int argc, char *argv[])
{
	if (argc == 2 && !strcmp(argv[1], "-v")) {
		puts("platinum-wm 0.1");
		return 0;
	}
	if (argc != 1)
		die("usage: platinum-wm [-v]");
	if (!(dpy = XOpenDisplay(NULL)))
		die("platinum-wm: cannot open display");

	xerrorxlib = XSetErrorHandler(xerrorstart);
	XSelectInput(dpy, DefaultRootWindow(dpy), SubstructureRedirectMask);
	XSync(dpy, False);
	XSetErrorHandler(xerror);
	XSync(dpy, False);

	setup();
	scan();
	run();
	cleanup();
	XCloseDisplay(dpy);
	return 0;
}
