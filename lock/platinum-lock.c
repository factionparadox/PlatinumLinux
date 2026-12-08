/*
 * platinum-lock - the Platinum Linux lock screen.
 *
 * In the spirit of slock: grab the keyboard and pointer, cover the screen,
 * wait for the right password. Unlike slock it authenticates through PAM,
 * so the fingerprint reader works too (pam_fprintd), and it's drawn as a
 * Mac OS 9 Platinum dialog.
 *
 * Password and fingerprint run side by side: a child process keeps asking
 * PAM for a fingerprint while you can type your password at any time.
 *
 * See LICENSE for copyright and licence details.
 */
#include <X11/Xft/Xft.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <ctype.h>
#include <errno.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "config.h"

enum { FP_UNKNOWN, FP_WAITING, FP_UNAVAILABLE };

static Display *dpy;
static int screen, sw, sh;
static Window root, win;
static Pixmap buf;
static GC gc;
static XftDraw *draw;
static XftFont *ftitle, *fbody;
static XftColor xc_text, xc_dim, xc_error;
static unsigned long px_bg, px_stripe, px_face, px_light, px_shadow, px_black, px_field;
static char passwd[256];
static size_t plen;
static char user[64], name[128];
static char status[128];
static int fpstate = FP_UNKNOWN;
static pid_t fpchild = -1;

static void
die(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fputs("platinum-lock: ", stderr);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

static unsigned long
pixel(const char *hex)
{
	XColor c;
	Colormap cm = DefaultColormap(dpy, screen);
	if (!XParseColor(dpy, cm, hex, &c) || !XAllocColor(dpy, cm, &c))
		die("can't allocate colour %s", hex);
	return c.pixel;
}

static void
xftcolor(const char *hex, XftColor *c)
{
	if (!XftColorAllocName(dpy, DefaultVisual(dpy, screen),
	    DefaultColormap(dpy, screen), hex, c))
		die("can't allocate colour %s", hex);
}

static int
textw(XftFont *f, const char *s)
{
	XGlyphInfo g;
	XftTextExtentsUtf8(dpy, f, (const FcChar8 *)s, (int)strlen(s), &g);
	return g.xOff;
}

static void
text(XftFont *f, XftColor *c, int x, int y, const char *s)
{
	XftDrawStringUtf8(draw, c, f, x, y + f->ascent, (const FcChar8 *)s, (int)strlen(s));
}

static void
rect(unsigned long px, int x, int y, int w, int h)
{
	XSetForeground(dpy, gc, px);
	XFillRectangle(dpy, buf, gc, x, y, (unsigned)w, (unsigned)h);
}

/* Platinum bevel: light top-left, shadow bottom-right (raised), or reversed */
static void
bevel(int x, int y, int w, int h, int raised)
{
	XSetForeground(dpy, gc, raised ? px_light : px_shadow);
	XDrawLine(dpy, buf, gc, x, y, x + w - 1, y);
	XDrawLine(dpy, buf, gc, x, y, x, y + h - 1);
	XSetForeground(dpy, gc, raised ? px_shadow : px_light);
	XDrawLine(dpy, buf, gc, x + w - 1, y, x + w - 1, y + h - 1);
	XDrawLine(dpy, buf, gc, x, y + h - 1, x + w - 1, y + h - 1);
}

static void
drawlock(void)
{
	int em = fbody->ascent + fbody->descent;
	int pad = em;
	int tb = ftitle->ascent + ftitle->descent + em / 2;      /* title bar */
	const char *hint = fpstate == FP_UNAVAILABLE
	    ? "Type your password to unlock."
	    : "Touch the fingerprint reader or type your password.";
	char welcome[192], dots[sizeof passwd * 3 + 1];
	int w, h, x, y, fx, fy, fw, fh, i, tw;
	size_t n = 0, k;

	snprintf(welcome, sizeof welcome, "Welcome back, %s.", name);
	w = textw(fbody, hint) + 4 * pad;
	if (w < 26 * em) w = 26 * em;
	if (w > sw - 2 * em) w = sw - 2 * em;
	fh = em + em / 2;
	h = tb + pad + em + pad / 2 + fh + pad / 2 + em + em + pad;
	x = (sw - w) / 2;
	y = (sh - h) / 3;

	/* desktop: Platinum grey with faint pinstripes */
	rect(px_bg, 0, 0, sw, sh);
	XSetForeground(dpy, gc, px_stripe);
	for (i = 0; i < sh; i += 4)
		XDrawLine(dpy, buf, gc, 0, i, sw, i);

	/* drop shadow, window frame */
	rect(px_shadow, x + 3, y + 3, w, h);
	rect(px_face, x, y, w, h);
	XSetForeground(dpy, gc, px_black);
	XDrawRectangle(dpy, buf, gc, x - 1, y - 1, (unsigned)w + 1, (unsigned)h + 1);
	bevel(x, y, w, h, 1);

	/* title bar with pinstripes and a centred title */
	XSetForeground(dpy, gc, px_shadow);
	for (i = y + 4; i < y + tb - 3; i += 2)
		XDrawLine(dpy, buf, gc, x + 6, i, x + w - 7, i);
	tw = textw(ftitle, locktitle);
	rect(px_face, x + (w - tw) / 2 - em / 2, y + 2, tw + em, tb - 4);
	text(ftitle, &xc_text, x + (w - tw) / 2, y + (tb - (ftitle->ascent + ftitle->descent)) / 2, locktitle);
	XSetForeground(dpy, gc, px_shadow);
	XDrawLine(dpy, buf, gc, x + 1, y + tb, x + w - 2, y + tb);

	/* message */
	y += tb + pad;
	text(fbody, &xc_text, x + pad, y, welcome);
	y += em + pad / 2;

	/* password field: white, sunken, bullets */
	fx = x + pad; fy = y; fw = w - 2 * pad;
	rect(px_field, fx, fy, fw, fh);
	bevel(fx - 1, fy - 1, fw + 2, fh + 2, 0);
	XSetForeground(dpy, gc, px_black);
	XDrawRectangle(dpy, buf, gc, fx, fy, (unsigned)fw - 1, (unsigned)fh - 1);
	for (k = 0; k < plen && n + 3 < sizeof dots; k++) {
		if ((passwd[k] & 0xc0) == 0x80) continue;
		memcpy(dots + n, "\xe2\x80\xa2", 3);
		n += 3;
	}
	dots[n] = '\0';
	text(fbody, &xc_text, fx + em / 2, fy + (fh - em) / 2, dots);
	/* caret */
	XSetForeground(dpy, gc, px_black);
	XFillRectangle(dpy, buf, gc, fx + em / 2 + textw(fbody, dots) + 1,
	    fy + (fh - em) / 2, 2, (unsigned)em);
	y += fh + pad / 2;

	/* hint, or the last error */
	if (status[0])
		text(fbody, &xc_error, x + pad, y, status);
	else
		text(fbody, &xc_dim, x + pad, y, hint);

	XCopyArea(dpy, buf, win, gc, 0, 0, (unsigned)sw, (unsigned)sh, 0, 0);
	XFlush(dpy);
}

/* ---------- PAM ---------- */

struct convdata { const char *password; };

static int
conv(int num, const struct pam_message **msg, struct pam_response **resp, void *data)
{
	struct convdata *cd = data;
	struct pam_response *r;
	int i;

	if (num <= 0 || !(r = calloc((size_t)num, sizeof *r)))
		return PAM_CONV_ERR;
	for (i = 0; i < num; i++) {
		switch (msg[i]->msg_style) {
		case PAM_PROMPT_ECHO_OFF:
		case PAM_PROMPT_ECHO_ON:
			if (!cd || !cd->password) { free(r); return PAM_CONV_ERR; }
			r[i].resp = strdup(cd->password);
			break;
		default: /* info and error text: the dialog says enough */
			break;
		}
	}
	*resp = r;
	return PAM_SUCCESS;
}

static int
pamauth(const char *service, const char *password)
{
	struct convdata cd = { password };
	struct pam_conv pc = { conv, &cd };
	pam_handle_t *ph = NULL;
	int r;

	if ((r = pam_start(service, user, &pc, &ph)) != PAM_SUCCESS)
		return r;
	r = pam_authenticate(ph, 0);
	pam_end(ph, r);
	return r;
}

/* Child: keep asking for a fingerprint. Exit 0 on a match, 3 if there's no reader. */
static void
fingerprintloop(void)
{
	int r, fails = 0;
	for (;;) {
		r = pamauth(fpservice, NULL);
		if (r == PAM_SUCCESS)
			_exit(0);
		if (r == PAM_AUTHINFO_UNAVAIL || r == PAM_SERVICE_ERR || r == PAM_ABORT
		    || r == PAM_SYSTEM_ERR || ++fails > 200)
			_exit(3);
		sleep(1);
	}
}

static void
startfingerprint(void)
{
	if ((fpchild = fork()) == 0) {
		close(ConnectionNumber(dpy));
		fingerprintloop();
	}
	fpstate = fpchild > 0 ? FP_WAITING : FP_UNAVAILABLE;
}

/* ---------- setup ---------- */

static void
grab(void)
{
	int i;
	Cursor invisible;
	Pixmap pm;
	XColor black = { 0 };
	char empty = 0;

	pm = XCreateBitmapFromData(dpy, win, &empty, 1, 1);
	invisible = XCreatePixmapCursor(dpy, pm, pm, &black, &black, 0, 0);
	XFreePixmap(dpy, pm);

	/* another program may hold a grab briefly (a menu, a key repeat) */
	for (i = 0; i < 100; i++) {
		if (XGrabPointer(dpy, root, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
		    GrabModeAsync, GrabModeAsync, None, invisible, CurrentTime) == GrabSuccess)
			break;
		usleep(50000);
	}
	for (i = 0; i < 100; i++) {
		if (XGrabKeyboard(dpy, root, True, GrabModeAsync, GrabModeAsync, CurrentTime) == GrabSuccess)
			return;
		usleep(50000);
	}
	die("couldn't grab the keyboard; not locking");
}

static void
whoami(void)
{
	struct passwd *pw = getpwuid(getuid());
	char *comma;

	if (!pw)
		die("can't look up the current user");
	snprintf(user, sizeof user, "%s", pw->pw_name);
	/* first name from the GECOS field, else the login name */
	snprintf(name, sizeof name, "%s", pw->pw_gecos && pw->pw_gecos[0] ? pw->pw_gecos : pw->pw_name);
	if ((comma = strpbrk(name, ", ")))
		*comma = '\0';
	if (name[0] >= 'a' && name[0] <= 'z')
		name[0] = (char)(name[0] - 'a' + 'A');
}

static void
setup(void)
{
	XSetWindowAttributes wa;

	screen = DefaultScreen(dpy);
	root = RootWindow(dpy, screen);
	sw = DisplayWidth(dpy, screen);
	sh = DisplayHeight(dpy, screen);

	if (!(ftitle = XftFontOpenName(dpy, screen, titlefont))
	    || !(fbody = XftFontOpenName(dpy, screen, bodyfont)))
		die("can't load fonts");

	px_bg = pixel(col_desktop);
	px_stripe = pixel(col_stripe);
	px_face = pixel(col_face);
	px_light = pixel(col_light);
	px_shadow = pixel(col_shadow);
	px_black = pixel("#000000");
	px_field = pixel(col_field);
	xftcolor(col_text, &xc_text);
	xftcolor(col_dim, &xc_dim);
	xftcolor(col_error, &xc_error);

	wa.override_redirect = True;
	wa.background_pixel = px_bg;
	wa.event_mask = ExposureMask | KeyPressMask | VisibilityChangeMask;
	win = XCreateWindow(dpy, root, 0, 0, (unsigned)sw, (unsigned)sh, 0,
	    DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
	    CWOverrideRedirect | CWBackPixel | CWEventMask, &wa);
	XStoreName(dpy, win, "platinum-lock");
	buf = XCreatePixmap(dpy, win, (unsigned)sw, (unsigned)sh, (unsigned)DefaultDepth(dpy, screen));
	gc = XCreateGC(dpy, win, 0, NULL);
	draw = XftDrawCreate(dpy, buf, DefaultVisual(dpy, screen), DefaultColormap(dpy, screen));
	XMapRaised(dpy, win);
	grab();
	drawlock();
}

static void
unlock(void)
{
	if (fpchild > 0) {
		kill(fpchild, SIGTERM);
		waitpid(fpchild, NULL, 0);
	}
	explicit_bzero(passwd, sizeof passwd);
	XUngrabKeyboard(dpy, CurrentTime);
	XUngrabPointer(dpy, CurrentTime);
	XDestroyWindow(dpy, win);
	XCloseDisplay(dpy);
	exit(0);
}

static void
keypress(XKeyEvent *ev)
{
	char in[32];
	KeySym ks;
	int n = XLookupString(ev, in, sizeof in, &ks, NULL);

	switch (ks) {
	case XK_Return:
	case XK_KP_Enter:
		if (!plen)
			break;
		passwd[plen] = '\0';
		status[0] = '\0';
		snprintf(status, sizeof status, "Checking...");
		drawlock();
		if (pamauth(passservice, passwd) == PAM_SUCCESS)
			unlock();
		explicit_bzero(passwd, sizeof passwd);
		plen = 0;
		snprintf(status, sizeof status, "That password didn't work. Try again.");
		XBell(dpy, 0);
		break;
	case XK_Escape:
		explicit_bzero(passwd, sizeof passwd);
		plen = 0;
		status[0] = '\0';
		break;
	case XK_BackSpace:
		/* remove one whole UTF-8 character */
		while (plen && (passwd[--plen] & 0xc0) == 0x80)
			;
		passwd[plen] = '\0';
		break;
	default:
		if (n > 0 && !iscntrl((unsigned char)in[0]) && plen + (size_t)n < sizeof passwd - 1) {
			memcpy(passwd + plen, in, (size_t)n);
			plen += (size_t)n;
			status[0] = '\0';
		}
	}
	drawlock();
}

static void
run(void)
{
	XEvent ev;
	int fd = ConnectionNumber(dpy), st;

	for (;;) {
		fd_set fds;
		struct timeval tv = { 0, 250000 };

		while (XPending(dpy)) {
			XNextEvent(dpy, &ev);
			if (ev.type == KeyPress)
				keypress(&ev.xkey);
			else if (ev.type == Expose && ev.xexpose.count == 0)
				drawlock();
			else if (ev.type == VisibilityNotify && ev.xvisibility.state != VisibilityUnobscured)
				XRaiseWindow(dpy, win); /* stay on top of anything that pops up */
		}
		/* did the fingerprint child finish? */
		if (fpchild > 0 && waitpid(fpchild, &st, WNOHANG) == fpchild) {
			fpchild = -1;
			if (WIFEXITED(st) && WEXITSTATUS(st) == 0)
				unlock();
			fpstate = FP_UNAVAILABLE;
			drawlock();
		}
		FD_ZERO(&fds);
		FD_SET(fd, &fds);
		if (select(fd + 1, &fds, NULL, NULL, &tv) == -1 && errno != EINTR)
			die("select failed");
	}
}

/* the live USB: its user has no password, so a lock could never open */
static int
live(void)
{
	FILE *f = fopen("/etc/platinum.conf", "r");
	char line[256];
	int yes = 0;
	if (!f)
		return 0;
	while (fgets(line, sizeof line, f))
		if (!strncmp(line, "PLATINUM_LIVE=", 14))
			yes = !strncmp(line + 14, "\"yes\"", 5) || !strncmp(line + 14, "yes", 3);
	fclose(f);
	return yes;
}

int
main(int argc, char *argv[])
{
	if (argc == 2 && !strcmp(argv[1], "-v")) {
		puts("platinum-lock 1.0");
		return 0;
	}
	if (live())
		return 0;
	whoami();
	if (!(dpy = XOpenDisplay(NULL)))
		die("can't open the display");
	setup();
	if (usefingerprint)
		startfingerprint();
	else
		fpstate = FP_UNAVAILABLE;
	drawlock();
	run();
	return 0;
}
