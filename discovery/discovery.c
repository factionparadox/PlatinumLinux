/*
 * Discovery - Platinum Linux's file manager, after the Mac OS 9 Finder.
 *
 * Discovery is one card: a desktop with its disks and the Trash, and
 * spatial folder windows drawn inside it. Each folder opens in its own
 * window, and remembers where that window was, how big, and whether it
 * showed icons or a list. Files open with platinum-open; dragging moves
 * them (copies them to another disk, or when Alt is held); the Trash is
 * the freedesktop.org one every Linux program shares.
 *
 * One C file, Xlib, Xft and XRender, settings in config.h, in the style
 * of platinum-wm. See LICENSE for copyright and licence details.
 */
#define _GNU_SOURCE
#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrender.h>
#include <X11/keysym.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <locale.h>
#include <png.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "config.h"

#define LEN(a) (sizeof(a) / sizeof((a)[0]))
#define P(n) ((int)(n) * S)
#define MAXDICONS 16

/* 1x measurements */
enum { TB = 19, HDR = 17, COLH = 17, SBW = 15, BOT = 15, CELLW = 84, CELLH = 66,
       ROWH = 18, ICON = 32, SMALL = 16, DICONW = 84 };

/* ------------------------------------------------------------ types */

typedef struct Icon Icon;
struct Icon {
	char key[96];
	int size;
	Picture pic, dim;
	int w, h;
	Icon *next;
};

typedef struct {
	char *name;
	char *real;       /* the full path */
	char *orig;       /* Trash: where it came from */
	char *info;       /* Trash: its .trashinfo file */
	mode_t mode;
	off_t size;
	time_t mtime;
	int isdir, islink, sel;
	const char *kind;
	Icon *icon, *small;
} Ent;

enum { W_FOLDER, W_TRASH, W_INFO, W_ALERT, W_PROGRESS };
enum { V_ICONS, V_LIST };
enum { S_NAME, S_DATE, S_SIZE, S_KIND };

typedef struct Win Win;
struct Win {
	int type;
	char path[PATH_MAX];
	char title[300];
	int x, y, w, h;
	int view, sort, collapsed, zoomed, zx, zy, zw, zh;
	Ent *e;
	int n, scroll, wd, rescan;
	/* Get Info */
	char lines[10][2][300];
	int nlines;
	Icon *bigicon;
	/* alerts */
	char msg[4][300];
	int nmsg, action, twobuttons;
	char ok[32];
	struct Job *job;  /* progress windows */
	Win *next;        /* front to back */
};

typedef struct Job Job;
struct Job {
	pid_t pid;
	int fd, move, stopped, rl;
	char rb[8192], cur[300], what[400], err[400];
	long long total, done;
	int items, doneitems;
	long start;
	Win *pw;
	Job *next;
};

typedef struct {
	char label[64];
	char path[PATH_MAX];
	Icon *icon;
	int x, y, sel, istrash;
} DIcon;

typedef struct Saved Saved;
struct Saved {
	char path[PATH_MAX];
	int x, y, w, h, view, sort, collapsed, open;
	Saved *next;
};

typedef struct { int x, y, w, h; } Rect;

/* everything a click can land on in a window */
typedef struct {
	Rect title, close, zoom, shade, header, colhdr, content, sb, up, down, track,
	     thumb, grow;
	int scrollable, maxscroll, total;
} Parts;

enum { A_NONE, A_EMPTYTRASH };
enum { M_OPEN = 1, M_INFO, M_RENAME, M_TRASH, M_NEWFOLDER, M_DUP, M_ICONS,
       M_LIST, M_EMPTY, M_PUTAWAY, M_ENCLOSING, M_HIDDEN, M_HOME, M_COPY, M_CUT,
       M_PASTE, M_DESKPIC };

enum { D_NONE, D_MOVE, D_RESIZE, D_THUMB, D_BAND, D_PENDING, D_ITEMS };

/* ------------------------------------------------------------ state */

static Display *dpy;
static int scr, S = 1;
static Window root, win;
static Visual *visual;
static Colormap cmap;
static Pixmap buf;
static Picture bufpic;
static GC gc;
static XftDraw *xd;
static XftFont *ftitle, *flabel;
static int W, H;
static XIM xim;
static XIC xic;
static Atom wmdelete, wmprotocols, ownatom, openatom, utf8, netactive, netname, netpid;

static Win *wins;              /* front to back */
static DIcon dicons[MAXDICONS];
static int ndicons, deskfocus, trashfull, showhidden;
static Icon *icons;
static Saved *saved;
static char home[PATH_MAX], hometrash[PATH_MAX], statefile[PATH_MAX];
static int inofd = -1, needdraw = 1, mapped;
static Time lasttime = CurrentTime;

/* the clipboard (Copy, Cut, Paste) and drag and drop between programs */
static Atom a_clipboard, a_targets, a_urilist, a_gnomefiles, a_textplain, a_prop, a_dndprop;
static Atom xdndaware, xdndenter, xdndposition, xdndstatus, xdndleave, xdnddrop,
            xdndfinished, xdndselection, xdndcopy, xdndmove, xdndtypelist;
static char **clip, **dragged;
static int nclip, clipcut, ndragged;
static char pastedest[PATH_MAX];
static int pastestage;
/* a drag coming in from another program */
static Window xsrc;
static int xhasuri, xaccept, xtotrash;
static Atom xaction, xtype;
static char xdest[PATH_MAX];
/* a drag going out to another program */
static int grabbed, originx, originy, dragoutside;
/* the desktop picture (platinum-desktop's), shared through _XROOTPMAP_ID */
static Atom a_rootpmap;
static Pixmap rootpm;
static int xerror;
static Window xcur;
static int xcuraccept;
static Atom xcuraction;
static volatile sig_atomic_t gotchld;

/* pointer */
static int drag, dx0, dy0, dlastx, dlasty, gx0, gy0, gw0, gh0, scroll0;
static Win *dwin;              /* the window being dragged in or from */
static long lastclick;
static int lastclickitem = -2;
static Win *lastclickwin;
static Rect band;

/* the drop target while dragging items */
static Win *twin;
static int tent = -1, tdicon = -1;

/* renaming */
static Win *rwin;
static int rent = -1, rall;
static char rbuf[NAME_MAX + 1];
static int rcur;

/* type to select */
static char tbuf[64];
static long tlast;

/* the right-click menu */
static struct {
	int open, x, y, w, h, n, hover;
	char label[16][48];
	int act[16];
} menu;

/* colours */
typedef struct { unsigned long pix; XftColor xft; } Col;
static Col c_desk, c_face, c_light, c_shadow, c_dark, c_black, c_stripe, c_dim,
           c_content, c_hilite, c_sorted, c_track, c_white, c_yellow, c_bar, c_barlight;

/* ------------------------------------------------------------ helpers */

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

static void *
ecalloc(size_t n, size_t s)
{
	void *p = calloc(n, s);
	if (!p)
		die("discovery: out of memory");
	return p;
}

static char *
xstrdup(const char *s)
{
	char *p = strdup(s ? s : "");
	if (!p)
		die("discovery: out of memory");
	return p;
}

static long
nowms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

static const char *
basename_of(const char *p)
{
	const char *s = strrchr(p, '/');
	return (s && s[1]) ? s + 1 : p;
}

static void
parent_of(const char *p, char *out)
{
	char *s;
	snprintf(out, PATH_MAX, "%s", p);
	s = strrchr(out, '/');
	if (!s || s == out)
		strcpy(out, "/");
	else
		*s = 0;
}

static void
joinpath(char *out, const char *dir, const char *name)
{
	if (!strcmp(dir, "/"))
		snprintf(out, PATH_MAX, "/%s", name);
	else
		snprintf(out, PATH_MAX, "%s/%s", dir, name);
}

static int
exists(const char *p)
{
	struct stat st;
	return lstat(p, &st) == 0;
}

static void
mkdirs(const char *p, mode_t m)
{
	char t[PATH_MAX], *s;
	snprintf(t, sizeof t, "%s", p);
	for (s = t + 1; *s; s++)
		if (*s == '/') {
			*s = 0;
			mkdir(t, m);
			*s = '/';
		}
	mkdir(t, m);
}

static void
human(off_t n, char *out, size_t sz)
{
	const char *u[] = { "bytes", "KB", "MB", "GB", "TB" };
	double d = n;
	int i = 0;
	if (n < 1024) {
		snprintf(out, sz, "%lld %s", (long long)n, n == 1 ? "byte" : "bytes");
		return;
	}
	while (d >= 1024 && i < 4) {
		d /= 1024;
		i++;
	}
	snprintf(out, sz, d < 10 ? "%.1f %s" : "%.0f %s", d, u[i]);
}

static void
when(time_t t, char *out, size_t sz)
{
	struct tm tm, now;
	time_t n = time(NULL);
	char hm[16];
	localtime_r(&t, &tm);
	localtime_r(&n, &now);
	strftime(hm, sizeof hm, "%H:%M", &tm);
	if (tm.tm_year == now.tm_year && tm.tm_yday == now.tm_yday)
		snprintf(out, sz, "Today, %s", hm);
	else if (n - t < 2 * 86400 && n > t &&
	         ((now.tm_yday - tm.tm_yday + 366) % 366) == 1)
		snprintf(out, sz, "Yesterday, %s", hm);
	else
		strftime(out, sz, "%a %-d %b %Y, %H:%M", &tm);
}

/* ------------------------------------------------------------ colours, fonts, drawing */

static Col
col(const char *hex)
{
	Col c;
	if (!XftColorAllocName(dpy, visual, cmap, hex, &c.xft))
		die("discovery: can't allocate colour %s", hex);
	c.pix = c.xft.pixel;
	return c;
}

static XftFont *
font(const char *spec)
{
	char name[256], *p;
	int px = 12;
	XftFont *f;
	/* scale the pixel size for HiDPI */
	snprintf(name, sizeof name, "%s", spec);
	if ((p = strstr(name, "pixelsize="))) {
		char rest[200] = "";
		char *q = strchr(p, ':');
		px = atoi(p + 10);
		if (q)
			snprintf(rest, sizeof rest, "%s", q);
		snprintf(p, sizeof name - (p - name), "pixelsize=%d%s", px * S, rest);
	}
	if (!(f = XftFontOpenName(dpy, scr, name)))
		die("discovery: can't open font %s", name);
	return f;
}

static void
setclip(int x, int y, int w, int h)
{
	XRectangle r = { x, y, w > 0 ? w : 0, h > 0 ? h : 0 };
	XSetClipRectangles(dpy, gc, 0, 0, &r, 1, Unsorted);
	XftDrawSetClipRectangles(xd, 0, 0, &r, 1);
	XRenderSetPictureClipRectangles(dpy, bufpic, 0, 0, &r, 1);
}

static void
noclip(void)
{
	XRectangle r = { 0, 0, W, H };
	XSetClipMask(dpy, gc, None);
	XftDrawSetClip(xd, NULL);
	XRenderSetPictureClipRectangles(dpy, bufpic, 0, 0, &r, 1);
}

static void
fill(int x, int y, int w, int h, Col c)
{
	if (w <= 0 || h <= 0)
		return;
	XSetForeground(dpy, gc, c.pix);
	XFillRectangle(dpy, buf, gc, x, y, w, h);
}

/* an outline S pixels thick: tl colours the top and left, br the rest */
static void
bevel(int x, int y, int w, int h, Col tl, Col br)
{
	fill(x, y, w, S, tl);
	fill(x, y, S, h, tl);
	fill(x, y + h - S, w, S, br);
	fill(x + w - S, y, S, h, br);
}

static void
frame(int x, int y, int w, int h, Col c)
{
	bevel(x, y, w, h, c, c);
}

static int
textw(XftFont *f, const char *s)
{
	XGlyphInfo g;
	XftTextExtentsUtf8(dpy, f, (const FcChar8 *)s, strlen(s), &g);
	return g.xOff;
}

/* draws s with its baseline at y, cut to maxw with an ellipsis */
static void
text(XftFont *f, int x, int y, const char *s, Col c, int maxw)
{
	char t[512];
	int n = strlen(s);
	if (maxw > 0 && textw(f, s) > maxw) {
		int ew = textw(f, "…");
		snprintf(t, sizeof t, "%s", s);
		n = strlen(t);
		while (n > 0) {
			n--;
			while (n > 0 && (t[n] & 0xc0) == 0x80)
				n--;
			t[n] = 0;
			if (textw(f, t) + ew <= maxw)
				break;
		}
		snprintf(t + n, sizeof t - n, "…");
		s = t;
		n = strlen(t);
	}
	XftDrawStringUtf8(xd, &c.xft, f, x, y, (const FcChar8 *)s, n);
}

static void
triangle(int cx, int cy, int up, Col c)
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
	XSetForeground(dpy, gc, c.pix);
	XFillPolygon(dpy, buf, gc, p, 3, Convex, CoordModeOrigin);
}

static void
dashed(int x, int y, int w, int h)
{
	XSetForeground(dpy, gc, c_black.pix);
	XSetLineAttributes(dpy, gc, S, LineOnOffDash, CapButt, JoinMiter);
	XDrawRectangle(dpy, buf, gc, x, y, w, h);
	XSetLineAttributes(dpy, gc, S, LineSolid, CapButt, JoinMiter);
}

/* ------------------------------------------------------------ icons */

static Picture
makepic(unsigned char *argb, int w, int h)
{
	XImage *img;
	Pixmap pm;
	GC g;
	Picture p;
	XRenderPictFormat *fmt = XRenderFindStandardFormat(dpy, PictStandardARGB32);
	char *data = malloc((size_t)w * h * 4);
	if (!data)
		return None;
	memcpy(data, argb, (size_t)w * h * 4);
	pm = XCreatePixmap(dpy, root, w, h, 32);
	img = XCreateImage(dpy, NULL, 32, ZPixmap, 0, data, w, h, 32, 0);
	g = XCreateGC(dpy, pm, 0, NULL);
	XPutImage(dpy, pm, g, img, 0, 0, 0, 0, w, h);
	XFreeGC(dpy, g);
	XDestroyImage(img);
	p = XRenderCreatePicture(dpy, pm, fmt, 0, NULL);
	XFreePixmap(dpy, pm);
	return p;
}

/* a PNG, scaled up S times by repeating pixels (so the pixel art stays
 * crisp), as a picture and a darkened copy for selected icons */
static int
loadpng(const char *path, Icon *ic)
{
	png_image im;
	unsigned char *px, *big;
	int x, y, w, h, i;

	memset(&im, 0, sizeof im);
	im.version = PNG_IMAGE_VERSION;
	if (!png_image_begin_read_from_file(&im, path))
		return 0;
	im.format = PNG_FORMAT_BGRA;
	px = malloc(PNG_IMAGE_SIZE(im));
	if (!px || !png_image_finish_read(&im, NULL, px, 0, NULL)) {
		free(px);
		png_image_free(&im);
		return 0;
	}
	w = im.width * S;
	h = im.height * S;
	big = malloc((size_t)w * h * 4);
	if (!big) {
		free(px);
		return 0;
	}
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			unsigned char *s = px + ((y / S) * im.width + x / S) * 4;
			unsigned char *d = big + (y * w + x) * 4;
			/* premultiplied, as XRender wants */
			d[0] = s[0] * s[3] / 255;
			d[1] = s[1] * s[3] / 255;
			d[2] = s[2] * s[3] / 255;
			d[3] = s[3];
		}
	ic->pic = makepic(big, w, h);
	for (i = 0; i < w * h; i++) {
		big[i * 4] = big[i * 4] * 55 / 100;
		big[i * 4 + 1] = big[i * 4 + 1] * 55 / 100;
		big[i * 4 + 2] = big[i * 4 + 2] * 55 / 100;
	}
	ic->dim = makepic(big, w, h);
	ic->w = w;
	ic->h = h;
	free(big);
	free(px);
	return ic->pic != None;
}

static Icon *
geticon(const char *name, int size)
{
	static const char *ctx[] = { "places", "mimes", "devices", "apps" };
	char path[PATH_MAX];
	Icon *ic;
	size_t i;

	for (ic = icons; ic; ic = ic->next)
		if (ic->size == size && !strcmp(ic->key, name))
			return ic->pic ? ic : NULL;
	ic = ecalloc(1, sizeof *ic);
	snprintf(ic->key, sizeof ic->key, "%s", name);
	ic->size = size;
	ic->next = icons;
	icons = ic;
	for (i = 0; i < LEN(ctx); i++) {
		snprintf(path, sizeof path, "%s/%s/%d/%s.png", icondir, ctx[i], size, name);
		if (loadpng(path, ic))
			return ic;
	}
	return NULL;
}

static Icon *
iconof(const char *name, int size)
{
	Icon *ic = geticon(name, size);
	if (!ic)
		ic = geticon("unknown", size);
	return ic;
}

static void
drawicon(Icon *ic, int x, int y, int dim)
{
	if (!ic)
		return;
	XRenderComposite(dpy, PictOpOver, dim ? ic->dim : ic->pic, None, bufpic,
	                 0, 0, 0, 0, x, y, ic->w, ic->h);
}

/* what a file is: its icon and the Kind column, from its name */
static const struct {
	const char *ext, *icon, *kind;
} kinds[] = {
	{ "txt", "text-plain", "Plain text" }, { "md", "text-x-generic", "Markdown text" },
	{ "log", "text-plain", "Log" }, { "conf", "text-plain", "Settings" },
	{ "cfg", "text-plain", "Settings" }, { "ini", "text-plain", "Settings" },
	{ "c", "text-x-csrc", "C source" }, { "h", "text-x-chdr", "C header" },
	{ "cc", "text-x-c++src", "C++ source" }, { "cpp", "text-x-c++src", "C++ source" },
	{ "py", "text-x-python", "Python script" }, { "sh", "application-x-shellscript", "Shell script" },
	{ "lua", "text-x-lua", "Lua script" }, { "pl", "text-x-perl", "Perl script" },
	{ "rb", "text-x-ruby", "Ruby script" }, { "js", "text-x-javascript", "JavaScript" },
	{ "java", "text-x-java", "Java source" }, { "sql", "text-x-sql", "SQL" },
	{ "html", "text-html", "Web page" }, { "htm", "text-html", "Web page" },
	{ "css", "text-css", "Style sheet" }, { "xml", "text-xml", "XML document" },
	{ "json", "text-x-generic", "JSON" }, { "csv", "x-office-spreadsheet", "CSV table" },
	{ "png", "image-png", "PNG picture" }, { "jpg", "image-jpeg", "JPEG picture" },
	{ "jpeg", "image-jpeg", "JPEG picture" }, { "gif", "image-gif", "GIF picture" },
	{ "bmp", "image-bmp", "BMP picture" }, { "tif", "image-tiff", "TIFF picture" },
	{ "tiff", "image-tiff", "TIFF picture" }, { "webp", "image-x-generic", "WebP picture" },
	{ "svg", "image-x-svg+xml", "SVG drawing" }, { "ico", "image-x-ico", "Icon" },
	{ "psd", "image-x-psd", "Photoshop picture" }, { "xcf", "image-x-xcf", "GIMP picture" },
	{ "mp3", "audio-mpeg", "MP3 audio" }, { "flac", "audio-x-flac+ogg", "FLAC audio" },
	{ "ogg", "audio-x-vorbis+ogg", "Ogg audio" }, { "opus", "audio-x-vorbis+ogg", "Opus audio" },
	{ "wav", "audio-x-wav", "WAV audio" }, { "m4a", "audio-x-generic", "AAC audio" },
	{ "mp4", "video-x-generic", "MPEG-4 movie" }, { "mkv", "video-x-generic", "Matroska movie" },
	{ "webm", "video-x-generic", "WebM movie" }, { "avi", "video-x-generic", "AVI movie" },
	{ "mov", "video-x-generic", "QuickTime movie" },
	{ "pdf", "application-pdf", "PDF document" }, { "epub", "application-epub+zip", "E-book" },
	{ "cbz", "application-zip", "Comic book" },
	{ "doc", "x-office-document", "Word document" }, { "docx", "x-office-document", "Word document" },
	{ "odt", "x-office-document", "Text document" }, { "rtf", "application-rtf", "Rich text" },
	{ "xls", "x-office-spreadsheet", "Spreadsheet" }, { "xlsx", "x-office-spreadsheet", "Spreadsheet" },
	{ "ods", "x-office-spreadsheet", "Spreadsheet" }, { "ppt", "x-office-presentation", "Presentation" },
	{ "pptx", "x-office-presentation", "Presentation" }, { "odp", "x-office-presentation", "Presentation" },
	{ "zip", "application-zip", "Zip archive" }, { "tar", "application-x-tar", "Tar archive" },
	{ "gz", "application-x-gzip", "Gzip archive" }, { "tgz", "application-x-compressed-tar", "Tar archive" },
	{ "xz", "application-x-lzma", "XZ archive" }, { "zst", "application-x-compressed-tar", "Zstandard archive" },
	{ "bz2", "application-x-bzip", "Bzip2 archive" }, { "7z", "application-x-7z-compressed", "7-Zip archive" },
	{ "iso", "application-x-cd-image", "Disk image" }, { "img", "application-x-cd-image", "Disk image" },
	{ "desktop", "application-x-desktop", "Program launcher" },
	{ "ttf", "application-x-font-ttf", "Font" }, { "otf", "application-x-font-otf", "Font" },
};

static const struct {
	const char *name, *icon;
} special[] = {
	{ "Documents", "folder-documents" }, { "Downloads", "folder-download" },
	{ "Music", "folder-music" }, { "Pictures", "folder-pictures" },
	{ "Videos", "folder-videos" }, { "Public", "folder-publicshare" },
	{ "Templates", "folder-templates" }, { "Desktop", "user-desktop" },
};

static void
classify(Ent *e, const char *dirpath)
{
	const char *dot = strrchr(e->name, '.'), *icon = "unknown", *k = "Document";
	char ext[16];
	size_t i;

	if (e->isdir) {
		icon = "folder";
		k = "Folder";
		if (!strcmp(dirpath, home))
			for (i = 0; i < LEN(special); i++)
				if (!strcmp(e->name, special[i].name))
					icon = special[i].icon;
		if (!strcmp(e->real, home))
			icon = "user-home";
	} else if (dot && dot != e->name && strlen(dot + 1) < sizeof ext) {
		for (i = 0; dot[i + 1]; i++)
			ext[i] = tolower((unsigned char)dot[i + 1]);
		ext[i] = 0;
		for (i = 0; i < LEN(kinds); i++)
			if (!strcmp(kinds[i].ext, ext)) {
				icon = kinds[i].icon;
				k = kinds[i].kind;
				break;
			}
		if (i == LEN(kinds) && (e->mode & 0111)) {
			icon = "application-x-executable";
			k = "Program";
		}
	} else if (S_ISREG(e->mode) && (e->mode & 0111)) {
		icon = "application-x-executable";
		k = "Program";
	} else if (S_ISREG(e->mode) && e->size == 0) {
		icon = "empty";
	} else if (!S_ISREG(e->mode)) {
		k = "Special file";
	}
	if (e->islink)
		k = e->isdir ? "Alias (folder)" : "Alias";
	e->kind = k;
	e->icon = iconof(icon, 32);
	e->small = iconof(icon, 16);
}

/* ------------------------------------------------------------ saved windows */

static Saved *
findsaved(const char *path)
{
	Saved *s;
	for (s = saved; s; s = s->next)
		if (!strcmp(s->path, path))
			return s;
	return NULL;
}

static void
loadstate(void)
{
	FILE *f = fopen(statefile, "r");
	char line[PATH_MAX + 128];
	Saved *s, *last = NULL;

	if (!f)
		return;
	while (fgets(line, sizeof line, f)) {
		char *p = strchr(line, '\t');
		if (line[0] == '#' || !p)
			continue;
		s = ecalloc(1, sizeof *s);
		if (sscanf(line, "%d %d %d %d %d %d %d %d", &s->x, &s->y, &s->w, &s->h,
		           &s->view, &s->sort, &s->collapsed, &s->open) != 8) {
			free(s);
			continue;
		}
		snprintf(s->path, sizeof s->path, "%s", p + 1);
		s->path[strcspn(s->path, "\n")] = 0;
		if (last)
			last->next = s;
		else
			saved = s;
		last = s;
	}
	fclose(f);
}

static void
remember(Win *w, int open)
{
	Saved *s;
	if (w->type != W_FOLDER && w->type != W_TRASH)
		return;
	if (!(s = findsaved(w->path))) {
		s = ecalloc(1, sizeof *s);
		snprintf(s->path, sizeof s->path, "%s", w->path);
		s->next = saved;
		saved = s;
	}
	/* kept at 1x, so a different screen still gets sensible windows */
	s->x = (w->zoomed ? w->zx : w->x) / S;
	s->y = (w->zoomed ? w->zy : w->y) / S;
	s->w = (w->zoomed ? w->zw : w->w) / S;
	s->h = (w->zoomed ? w->zh : w->h) / S;
	s->view = w->view;
	s->sort = w->sort;
	s->collapsed = w->collapsed;
	s->open = open;
}

static void
savestate(void)
{
	char tmp[PATH_MAX + 8], dir[PATH_MAX];
	Win *order[256], *w;
	int n = 0, i;
	Saved *s;
	FILE *f;

	parent_of(statefile, dir);
	mkdirs(dir, 0755);
	snprintf(tmp, sizeof tmp, "%s.new", statefile);
	if (!(f = fopen(tmp, "w")))
		return;
	fprintf(f, "# Discovery's windows: x y width height view sort collapsed open, then the folder\n");
	for (w = wins; w && n < 256; w = w->next)
		if (w->type == W_FOLDER || w->type == W_TRASH) {
			remember(w, 1);
			order[n++] = w;
		}
	/* closed ones first, then open ones from the back to the front, so
	 * the next start stacks them as they were */
	for (s = saved; s; s = s->next) {
		int isopen = 0;
		for (i = 0; i < n; i++)
			if (!strcmp(order[i]->path, s->path))
				isopen = 1;
		if (!isopen && s->open)
			s->open = 0;
		if (!isopen)
			fprintf(f, "%d %d %d %d %d %d %d 0\t%s\n", s->x, s->y, s->w, s->h,
			        s->view, s->sort, s->collapsed, s->path);
	}
	for (i = n - 1; i >= 0; i--) {
		if (!(s = findsaved(order[i]->path)))
			continue;
		fprintf(f, "%d %d %d %d %d %d %d 1\t%s\n", s->x, s->y, s->w, s->h,
		        s->view, s->sort, s->collapsed, s->path);
	}
	fclose(f);
	rename(tmp, statefile);
}

/* ------------------------------------------------------------ the Trash */

static void
pctencode(const char *s, char *out, size_t n)
{
	size_t o = 0;
	for (; *s && o + 4 < n; s++) {
		unsigned char c = *s;
		if (isalnum(c) || strchr("/-_.~", c))
			out[o++] = c;
		else
			o += snprintf(out + o, n - o, "%%%02X", c);
	}
	out[o] = 0;
}

static void
pctdecode(const char *s, char *out, size_t n)
{
	size_t o = 0;
	for (; *s && o + 1 < n; s++) {
		if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
			char h[3] = { s[1], s[2], 0 };
			out[o++] = (char)strtol(h, NULL, 16);
			s += 2;
		} else
			out[o++] = *s;
	}
	out[o] = 0;
}

/* the mount point a path is on */
static void
topdir_of(const char *path, char *out)
{
	struct stat st, pst;
	char p[PATH_MAX], par[PATH_MAX];
	snprintf(p, sizeof p, "%s", path);
	if (lstat(p, &st) < 0) {
		strcpy(out, "/");
		return;
	}
	for (;;) {
		parent_of(p, par);
		if (!strcmp(p, "/") || stat(par, &pst) < 0 || pst.st_dev != st.st_dev)
			break;
		snprintf(p, sizeof p, "%s", par);
	}
	snprintf(out, PATH_MAX, "%s", p);
}

/* the trash for a path: the home one if it's on the same disk, otherwise
 * $topdir/.Trash-$uid (as the freedesktop.org trash spec says) */
static void
trashfor(const char *path, char *tdir)
{
	struct stat a, b;
	char top[PATH_MAX];
	mkdirs(hometrash, 0700);
	if (lstat(path, &a) == 0 && stat(hometrash, &b) == 0 && a.st_dev == b.st_dev) {
		snprintf(tdir, PATH_MAX, "%s", hometrash);
		return;
	}
	topdir_of(path, top);
	snprintf(tdir, PATH_MAX, "%s/.Trash-%u", strcmp(top, "/") ? top : "", (unsigned)getuid());
	mkdirs(tdir, 0700);
}

static int
movetotrash(const char *path)
{
	char tdir[PATH_MAX], files[PATH_MAX], info[PATH_MAX], name[NAME_MAX + 16];
	char dst[PATH_MAX], inf[PATH_MAX], enc[PATH_MAX * 3], date[32];
	int i, fd;
	time_t t = time(NULL);
	struct tm tm;
	FILE *f;

	trashfor(path, tdir);
	snprintf(files, sizeof files, "%s/files", tdir);
	snprintf(info, sizeof info, "%s/info", tdir);
	mkdir(files, 0700);
	mkdir(info, 0700);
	for (i = 1; i < 10000; i++) {
		if (i == 1)
			snprintf(name, sizeof name, "%s", basename_of(path));
		else
			snprintf(name, sizeof name, "%s %d", basename_of(path), i);
		joinpath(dst, files, name);
		snprintf(inf, sizeof inf, "%s/%s.trashinfo", info, name);
		if (exists(dst))
			continue;
		/* O_EXCL claims the name, as the spec asks */
		if ((fd = open(inf, O_WRONLY | O_CREAT | O_EXCL, 0600)) >= 0)
			break;
	}
	if (i == 10000)
		return -1;
	localtime_r(&t, &tm);
	strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &tm);
	pctencode(path, enc, sizeof enc);
	f = fdopen(fd, "w");
	fprintf(f, "[Trash Info]\nPath=%s\nDeletionDate=%s\n", enc, date);
	fclose(f);
	if (rename(path, dst) < 0) {
		unlink(inf);
		return -1;
	}
	trashfull = 1;
	return 0;
}

/* every trash: the home one and each mounted disk's */
static int
trashdirs(char dirs[][PATH_MAX], int max)
{
	FILE *f = fopen("/proc/self/mounts", "r");
	char line[1024], mp[PATH_MAX];
	int n = 0;

	snprintf(dirs[n++], PATH_MAX, "%s", hometrash);
	if (!f)
		return n;
	while (n < max && fgets(line, sizeof line, f)) {
		struct stat st;
		if (sscanf(line, "%*s %4095s", mp) != 1)
			continue;
		if (strncmp(mp, "/media/", 7) && strncmp(mp, "/run/media/", 11) && strncmp(mp, "/mnt", 4))
			continue;
		snprintf(dirs[n], PATH_MAX, "%s/.Trash-%u", mp, (unsigned)getuid());
		if (stat(dirs[n], &st) == 0)
			n++;
	}
	fclose(f);
	return n;
}

static int
rmone(const char *p, const struct stat *st, int flag, struct FTW *ftw)
{
	(void)st; (void)flag; (void)ftw;
	remove(p);
	return 0;
}

static void
removeall(const char *p)
{
	nftw(p, rmone, 32, FTW_DEPTH | FTW_PHYS);
}

static void
emptytrash(void)
{
	char dirs[16][PATH_MAX], p[PATH_MAX];
	int n = trashdirs(dirs, 16), i;
	DIR *d;
	struct dirent *de;
	const char *sub[] = { "files", "info" };
	size_t k;

	for (i = 0; i < n; i++)
		for (k = 0; k < 2; k++) {
			snprintf(p, sizeof p, "%s/%s", dirs[i], sub[k]);
			if (!(d = opendir(p)))
				continue;
			while ((de = readdir(d))) {
				char q[PATH_MAX];
				if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
					continue;
				joinpath(q, p, de->d_name);
				removeall(q);
			}
			closedir(d);
		}
	trashfull = 0;
}

static int
checktrash(void)
{
	char dirs[16][PATH_MAX], p[PATH_MAX];
	int n = trashdirs(dirs, 16), i, full = 0;
	DIR *d;
	struct dirent *de;
	for (i = 0; i < n && !full; i++) {
		snprintf(p, sizeof p, "%s/files", dirs[i]);
		if (!(d = opendir(p)))
			continue;
		while ((de = readdir(d)))
			if (strcmp(de->d_name, ".") && strcmp(de->d_name, "..")) {
				full = 1;
				break;
			}
		closedir(d);
	}
	return full;
}

/* ------------------------------------------------------------ reading folders */

static void
freeents(Win *w)
{
	int i;
	for (i = 0; i < w->n; i++) {
		free(w->e[i].name);
		free(w->e[i].real);
		free(w->e[i].orig);
		free(w->e[i].info);
	}
	free(w->e);
	w->e = NULL;
	w->n = 0;
}

static int sortkey;

static int
cmpent(const void *a, const void *b)
{
	const Ent *x = a, *y = b;
	int c = 0;
	switch (sortkey) {
	case S_DATE: c = (y->mtime > x->mtime) - (y->mtime < x->mtime); break;
	case S_SIZE: c = (y->size > x->size) - (y->size < x->size); break;
	case S_KIND: c = strcmp(x->kind, y->kind); break;
	}
	if (!c) {
		char a[NAME_MAX + 1], b[NAME_MAX + 1];
		int i;
		for (i = 0; x->name[i] && i < NAME_MAX; i++)
			a[i] = tolower((unsigned char)x->name[i]);
		a[i] = 0;
		for (i = 0; y->name[i] && i < NAME_MAX; i++)
			b[i] = tolower((unsigned char)y->name[i]);
		b[i] = 0;
		c = strverscmp(a, b);
	}
	return c ? c : strcmp(x->name, y->name);
}

static void
addent(Win *w, int *cap, const char *dirpath, const char *name, const char *real)
{
	struct stat st, lst;
	Ent *e;
	if (lstat(real, &lst) < 0)
		return;
	if (w->n == *cap) {
		*cap = *cap ? *cap * 2 : 64;
		w->e = realloc(w->e, *cap * sizeof *w->e);
		if (!w->e)
			die("discovery: out of memory");
	}
	e = &w->e[w->n++];
	memset(e, 0, sizeof *e);
	e->name = xstrdup(name);
	e->real = xstrdup(real);
	e->islink = S_ISLNK(lst.st_mode);
	if (stat(real, &st) < 0)
		st = lst;
	e->mode = st.st_mode;
	e->size = S_ISDIR(st.st_mode) ? 0 : st.st_size;
	e->mtime = lst.st_mtime;
	e->isdir = S_ISDIR(st.st_mode);
	classify(e, dirpath);
}

static void
watch(Win *w, const char *dir)
{
	if (inofd >= 0 && w->wd < 0)
		w->wd = inotify_add_watch(inofd, dir, IN_CREATE | IN_DELETE | IN_MOVED_FROM |
		                          IN_MOVED_TO | IN_ATTRIB | IN_CLOSE_WRITE |
		                          IN_DELETE_SELF | IN_MOVE_SELF);
}

static void
scan(Win *w)
{
	char *keep[4096];
	int nkeep = 0, cap = 0, i, j;
	DIR *d;
	struct dirent *de;
	char p[PATH_MAX];

	for (i = 0; i < w->n && nkeep < 4096; i++)
		if (w->e[i].sel)
			keep[nkeep++] = xstrdup(w->e[i].name);
	freeents(w);
	if (w->type == W_TRASH) {
		char dirs[16][PATH_MAX];
		int nd = trashdirs(dirs, 16);
		for (j = 0; j < nd; j++) {
			char files[PATH_MAX];
			snprintf(files, sizeof files, "%s/files", dirs[j]);
			if (j == 0) {
				mkdirs(files, 0700);
				watch(w, files);
			}
			if (!(d = opendir(files)))
				continue;
			while ((de = readdir(d))) {
				char inf[PATH_MAX], line[PATH_MAX * 3];
				FILE *f;
				if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
					continue;
				joinpath(p, files, de->d_name);
				addent(w, &cap, files, de->d_name, p);
				snprintf(inf, sizeof inf, "%s/info/%s.trashinfo", dirs[j], de->d_name);
				w->e[w->n - 1].info = xstrdup(inf);
				if ((f = fopen(inf, "r"))) {
					while (fgets(line, sizeof line, f))
						if (!strncmp(line, "Path=", 5)) {
							char dec[PATH_MAX];
							line[strcspn(line, "\n")] = 0;
							pctdecode(line + 5, dec, sizeof dec);
							if (dec[0] != '/') {
								/* relative to the disk the trash is on */
								char top[PATH_MAX], full[PATH_MAX];
								parent_of(dirs[j], top);
								joinpath(full, top, dec);
								snprintf(dec, sizeof dec, "%s", full);
							}
							w->e[w->n - 1].orig = xstrdup(dec);
						}
					fclose(f);
				}
			}
			closedir(d);
		}
	} else if ((d = opendir(w->path))) {
		watch(w, w->path);
		while ((de = readdir(d))) {
			if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
				continue;
			if (de->d_name[0] == '.' && !showhidden)
				continue;
			joinpath(p, w->path, de->d_name);
			addent(w, &cap, w->path, de->d_name, p);
		}
		closedir(d);
	}
	sortkey = w->sort;
	if (w->n)
		qsort(w->e, w->n, sizeof *w->e, cmpent);
	for (i = 0; i < nkeep; i++) {
		for (j = 0; j < w->n; j++)
			if (!strcmp(w->e[j].name, keep[i]))
				w->e[j].sel = 1;
		free(keep[i]);
	}
	w->rescan = 0;
	if (w->type == W_TRASH)
		trashfull = w->n > 0;
	needdraw = 1;
}

/* ------------------------------------------------------------ window geometry */

static int
isfolder(Win *w)
{
	return w->type == W_FOLDER || w->type == W_TRASH;
}

static int
total_height(Win *w, int cw)
{
	int cols;
	if (w->view == V_LIST)
		return w->n * P(ROWH);
	cols = cw / P(CELLW);
	if (cols < 1)
		cols = 1;
	return ((w->n + cols - 1) / cols) * P(CELLH) + P(6);
}

static void
parts(Win *w, Parts *p)
{
	int b = S, top;
	memset(p, 0, sizeof *p);
	p->title = (Rect){ w->x + b, w->y + b, w->w - 2 * b, P(TB) };
	p->close = (Rect){ w->x + P(8), w->y + b + (P(TB) - P(11)) / 2, P(11), P(11) };
	p->shade = (Rect){ w->x + w->w - P(8) - P(11), p->close.y, P(11), P(11) };
	p->zoom = (Rect){ p->shade.x - P(6) - P(11), p->close.y, P(11), P(11) };
	if (!isfolder(w) || w->collapsed)
		return;
	top = w->y + b + P(TB);
	p->header = (Rect){ w->x + b, top, w->w - 2 * b, P(HDR) };
	top += P(HDR);
	if (w->view == V_LIST) {
		p->colhdr = (Rect){ w->x + b, top, w->w - 2 * b - P(SBW), P(COLH) };
		top += P(COLH);
	}
	p->content = (Rect){ w->x + b, top, w->w - 2 * b - P(SBW), w->y + w->h - b - P(BOT) - top };
	p->sb = (Rect){ w->x + w->w - b - P(SBW), top, P(SBW), p->content.h };
	p->up = (Rect){ p->sb.x, p->sb.y, P(SBW), P(SBW) };
	p->down = (Rect){ p->sb.x, p->sb.y + p->sb.h - P(SBW), P(SBW), P(SBW) };
	p->track = (Rect){ p->sb.x, p->up.y + P(SBW), P(SBW), p->sb.h - 2 * P(SBW) };
	p->grow = (Rect){ w->x + w->w - b - P(SBW), w->y + w->h - b - P(BOT), P(SBW), P(BOT) };
	p->total = total_height(w, p->content.w);
	p->maxscroll = p->total - p->content.h;
	if (p->maxscroll < 0)
		p->maxscroll = 0;
	p->scrollable = p->maxscroll > 0 && p->track.h > P(20);
	if (p->scrollable) {
		int th = p->track.h * p->content.h / p->total;
		if (th < P(16))
			th = P(16);
		p->thumb = (Rect){ p->track.x, p->track.y + (p->track.h - th) * w->scroll / p->maxscroll,
		                   P(SBW), th };
	}
}

static void
clampscroll(Win *w)
{
	Parts p;
	parts(w, &p);
	if (w->scroll > p.maxscroll)
		w->scroll = p.maxscroll;
	if (w->scroll < 0)
		w->scroll = 0;
}

static int
inrect(Rect r, int x, int y)
{
	return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

static int
cols_of(Win *w, Parts *p)
{
	(void)w;
	int c = p->content.w / P(CELLW);
	return c < 1 ? 1 : c;
}

/* where item i is drawn: its icon (or row) and its label */
static void
itemrects(Win *w, Parts *p, int i, Rect *icon, Rect *label)
{
	if (w->view == V_LIST) {
		int y = p->content.y + i * P(ROWH) - w->scroll;
		*icon = (Rect){ p->content.x + P(6), y + (P(ROWH) - P(SMALL)) / 2, P(SMALL), P(SMALL) };
		*label = (Rect){ p->content.x, y, p->content.w, P(ROWH) };
	} else {
		int c = cols_of(w, p), col = i % c, row = i / c;
		int x = p->content.x + col * P(CELLW), y = p->content.y + row * P(CELLH) - w->scroll + P(6);
		int tw = textw(flabel, w->e[i].name) + P(6);
		if (tw > P(CELLW) - P(4))
			tw = P(CELLW) - P(4);
		*icon = (Rect){ x + (P(CELLW) - P(ICON)) / 2, y, P(ICON), P(ICON) };
		*label = (Rect){ x + (P(CELLW) - tw) / 2, y + P(ICON) + P(3), tw,
		                 flabel->ascent + flabel->descent + P(2) };
	}
}

static int
itemat(Win *w, int x, int y)
{
	Parts p;
	Rect ic, lb;
	int i;
	parts(w, &p);
	if (!inrect(p.content, x, y))
		return -1;
	for (i = 0; i < w->n; i++) {
		itemrects(w, &p, i, &ic, &lb);
		if (w->view == V_LIST) {
			if (inrect(lb, x, y))
				return i;
		} else if (inrect(ic, x, y) || inrect(lb, x, y))
			return i;
	}
	return -1;
}

static void
showitem(Win *w, int i)
{
	Parts p;
	Rect ic, lb;
	int top, bot;
	parts(w, &p);
	itemrects(w, &p, i, &ic, &lb);
	top = w->view == V_LIST ? lb.y : ic.y - P(6);
	bot = w->view == V_LIST ? lb.y + lb.h : lb.y + lb.h + P(4);
	if (top < p.content.y)
		w->scroll -= p.content.y - top;
	else if (bot > p.content.y + p.content.h)
		w->scroll += bot - (p.content.y + p.content.h);
	clampscroll(w);
}

/* ------------------------------------------------------------ drawing */

static void
boxbutton(Rect r)
{
	fill(r.x - P(2), r.y - P(1), r.w + P(4), r.h + P(2), c_face);
	frame(r.x, r.y, r.w, r.h, c_dark);
	bevel(r.x + S, r.y + S, r.w - 2 * S, r.h - 2 * S, c_light, c_shadow);
}

static int
isfront(Win *w)
{
	return w == wins && !deskfocus;
}

static void
drawtitle(Win *w, Parts *p)
{
	int active = isfront(w) || w->type == W_ALERT;
	int tw = textw(ftitle, w->title), maxw = w->w - P(80), ty, y;
	Rect t = p->title;

	fill(t.x, t.y, t.w, t.h, c_face);
	bevel(t.x, t.y, t.w, t.h, c_light, c_shadow);
	if (tw > maxw)
		tw = maxw;
	if (active) {
		for (y = t.y + P(4); y + S < t.y + t.h - P(3); y += P(2)) {
			fill(t.x + P(4), y, t.w - P(8), S, c_stripe);
			fill(t.x + P(4), y + S, t.w - P(8), S, c_light);
		}
		if (w->type != W_ALERT) {
			boxbutton(p->close);
			if (isfolder(w)) {
				boxbutton(p->zoom);
				frame(p->zoom.x + P(3), p->zoom.y + P(3), P(5), P(5), c_dark);
				boxbutton(p->shade);
				fill(p->shade.x + P(2), p->shade.y + P(5), P(7), S, c_dark);
				fill(p->shade.x + P(2), p->shade.y + P(5) + S, P(7), S, c_light);
			}
		}
	}
	if (w->type == W_ALERT)
		return;
	fill(t.x + (t.w - tw) / 2 - P(6), t.y + P(2), tw + P(12), t.h - P(4), c_face);
	ty = t.y + (t.h - (ftitle->ascent + ftitle->descent)) / 2 + ftitle->ascent;
	text(ftitle, t.x + (t.w - tw) / 2, ty, w->title, active ? c_black : c_dim, maxw);
}

static void
drawscrollbar(Win *w, Parts *p)
{
	Rect u = p->up, d = p->down, t = p->track;
	fill(p->sb.x, p->sb.y, p->sb.w, p->sb.h, c_face);
	frame(p->sb.x, p->sb.y, p->sb.w, p->sb.h, c_dark);
	if (!p->scrollable || !isfront(w))
		return;
	fill(t.x + S, t.y, t.w - 2 * S, t.h, c_track);
	bevel(u.x + S, u.y + S, u.w - 2 * S, u.h - 2 * S, c_light, c_shadow);
	bevel(d.x + S, d.y + S, d.w - 2 * S, d.h - 2 * S, c_light, c_shadow);
	fill(u.x, u.y + u.h - S, u.w, S, c_dark);
	fill(d.x, d.y, d.w, S, c_dark);
	triangle(u.x + u.w / 2, u.y + u.h / 2, 1, c_dark);
	triangle(d.x + d.w / 2, d.y + d.h / 2, 0, c_dark);
	/* the thumb, with its grip */
	fill(p->thumb.x + S, p->thumb.y, p->thumb.w - 2 * S, p->thumb.h, c_face);
	fill(p->thumb.x, p->thumb.y, p->thumb.w, S, c_dark);
	fill(p->thumb.x, p->thumb.y + p->thumb.h - S, p->thumb.w, S, c_dark);
	bevel(p->thumb.x + S, p->thumb.y + S, p->thumb.w - 2 * S, p->thumb.h - 2 * S,
	      c_light, c_shadow);
	if (p->thumb.h > P(14)) {
		int i, my = p->thumb.y + p->thumb.h / 2 - P(3);
		for (i = 0; i < 3; i++) {
			fill(p->thumb.x + P(4), my + i * P(2), p->thumb.w - P(8), S, c_light);
			fill(p->thumb.x + P(4), my + i * P(2) + S, p->thumb.w - P(8), S, c_shadow);
		}
	}
}

static void
drawgrow(Parts *p)
{
	Rect g = p->grow;
	int i;
	fill(g.x, g.y, g.w, g.h, c_face);
	frame(g.x, g.y, g.w, g.h, c_dark);
	for (i = 0; i < 3; i++) {
		int o = P(4) + i * P(3);
		fill(g.x + o, g.y + g.h - P(3), g.w - o - P(3), S, c_shadow);
		fill(g.x + g.w - P(3), g.y + o, S, g.h - o - P(3), c_shadow);
	}
}

static int
isrenaming(Win *w, int i)
{
	return rwin == w && rent == i;
}

static void
drawrename(int x, int y, int w, int h)
{
	char pre[NAME_MAX + 1];
	int cx;
	fill(x, y, w, h, c_content);
	frame(x, y, w, h, c_black);
	if (rall)
		fill(x + P(2), y + P(2), textw(flabel, rbuf) + P(2), h - P(4), c_hilite);
	text(flabel, x + P(3), y + (h - (flabel->ascent + flabel->descent)) / 2 + flabel->ascent,
	     rbuf, c_black, 0);
	snprintf(pre, sizeof pre, "%.*s", rcur, rbuf);
	cx = x + P(3) + textw(flabel, pre);
	if (!rall)
		fill(cx, y + P(2), S, h - P(4), c_black);
}

static void
drawitems(Win *w, Parts *p)
{
	Rect ic, lb, c = p->content;
	int i, first = 0, last = w->n, istarget;
	char s[64];

	if (w->view == V_LIST) {
		first = w->scroll / P(ROWH);
		last = first + c.h / P(ROWH) + 2;
		if (last > w->n)
			last = w->n;
	}
	for (i = first; i < last; i++) {
		Ent *e = &w->e[i];
		int baseline;
		itemrects(w, p, i, &ic, &lb);
		if (lb.y > c.y + c.h || lb.y + lb.h < c.y) {
			if (w->view == V_ICONS && ic.y > c.y + c.h)
				break;
			continue;
		}
		istarget = twin == w && tent == i;
		if (w->view == V_LIST) {
			int nx = c.x + P(26), dw = P(150), sw = P(70), kw = P(120);
			int nw = c.w - P(26) - dw - sw - kw - P(10);
			int showdate = 1, showkind = 1;
			if (nw < P(120)) { showkind = 0; nw += kw; }
			if (nw < P(120)) { showdate = 0; nw += dw; }
			if (e->sel || istarget)
				fill(lb.x, lb.y, lb.w, lb.h, c_hilite);
			drawicon(e->small, ic.x, ic.y, 0);
			baseline = lb.y + (lb.h - (flabel->ascent + flabel->descent)) / 2 + flabel->ascent;
			if (isrenaming(w, i))
				drawrename(nx - P(3), lb.y + S, nw, lb.h - 2 * S);
			else
				text(flabel, nx, baseline, e->name, c_black, nw - P(6));
			{
				int x = nx + nw;
				if (showdate) {
					when(e->mtime, s, sizeof s);
					text(flabel, x, baseline, s, c_black, dw - P(8));
					x += dw;
				}
				if (e->isdir)
					snprintf(s, sizeof s, "--");
				else
					human(e->size, s, sizeof s);
				text(flabel, x + sw - P(12) - textw(flabel, s), baseline, s, c_black, 0);
				x += sw;
				if (showkind)
					text(flabel, x, baseline, e->kind, c_black, kw - P(4));
			}
		} else {
			drawicon(e->icon, ic.x, ic.y, e->sel || istarget);
			if (isrenaming(w, i)) {
				int rw = textw(flabel, rbuf) + P(10);
				if (rw < P(CELLW) - P(4))
					rw = P(CELLW) - P(4);
				drawrename(lb.x + lb.w / 2 - rw / 2, lb.y, rw, lb.h);
				continue;
			}
			if (e->sel || istarget)
				fill(lb.x, lb.y, lb.w, lb.h, c_black);
			baseline = lb.y + S + flabel->ascent;
			text(flabel, lb.x + P(3), baseline, e->name, e->sel || istarget ? c_white : c_black,
			     lb.w - P(6));
		}
	}
}

static void
drawcolhdr(Win *w, Parts *p)
{
	Rect h = p->colhdr;
	int nx = h.x + P(26), dw = P(150), sw = P(70), kw = P(120);
	int nw = p->content.w - P(26) - dw - sw - kw - P(10), x, i;
	int showdate = 1, showkind = 1, base;
	struct { const char *t; int x, w, key; } col[4];
	int n = 0;

	if (nw < P(120)) { showkind = 0; nw += kw; }
	if (nw < P(120)) { showdate = 0; nw += dw; }
	col[n++] = (typeof(col[0])){ "Name", h.x, nx - h.x + nw, S_NAME };
	x = nx + nw;
	if (showdate) {
		col[n++] = (typeof(col[0])){ "Date Modified", x, dw, S_DATE };
		x += dw;
	}
	col[n++] = (typeof(col[0])){ "Size", x, sw, S_SIZE };
	x += sw;
	if (showkind)
		col[n++] = (typeof(col[0])){ "Kind", x, h.x + h.w - x, S_KIND };
	fill(h.x, h.y, h.w, h.h, c_face);
	base = h.y + (h.h - (flabel->ascent + flabel->descent)) / 2 + flabel->ascent;
	for (i = 0; i < n; i++) {
		if (col[i].key == w->sort)
			fill(col[i].x, h.y, col[i].w, h.h, c_sorted);
		bevel(col[i].x, h.y, col[i].w, h.h, c_light, c_shadow);
		text(flabel, col[i].key == S_NAME ? nx : col[i].x + P(4), base, col[i].t, c_black,
		     col[i].w - P(8));
	}
	fill(h.x, h.y + h.h - S, h.w, S, c_dark);
}

static void
drawheader(Win *w, Parts *p)
{
	char s[128], avail[32];
	struct statvfs vfs;
	Rect h = p->header;
	int base = h.y + (h.h - (flabel->ascent + flabel->descent)) / 2 + flabel->ascent;

	fill(h.x, h.y, h.w, h.h, c_face);
	bevel(h.x, h.y, h.w, h.h, c_light, c_shadow);
	fill(h.x, h.y + h.h - S, h.w, S, c_dark);
	/* as the Finder had it: the items on the left, the space on the right */
	snprintf(s, sizeof s, "%d %s", w->n, w->n == 1 ? "item" : "items");
	text(flabel, h.x + P(8), base, s, c_black, h.w / 2 - P(8));
	if (w->type != W_TRASH && statvfs(w->path, &vfs) == 0) {
		human((off_t)vfs.f_bavail * vfs.f_frsize, avail, sizeof avail);
		snprintf(s, sizeof s, "%s available", avail);
		text(flabel, h.x + h.w - P(8) - textw(flabel, s), base, s, c_black, h.w / 2 - P(8));
	}
}

static void
drawinfo(Win *w, Parts *p)
{
	int y = p->title.y + p->title.h + P(12), i, lw = 0, x;
	fill(w->x + S, p->title.y + p->title.h, w->w - 2 * S, w->h - p->title.h - 2 * S, c_face);
	drawicon(w->bigicon, w->x + P(16), y, 0);
	text(ftitle, w->x + P(16) + P(ICON) + P(12), y + P(ICON) / 2 + ftitle->ascent / 2,
	     w->lines[0][1], c_black, w->w - P(ICON) - P(48));
	y += P(ICON) + P(16);
	fill(w->x + P(12), y - P(8), w->w - P(24), S, c_shadow);
	fill(w->x + P(12), y - P(8) + S, w->w - P(24), S, c_light);
	for (i = 1; i < w->nlines; i++)
		if (textw(ftitle, w->lines[i][0]) > lw)
			lw = textw(ftitle, w->lines[i][0]);
	x = w->x + P(16) + lw;
	for (i = 1; i < w->nlines; i++) {
		y += ftitle->ascent + ftitle->descent + P(4);
		text(ftitle, x - textw(ftitle, w->lines[i][0]), y, w->lines[i][0], c_black, 0);
		text(flabel, x + P(8), y, w->lines[i][1], c_black, w->x + w->w - x - P(20));
	}
}

static Rect
alertbutton(Win *w, int which)
{
	int bw = P(80), bh = P(22), y = w->y + w->h - bh - P(14);
	int ow = textw(ftitle, w->ok) + P(24);
	if (ow > bw)
		bw = ow;
	if (which == 0)  /* OK, the default, on the right */
		return (Rect){ w->x + w->w - bw - P(18), y, bw, bh };
	return (Rect){ w->x + w->w - 2 * bw - P(34), y, bw, bh };
}

static void
drawbutton(Rect r, const char *label, int isdefault)
{
	int base = r.y + (r.h - (ftitle->ascent + ftitle->descent)) / 2 + ftitle->ascent;
	if (isdefault)
		frame(r.x - P(3), r.y - P(3), r.w + P(6), r.h + P(6), c_black);
	fill(r.x, r.y, r.w, r.h, c_face);
	frame(r.x, r.y, r.w, r.h, c_black);
	bevel(r.x + S, r.y + S, r.w - 2 * S, r.h - 2 * S, c_light, c_shadow);
	text(ftitle, r.x + (r.w - textw(ftitle, label)) / 2, base, label, c_black, 0);
}

/* Mac OS 9's caution sign: a yellow triangle with an exclamation mark */
static void
caution(int x, int y)
{
	XPoint t[3] = { { x + P(16), y + P(1) }, { x + P(31), y + P(29) }, { x + P(1), y + P(29) } };
	XPoint in[3] = { { x + P(16), y + P(4) }, { x + P(28), y + P(27) }, { x + P(4), y + P(27) } };
	XSetForeground(dpy, gc, c_black.pix);
	XFillPolygon(dpy, buf, gc, t, 3, Convex, CoordModeOrigin);
	XSetForeground(dpy, gc, c_yellow.pix);
	XFillPolygon(dpy, buf, gc, in, 3, Convex, CoordModeOrigin);
	fill(x + P(15), y + P(10), P(3), P(10), c_black);
	fill(x + P(15), y + P(22), P(3), P(3), c_black);
}

static void
drawalert(Win *w)
{
	int i, y = w->y + P(24);
	fill(w->x, w->y, w->w, w->h, c_face);
	frame(w->x, w->y, w->w, w->h, c_black);
	bevel(w->x + S, w->y + S, w->w - 2 * S, w->h - 2 * S, c_light, c_shadow);
	caution(w->x + P(20), y);
	for (i = 0; i < w->nmsg; i++)
		text(i == 0 ? ftitle : flabel, w->x + P(68),
		     y + ftitle->ascent + i * (ftitle->ascent + ftitle->descent + P(5)), w->msg[i],
		     c_black, w->w - P(88));
	drawbutton(alertbutton(w, 0), w->ok, 1);
	if (w->twobuttons)
		drawbutton(alertbutton(w, 1), "Cancel", 0);
}

static void drawprogress(Win *w, Parts *p);

static void
drawwin(Win *w)
{
	Parts p;
	parts(w, &p);
	if (w->type == W_PROGRESS) {
		fill(w->x + P(2), w->y + P(2), w->w, w->h, c_shadow);
		frame(w->x, w->y, w->w, w->h, c_black);
		drawtitle(w, &p);
		drawprogress(w, &p);
		return;
	}
	if (w->type == W_ALERT) {
		fill(w->x + P(3), w->y + P(3), w->w, w->h, c_shadow);
		drawalert(w);
		return;
	}
	/* the drop shadow, the black line round it all, then the parts */
	fill(w->x + P(2), w->y + P(2), w->w, w->collapsed ? P(TB) + 2 * S : w->h, c_shadow);
	if (w->collapsed) {
		frame(w->x, w->y, w->w, P(TB) + 2 * S, c_black);
		drawtitle(w, &p);
		return;
	}
	frame(w->x, w->y, w->w, w->h, c_black);
	drawtitle(w, &p);
	if (w->type == W_INFO) {
		drawinfo(w, &p);
		return;
	}
	drawheader(w, &p);
	if (w->view == V_LIST)
		drawcolhdr(w, &p);
	fill(p.content.x, p.content.y, p.content.w, p.content.h, c_content);
	setclip(p.content.x, p.content.y, p.content.w, p.content.h);
	drawitems(w, &p);
	if (twin == w && tent < 0)  /* the whole window is the drop target */
		frame(p.content.x + S, p.content.y + S, p.content.w - 2 * S, p.content.h - 2 * S, c_dark),
		frame(p.content.x + 2 * S, p.content.y + 2 * S, p.content.w - 4 * S, p.content.h - 4 * S, c_dark);
	if (drag == D_BAND && dwin == w)
		dashed(band.x, band.y, band.w, band.h);
	noclip();
	drawscrollbar(w, &p);
	fill(w->x + S, w->y + w->h - S - P(BOT), w->w - 2 * S - P(SBW), P(BOT), c_face);
	fill(w->x + S, w->y + w->h - S - P(BOT), w->w - 2 * S, S, c_dark);
	drawgrow(&p);
}

static int
ignoreerrors(Display *d, XErrorEvent *e)
{
	(void)d;
	xerror = e->error_code;
	return 0;
}

static void
getrootpm(void)
{
	Atom t;
	int f;
	unsigned long n, after;
	unsigned char *d = NULL;
	rootpm = None;
	if (XGetWindowProperty(dpy, root, a_rootpmap, 0, 1, False, XA_PIXMAP, &t, &f, &n, &after,
	                       &d) == Success && d && n)
		rootpm = *(Pixmap *)d;
	if (d)
		XFree(d);
	needdraw = 1;
}

static void
drawdesktop(void)
{
	int i;
	fill(0, 0, W, H, c_desk);
	if (rootpm) {
		/* the part of the desktop picture this card covers */
		XErrorHandler old;
		XSync(dpy, False);
		xerror = 0;
		old = XSetErrorHandler(ignoreerrors);
		XCopyArea(dpy, rootpm, buf, gc, originx, originy, W, H, 0, 0);
		XSync(dpy, False);
		XSetErrorHandler(old);
		if (xerror)
			rootpm = None;  /* gone: plain colour until a new one is set */
	}
	for (i = 0; i < ndicons; i++) {
		DIcon *d = &dicons[i];
		int tw = textw(flabel, d->label) + P(6), lh = flabel->ascent + flabel->descent + P(2);
		int lit = d->sel || tdicon == i;
		if (d->istrash)
			d->icon = iconof(trashfull ? "user-trash-full" : "user-trash", 32);
		drawicon(d->icon, d->x + (P(DICONW) - P(ICON)) / 2, d->y, lit);
		if (tw > P(DICONW))
			tw = P(DICONW);
		fill(d->x + (P(DICONW) - tw) / 2, d->y + P(ICON) + P(3), tw, lh, lit ? c_black : c_white);
		text(flabel, d->x + (P(DICONW) - tw) / 2 + P(3), d->y + P(ICON) + P(4) + flabel->ascent,
		     d->label, lit ? c_white : c_black, tw - P(6));
	}
}

static void
drawdrag(void)
{
	Parts p;
	Rect ic, lb;
	int i, ddx = dlastx - dx0, ddy = dlasty - dy0;
	if (drag != D_ITEMS || !dwin || dragoutside)
		return;
	parts(dwin, &p);
	for (i = 0; i < dwin->n; i++)
		if (dwin->e[i].sel) {
			itemrects(dwin, &p, i, &ic, &lb);
			if (dwin->view == V_LIST) {
				int nw = textw(flabel, dwin->e[i].name) + P(30);
				dashed(lb.x + ddx, lb.y + ddy, nw, lb.h - S);
			} else {
				dashed(ic.x + ddx, ic.y + ddy, ic.w, ic.h);
				dashed(lb.x + ddx, lb.y + ddy, lb.w, lb.h);
			}
		}
}

static void
drawmenu(void)
{
	int i, y, rh = ftitle->ascent + ftitle->descent + P(6);
	if (!menu.open)
		return;
	fill(menu.x + P(3), menu.y + P(3), menu.w, menu.h, c_shadow);
	fill(menu.x, menu.y, menu.w, menu.h, c_face);
	frame(menu.x, menu.y, menu.w, menu.h, c_black);
	y = menu.y + P(3);
	for (i = 0; i < menu.n; i++) {
		if (!strcmp(menu.label[i], "-")) {
			fill(menu.x + S, y + P(3), menu.w - 2 * S, S, c_shadow);
			fill(menu.x + S, y + P(3) + S, menu.w - 2 * S, S, c_light);
			y += P(8);
			continue;
		}
		if (i == menu.hover)
			fill(menu.x + S, y, menu.w - 2 * S, rh, c_hilite);
		text(ftitle, menu.x + P(14), y + P(3) + ftitle->ascent, menu.label[i], c_black, 0);
		y += rh;
	}
}

static void
draw(void)
{
	Win *order[512], *w;
	int n = 0, i;
	for (w = wins; w && n < 512; w = w->next)
		order[n++] = w;
	noclip();
	drawdesktop();
	for (i = n - 1; i >= 0; i--)
		drawwin(order[i]);
	drawdrag();
	drawmenu();
	XCopyArea(dpy, buf, win, gc, 0, 0, W, H, 0, 0);
	XFlush(dpy);
	needdraw = 0;
}

/* ------------------------------------------------------------ windows */

static Win *
findwin(int type, const char *path)
{
	Win *w;
	for (w = wins; w; w = w->next)
		if (w->type == type && (!path || !strcmp(w->path, path)))
			return w;
	return NULL;
}

static void
tofront(Win *w)
{
	Win **pp;
	if (wins == w)
		return;
	for (pp = &wins; *pp; pp = &(*pp)->next)
		if (*pp == w) {
			*pp = w->next;
			break;
		}
	w->next = wins;
	wins = w;
	needdraw = 1;
}

static Win *
alertup(void)
{
	Win *w;
	for (w = wins; w; w = w->next)
		if (w->type == W_ALERT)
			return w;
	return NULL;
}

static void
fitonscreen(Win *w)
{
	int right = W - P(DICONW) - P(16);
	if (w->w > W - P(20))
		w->w = W - P(20);
	if (w->h > H - P(20))
		w->h = H - P(20);
	if (w->x + w->w > right && right - w->w > P(10))
		w->x = right - w->w;
	if (w->y + P(TB) > H)
		w->y = H - P(TB) - P(10);
	if (w->x < 0)
		w->x = 0;
	if (w->y < 0)
		w->y = 0;
}

static void
settitle(Win *w)
{
	struct passwd *pw;
	if (w->type == W_TRASH)
		snprintf(w->title, sizeof w->title, "Trash");
	else if (!strcmp(w->path, "/"))
		snprintf(w->title, sizeof w->title, "Platinum HD");
	else if (!strcmp(w->path, home) && (pw = getpwuid(getuid())))
		snprintf(w->title, sizeof w->title, "%s", pw->pw_name);
	else
		snprintf(w->title, sizeof w->title, "%s", basename_of(w->path));
}

static Win *
openfolder(const char *path, Win *from, int trash)
{
	char real[PATH_MAX];
	Win *w;
	Saved *s;
	int type = trash ? W_TRASH : W_FOLDER;

	if (!trash) {
		if (!realpath(path, real))
			return NULL;
	} else
		snprintf(real, sizeof real, "%s", hometrash);
	if ((w = findwin(type, real))) {
		if (w->collapsed)
			w->collapsed = 0;
		tofront(w);
		deskfocus = 0;
		return w;
	}
	w = ecalloc(1, sizeof *w);
	w->type = type;
	w->wd = -1;
	snprintf(w->path, sizeof w->path, "%s", real);
	settitle(w);
	if ((s = findsaved(real)) && s->w > 0) {
		w->x = P(s->x); w->y = P(s->y); w->w = P(s->w); w->h = P(s->h);
		w->view = s->view;
		w->sort = s->sort;
		w->collapsed = s->collapsed;
	} else {
		Win *f = from;
		if (!f)
			for (f = wins; f && !isfolder(f); f = f->next)
				;
		w->x = f ? f->x + P(24) : P(40);
		w->y = f ? f->y + P(24) : P(30);
		/* step on past any window already sitting there */
		for (;;) {
			Win *o;
			for (o = wins; o; o = o->next)
				if (isfolder(o) && o->x == w->x && o->y == w->y)
					break;
			if (!o)
				break;
			w->x += P(24);
			w->y += P(24);
		}
		w->w = P(480);
		w->h = P(330);
		w->view = from ? from->view : V_ICONS;
	}
	if (w->w < P(200))
		w->w = P(200);
	if (w->h < P(120))
		w->h = P(120);
	fitonscreen(w);
	w->next = wins;
	wins = w;
	deskfocus = 0;
	scan(w);
	needdraw = 1;
	return w;
}

static void
closewin(Win *w)
{
	Win **pp;
	if (w->type == W_PROGRESS && w->job)
		w->job->pw = NULL;
	if (isfolder(w)) {
		remember(w, 0);
		if (w->wd >= 0)
			inotify_rm_watch(inofd, w->wd);
	}
	if (rwin == w)
		rwin = NULL;
	if (dwin == w) {
		dwin = NULL;
		drag = D_NONE;
	}
	for (pp = &wins; *pp; pp = &(*pp)->next)
		if (*pp == w) {
			*pp = w->next;
			break;
		}
	freeents(w);
	free(w);
	savestate();
	needdraw = 1;
}

static void
alert(int action, const char *ok, int two, const char *l1, const char *l2, const char *l3)
{
	Win *w = ecalloc(1, sizeof *w);
	int i, mw = 0;
	w->type = W_ALERT;
	w->wd = -1;
	w->action = action;
	w->twobuttons = two;
	snprintf(w->ok, sizeof w->ok, "%s", ok);
	if (l1) snprintf(w->msg[w->nmsg++], 300, "%s", l1);
	if (l2) snprintf(w->msg[w->nmsg++], 300, "%s", l2);
	if (l3) snprintf(w->msg[w->nmsg++], 300, "%s", l3);
	for (i = 0; i < w->nmsg; i++)
		if (textw(i ? flabel : ftitle, w->msg[i]) > mw)
			mw = textw(i ? flabel : ftitle, w->msg[i]);
	w->w = mw + P(110);
	if (w->w < P(360))
		w->w = P(360);
	if (w->w > W - P(40))
		w->w = W - P(40);
	w->h = P(80) + w->nmsg * (ftitle->ascent + ftitle->descent + P(5));
	w->x = (W - w->w) / 2;
	w->y = (H - w->h) / 3;
	w->next = wins;
	wins = w;
	needdraw = 1;
}

/* ------------------------------------------------------------ doing things */

static void sigchld(int s) { (void)s; gotchld = 1; }

static pid_t
run(char *const argv[])
{
	pid_t pid = fork();
	if (pid == 0) {
		if (dpy)
			close(ConnectionNumber(dpy));
		setsid();
		execvp(argv[0], argv);
		_exit(127);
	}
	return pid;
}

/* ------------------------------------------------------------ copying
 *
 * Copies and moves run in a child process, which tells Discovery how far
 * it has got over a pipe:
 *     T <bytes> <items>          the total, worked out first
 *     P <bytes> <items> <name>   done so far, and what it's on
 *     E <message>                it stopped, and why
 *     D                          all done
 * so Discovery keeps drawing, and a progress window can show a bar and a
 * Stop button. A move on one disk is a rename; across disks it's a copy,
 * then the original goes (only once the copy has finished). */

static Job *jobs;

static int cp_fd;
static volatile sig_atomic_t cp_stop;
static const char *cp_dst;    /* the top-level item being made now */

static void cp_onterm(int sig) { (void)sig; cp_stop = 1; }

static void
cp_stopnow(void)
{
	/* stopped: the half-made item goes, so nothing is left half-copied */
	if (cp_dst)
		removeall(cp_dst);
	dprintf(cp_fd, "E Stopped.\n");
	_exit(1);
}
static long long cp_done, cp_total;
static int cp_items, cp_doneitems;
static long cp_last;

static void
cp_report(const char *name, int force)
{
	long t = nowms();
	if (!force && t - cp_last < 80)
		return;
	cp_last = t;
	dprintf(cp_fd, "P %lld %d %s\n", cp_done, cp_doneitems, name ? name : "");
}

static void
cp_fail(const char *what, const char *path)
{
	dprintf(cp_fd, "E %s “%s”: %s\n", what, basename_of(path), strerror(errno));
	_exit(1);
}

static int
cp_count(const char *p, const struct stat *st, int f, struct FTW *ftw)
{
	(void)p; (void)ftw;
	if (f == FTW_F)
		cp_total += st->st_size;
	cp_items++;
	return 0;
}

static void
cp_file(const char *src, const char *dst, struct stat *st)
{
	static char b[1 << 20];
	int in, out;
	ssize_t n;
	int plain = 0;
	struct timespec times[2];

	if ((in = open(src, O_RDONLY | O_CLOEXEC)) < 0)
		cp_fail("Couldn't read", src);
	if ((out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)) < 0)
		cp_fail("Couldn't make", dst);
	for (;;) {
		if (!plain) {
			n = copy_file_range(in, NULL, out, NULL, sizeof b, 0);
			if (n < 0 && (errno == EXDEV || errno == EINVAL || errno == ENOSYS ||
			              errno == EOPNOTSUPP || errno == EBADF)) {
				plain = 1;
				continue;
			}
		} else {
			n = read(in, b, sizeof b);
			if (n > 0) {
				ssize_t o = 0;
				while (o < n) {
					ssize_t k = write(out, b + o, n - o);
					if (k < 0)
						cp_fail("Couldn't write", dst);
					o += k;
				}
			}
		}
		if (n < 0)
			cp_fail("Couldn't copy", src);
		if (n == 0)
			break;
		if (cp_stop) {
			close(out);
			cp_stopnow();
		}
		cp_done += n;
		cp_report(basename_of(src), 0);
	}
	fchmod(out, st->st_mode & 07777);
	times[0] = st->st_atim;
	times[1] = st->st_mtim;
	futimens(out, times);
	close(in);
	if (close(out) < 0)
		cp_fail("Couldn't finish", dst);
}

static void
cp_tree(const char *src, const char *dst)
{
	struct stat st;
	struct timespec times[2];

	if (lstat(src, &st) < 0)
		cp_fail("Couldn't find", src);
	if (S_ISDIR(st.st_mode)) {
		DIR *d;
		struct dirent *de;
		char s2[PATH_MAX], d2[PATH_MAX];
		if (mkdir(dst, 0700) < 0)
			cp_fail("Couldn't make the folder", dst);
		if (!(d = opendir(src)))
			cp_fail("Couldn't open", src);
		while ((de = readdir(d))) {
			if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
				continue;
			if (cp_stop)
				cp_stopnow();
			joinpath(s2, src, de->d_name);
			joinpath(d2, dst, de->d_name);
			cp_tree(s2, d2);
		}
		closedir(d);
		chmod(dst, st.st_mode & 07777);
		times[0] = st.st_atim;
		times[1] = st.st_mtim;
		utimensat(AT_FDCWD, dst, times, 0);
	} else if (S_ISLNK(st.st_mode)) {
		char t[PATH_MAX];
		ssize_t k = readlink(src, t, sizeof t - 1);
		if (k < 0)
			cp_fail("Couldn't read", src);
		t[k] = 0;
		if (symlink(t, dst) < 0)
			cp_fail("Couldn't make", dst);
	} else if (S_ISREG(st.st_mode)) {
		cp_file(src, dst, &st);
	} else if (S_ISFIFO(st.st_mode)) {
		mkfifo(dst, st.st_mode & 07777);
	}
	/* devices and sockets are left behind: they aren't files to copy */
	cp_doneitems++;
	cp_report(basename_of(src), 0);
}

static void
cp_work(char **src, char **dst, int n, int move)
{
	int i;
	for (i = 0; i < n; i++)
		nftw(src[i], cp_count, 32, FTW_PHYS);
	dprintf(cp_fd, "T %lld %d\n", cp_total, cp_items);
	for (i = 0; i < n; i++) {
		if (move && rename(src[i], dst[i]) == 0) {
			long long before = cp_total;
			int bi = cp_items;
			cp_total = 0;
			cp_items = 0;
			nftw(dst[i], cp_count, 32, FTW_PHYS);
			cp_done += cp_total;
			cp_doneitems += cp_items;
			cp_total = before;
			cp_items = bi;
			cp_report(basename_of(src[i]), 1);
			continue;
		}
		if (move && errno != EXDEV)
			cp_fail("Couldn't move", src[i]);
		if (cp_stop)
			cp_stopnow();
		cp_dst = dst[i];
		cp_tree(src[i], dst[i]);
		cp_dst = NULL;
		if (move)
			removeall(src[i]);
	}
	cp_report(NULL, 1);
	dprintf(cp_fd, "D\n");
}

static void
startjob(char **src, char **dst, int n, int move, const char *destdir)
{
	int p[2];
	pid_t pid;
	Job *j;

	if (n <= 0 || pipe(p) < 0)
		return;
	pid = fork();
	if (pid == 0) {
		close(ConnectionNumber(dpy));
		close(p[0]);
		signal(SIGTERM, cp_onterm);
		signal(SIGHUP, SIG_DFL);
		signal(SIGCHLD, SIG_DFL);
		cp_fd = p[1];
		cp_work(src, dst, n, move);
		_exit(0);
	}
	close(p[1]);
	if (pid < 0) {
		close(p[0]);
		return;
	}
	fcntl(p[0], F_SETFL, O_NONBLOCK);
	fcntl(p[0], F_SETFD, FD_CLOEXEC);
	j = ecalloc(1, sizeof *j);
	j->pid = pid;
	j->fd = p[0];
	j->move = move;
	j->start = nowms();
	if (n == 1)
		snprintf(j->what, sizeof j->what, "%s “%s” to “%s”", move ? "Moving" : "Copying",
		         basename_of(src[0]), basename_of(destdir));
	else
		snprintf(j->what, sizeof j->what, "%s %d items to “%s”", move ? "Moving" : "Copying",
		         n, basename_of(destdir));
	j->next = jobs;
	jobs = j;
}

static void
progresswin(Job *j)
{
	Win *w = ecalloc(1, sizeof *w);
	w->type = W_PROGRESS;
	w->wd = -1;
	w->job = j;
	snprintf(w->title, sizeof w->title, "%s", j->move ? "Move" : "Copy");
	w->w = P(420);
	w->h = P(TB) + P(118);
	w->x = (W - w->w) / 2;
	w->y = H / 4;
	{
		/* stack them, so two copies don't hide each other */
		Win *o;
		for (o = wins; o; o = o->next)
			if (o->type == W_PROGRESS && o->y == w->y)
				w->y += w->h + P(10);
	}
	j->pw = w;
	w->next = wins;
	wins = w;
	needdraw = 1;
}

static void closewin(Win *w);
static void alert(int action, const char *ok, int two, const char *l1, const char *l2, const char *l3);

static void
jobread(Job *j)
{
	ssize_t n = read(j->fd, j->rb + j->rl, sizeof j->rb - j->rl - 1);
	char *line, *nl;
	Job **pp;

	if (n > 0) {
		j->rl += n;
		j->rb[j->rl] = 0;
		line = j->rb;
		while ((nl = strchr(line, '\n'))) {
			*nl = 0;
			if (line[0] == 'T')
				sscanf(line + 2, "%lld %d", &j->total, &j->items);
			else if (line[0] == 'P') {
				int off = 0;
				if (sscanf(line + 2, "%lld %d %n", &j->done, &j->doneitems, &off) >= 2 && off)
					snprintf(j->cur, sizeof j->cur, "%s", line + 2 + off);
			} else if (line[0] == 'E')
				snprintf(j->err, sizeof j->err, "%s", line + 2);
			line = nl + 1;
		}
		j->rl -= line - j->rb;
		memmove(j->rb, line, j->rl);
		needdraw = 1;
		return;
	}
	if (n < 0 && errno == EAGAIN)
		return;
	/* the child has finished */
	close(j->fd);
	if (j->pid > 0)
		waitpid(j->pid, NULL, 0);
	for (pp = &jobs; *pp; pp = &(*pp)->next)
		if (*pp == j) {
			*pp = j->next;
			break;
		}
	if (j->pw)
		closewin(j->pw);
	if (j->err[0] && !j->stopped)
		alert(A_NONE, "OK", 0, j->move ? "The move stopped part-way." : "The copy stopped part-way.",
		      j->err, NULL);
	free(j);
	needdraw = 1;
}

static Rect
stopbutton(Win *w)
{
	return (Rect){ w->x + w->w - P(96), w->y + w->h - P(36), P(80), P(22) };
}

static void
drawprogress(Win *w, Parts *pt)
{
	Job *j = w->job;
	int y = pt->title.y + pt->title.h + P(10), lh = ftitle->ascent + ftitle->descent;
	int bx = w->x + P(16), bw = w->w - P(32), bh = P(12), fillw;
	char s[300];

	fill(w->x + S, pt->title.y + pt->title.h, w->w - 2 * S, w->h - pt->title.h - 2 * S, c_face);
	if (!j)
		return;
	text(ftitle, bx, y + ftitle->ascent, j->what, c_black, bw);
	y += lh + P(6);
	if (j->items)
		snprintf(s, sizeof s, "Items remaining to be %s: %d", j->move ? "moved" : "copied",
		         j->items - j->doneitems > 0 ? j->items - j->doneitems : 0);
	else
		snprintf(s, sizeof s, "Counting…");
	text(flabel, bx, y + flabel->ascent, s, c_black, bw);
	y += lh + P(6);
	/* the bar: sunken, filled with the highlight colour as it goes */
	fill(bx, y, bw, bh, c_content);
	bevel(bx, y, bw, bh, c_shadow, c_light);
	frame(bx + S, y + S, bw - 2 * S, bh - 2 * S, c_dark);
	fillw = j->total > 0 ? (int)((bw - 4 * S) * (double)j->done / j->total) : 0;
	if (fillw > bw - 4 * S)
		fillw = bw - 4 * S;
	fill(bx + 2 * S, y + 2 * S, fillw, bh - 4 * S, c_bar);
	fill(bx + 2 * S, y + 2 * S, fillw, S, c_barlight);
	y += bh + P(8);
	if (j->cur[0]) {
		snprintf(s, sizeof s, "%s: %s", j->move ? "Moving" : "Copying", j->cur);
		text(flabel, bx, y + flabel->ascent, s, c_dim, bw - P(100));
	}
	drawbutton(stopbutton(w), j->stopped ? "Stopping" : "Stop", 0);
}

/* ------------------------------------------------------------ the clipboard and URIs */

static void
touri(const char *path, char *out, size_t n)
{
	char enc[PATH_MAX * 3];
	pctencode(path, enc, sizeof enc);
	snprintf(out, n, "file://%s", enc);
}

/* a file:// URI back to a path; 0 if it isn't one */
static int
frompathuri(const char *u, char *out)
{
	const char *p;
	if (strncmp(u, "file://", 7))
		return 0;
	p = u + 7;
	if (*p != '/') {           /* file://host/path */
		p = strchr(p, '/');
		if (!p)
			return 0;
	}
	pctdecode(p, out, PATH_MAX);
	return out[0] == '/';
}

static int nsel(Win *w);

static void
setclipboard(char **paths, int n, int cut)
{
	int i;
	for (i = 0; i < nclip; i++)
		free(clip[i]);
	free(clip);
	clip = ecalloc(n ? n : 1, sizeof *clip);
	for (i = 0; i < n; i++)
		clip[i] = xstrdup(paths[i]);
	nclip = n;
	clipcut = cut;
	XSetSelectionOwner(dpy, a_clipboard, nclip ? win : None, lasttime);
}

static void
copysel(Win *w, int cut)
{
	char *paths[4096];
	int i, n = 0;
	if (!w || !isfolder(w) || !nsel(w))
		return;
	if (cut && w->type == W_TRASH)
		cut = 0;
	for (i = 0; i < w->n && n < 4096; i++)
		if (w->e[i].sel)
			paths[n++] = w->e[i].real;
	setclipboard(paths, n, cut);
}

/* the data another program asked for, for the clipboard or a drag */
static void
selrequest(XSelectionRequestEvent *r)
{
	XEvent ev;
	char **paths = r->selection == a_clipboard ? clip : dragged;
	int n = r->selection == a_clipboard ? nclip : ndragged, i;
	Atom prop = r->property ? r->property : r->target;
	size_t cap = 256, len = 0;
	char *buf = malloc(cap), line[PATH_MAX * 3 + 16];

	memset(&ev, 0, sizeof ev);
	ev.xselection.type = SelectionNotify;
	ev.xselection.requestor = r->requestor;
	ev.xselection.selection = r->selection;
	ev.xselection.target = r->target;
	ev.xselection.time = r->time;
	ev.xselection.property = None;
	if (r->target == a_targets) {
		Atom t[] = { a_targets, a_urilist, a_gnomefiles, utf8, a_textplain, XA_STRING };
		XChangeProperty(dpy, r->requestor, prop, XA_ATOM, 32, PropModeReplace,
		                (unsigned char *)t, LEN(t));
		ev.xselection.property = prop;
	} else if (r->target == a_urilist || r->target == a_gnomefiles || r->target == utf8 ||
	           r->target == a_textplain || r->target == XA_STRING) {
		buf[0] = 0;
		if (r->target == a_gnomefiles)
			len = snprintf(buf, cap, "%s", r->selection == a_clipboard && clipcut ? "cut" : "copy");
		for (i = 0; i < n; i++) {
			int k;
			if (r->target == a_urilist || r->target == a_gnomefiles) {
				char u[PATH_MAX * 3 + 8];
				touri(paths[i], u, sizeof u);
				k = snprintf(line, sizeof line, "%s%s%s", r->target == a_gnomefiles ? "\n" : "",
				             u, r->target == a_urilist ? "\r\n" : "");
			} else
				k = snprintf(line, sizeof line, "%s%s", i ? "\n" : "", paths[i]);
			while (len + k + 1 > cap)
				buf = realloc(buf, cap *= 2);
			memcpy(buf + len, line, k + 1);
			len += k;
		}
		XChangeProperty(dpy, r->requestor, prop, r->target == XA_STRING ? XA_STRING : r->target,
		                8, PropModeReplace, (unsigned char *)buf, len);
		ev.xselection.property = prop;
	}
	free(buf);
	XSendEvent(dpy, r->requestor, False, NoEventMask, &ev);
}

/* paths into a folder: copy (or, after Cut, move) them there. A copy into
 * the folder it came from gets " copy" on its name, as the Finder's did. */
static void
pastepaths(char **paths, int n, int cut, const char *dest)
{
	char *src[4096], *dst[4096], to[PATH_MAX], par[PATH_MAX];
	int i, k, m = 0;
	struct stat ds;

	if (stat(dest, &ds) < 0 || !S_ISDIR(ds.st_mode))
		return;
	for (i = 0; i < n && m < 4096; i++) {
		const char *name = basename_of(paths[i]);
		size_t l = strlen(paths[i]);
		if (!exists(paths[i]))
			continue;
		if (!strncmp(dest, paths[i], l) && (dest[l] == '/' || !dest[l])) {
			char msg[400];
			snprintf(msg, sizeof msg, "“%s” can't go inside itself.", name);
			alert(A_NONE, "OK", 0, msg, NULL, NULL);
			goto out;
		}
		parent_of(paths[i], par);
		joinpath(to, dest, name);
		if (exists(to)) {
			if (cut && !strcmp(par, dest))
				continue;  /* cut and pasted where it already is */
			if (!cut && !strcmp(par, dest)) {
				for (k = 1; k < 1000; k++) {
					char nm[NAME_MAX + 16];
					if (k == 1)
						snprintf(nm, sizeof nm, "%s copy", name);
					else
						snprintf(nm, sizeof nm, "%s copy %d", name, k);
					joinpath(to, dest, nm);
					if (!exists(to))
						break;
				}
			} else {
				char m1[400], m2[400];
				snprintf(m1, sizeof m1, "There's already an item called “%s”", name);
				snprintf(m2, sizeof m2, "in “%s”. Nothing was %s.", basename_of(dest),
				         cut ? "moved" : "copied");
				alert(A_NONE, "OK", 0, m1, m2, "Rename one of them first.");
				goto out;
			}
		}
		src[m] = xstrdup(paths[i]);
		dst[m] = xstrdup(to);
		m++;
	}
	startjob(src, dst, m, cut, dest);
	if (cut && clip && nclip && paths == clip)
		setclipboard(NULL, 0, 0);
out:
	for (i = 0; i < m; i++) {
		free(src[i]);
		free(dst[i]);
	}
}

static void
pastehere(Win *w)
{
	if (!w || w->type != W_FOLDER)
		return;
	if (XGetSelectionOwner(dpy, a_clipboard) == win) {
		pastepaths(clip, nclip, clipcut, w->path);
		return;
	}
	/* another program's: GTK's file list first, plain URIs if not */
	snprintf(pastedest, sizeof pastedest, "%s", w->path);
	pastestage = 1;
	XConvertSelection(dpy, a_clipboard, a_gnomefiles, a_prop, win, lasttime);
}

/* "copy\nfile:///a\nfile:///b", or text/uri-list lines */
static int
parseuris(char *data, char **out, int max, int *cut, int **isweb)
{
	char *line, *save = NULL;
	int n = 0;
	static int web[4096];
	*cut = 0;
	*isweb = web;
	for (line = strtok_r(data, "\r\n", &save); line && n < max; line = strtok_r(NULL, "\r\n", &save)) {
		char p[PATH_MAX];
		if (!strcmp(line, "cut")) {
			*cut = 1;
			continue;
		}
		if (!strcmp(line, "copy") || line[0] == '#' || !line[0])
			continue;
		if (frompathuri(line, p)) {
			web[n] = 0;
			out[n++] = xstrdup(p);
		} else if (!strncmp(line, "http://", 7) || !strncmp(line, "https://", 8)) {
			web[n] = 1;
			out[n++] = xstrdup(line);
		} else if (line[0] == '/') {
			web[n] = 0;
			out[n++] = xstrdup(line);
		}
	}
	return n;
}

/* a picture or page dragged out of Firefox: fetch it into the folder */
static void
download(const char *url, const char *dest)
{
	char name[NAME_MAX + 1], to[PATH_MAX], u[PATH_MAX];
	char *q, *base;
	int k;
	snprintf(u, sizeof u, "%s", url);
	if ((q = strpbrk(u, "?#")))
		*q = 0;
	base = strrchr(u, '/');
	pctdecode(base && base[1] ? base + 1 : "download", name, sizeof name);
	if (!name[0] || strchr(name, '/'))
		snprintf(name, sizeof name, "download");
	joinpath(to, dest, name);
	for (k = 2; exists(to) && k < 1000; k++) {
		char nm[NAME_MAX + 16];
		snprintf(nm, sizeof nm, "%s %d", name, k);
		joinpath(to, dest, nm);
	}
	{
		char *argv[] = { "curl", "-fsSL", "-o", to, (char *)url, NULL };
		run(argv);
	}
}

/* ------------------------------------------------------------ drag and drop between programs (XDND) */

static void
xdndsend(Window to, Atom type, long l1, long l2, long l3, long l4)
{
	XEvent ev;
	memset(&ev, 0, sizeof ev);
	ev.xclient.type = ClientMessage;
	ev.xclient.window = to;
	ev.xclient.message_type = type;
	ev.xclient.format = 32;
	ev.xclient.data.l[0] = win;
	ev.xclient.data.l[1] = l1;
	ev.xclient.data.l[2] = l2;
	ev.xclient.data.l[3] = l3;
	ev.xclient.data.l[4] = l4;
	XSendEvent(dpy, to, False, NoEventMask, &ev);
}

static void findtarget(int x, int y);

/* the folder (or the Trash) a drop at x,y on this card would go to */
static int
xdndtarget(int x, int y, char *dest)
{
	Win *keep = dwin;
	dwin = NULL;
	findtarget(x, y);
	dwin = keep;
	if (tdicon >= 0) {
		if (dicons[tdicon].istrash)
			return 2;
		snprintf(dest, PATH_MAX, "%s", dicons[tdicon].path);
		return 1;
	}
	if (!twin || alertup())
		return 0;
	if (twin->type == W_TRASH)
		return 2;
	if (tent >= 0)
		snprintf(dest, PATH_MAX, "%s", twin->e[tent].real);
	else
		snprintf(dest, PATH_MAX, "%s", twin->path);
	return 1;
}

static void
xdndclear(void)
{
	xsrc = 0;
	twin = NULL;
	tent = tdicon = -1;
	needdraw = 1;
}

/* messages from a program dragging something over Discovery */
static void
xdndincoming(XClientMessageEvent *cme)
{
	Window src = (Window)cme->data.l[0];
	if (cme->message_type == xdndenter) {
		Atom types[64];
		int n = 0, i;
		xsrc = src;
		xhasuri = 0;
		xtype = None;
		if (cme->data.l[1] & 1) {
			Atom t;
			int f;
			unsigned long cnt, after;
			unsigned char *d = NULL;
			if (XGetWindowProperty(dpy, src, xdndtypelist, 0, 64, False, XA_ATOM, &t, &f, &cnt,
			                       &after, &d) == Success && d) {
				for (i = 0; i < (int)cnt && n < 64; i++)
					types[n++] = ((Atom *)d)[i];
				XFree(d);
			}
		} else
			for (i = 2; i < 5; i++)
				if (cme->data.l[i])
					types[n++] = cme->data.l[i];
		for (i = 0; i < n; i++)
			if (types[i] == a_urilist) {
				xhasuri = 1;
				xtype = a_urilist;
			}
	} else if (cme->message_type == xdndposition) {
		int rx = (cme->data.l[2] >> 16) & 0xffff, ry = cme->data.l[2] & 0xffff, x, y, t;
		Window child;
		XTranslateCoordinates(dpy, root, win, rx, ry, &x, &y, &child);
		xsrc = src;
		t = xhasuri ? xdndtarget(x, y, xdest) : 0;
		xaccept = t != 0;
		xtotrash = t == 2;
		xaction = xtotrash ? xdndmove : (Atom)cme->data.l[4] == xdndmove ? xdndmove : xdndcopy;
		xdndsend(src, xdndstatus, (xaccept ? 1 : 0) | 2, 0, 0, xaccept ? (long)xaction : 0);
		needdraw = 1;
	} else if (cme->message_type == xdndleave) {
		xdndclear();
	} else if (cme->message_type == xdnddrop) {
		if (!xaccept) {
			xdndsend(src, xdndfinished, 0, 0, 0, 0);
			xdndclear();
			return;
		}
		XConvertSelection(dpy, xdndselection, xtype, a_dndprop, win,
		                  (Time)cme->data.l[2]);
	} else if (cme->message_type == xdndstatus && (Window)cme->data.l[0] == xcur) {
		/* the answer from a program Discovery is dragging over */
		xcuraccept = cme->data.l[1] & 1;
		xcuraction = cme->data.l[4];
	}
}

static unsigned char *
getprop(Atom prop, unsigned long *len)
{
	Atom t;
	int f;
	unsigned long after;
	unsigned char *d = NULL;
	if (XGetWindowProperty(dpy, win, prop, 0, 16 << 20, True, AnyPropertyType, &t, &f, len,
	                       &after, &d) != Success)
		return NULL;
	return d;
}

static void
selnotify(XSelectionEvent *ev)
{
	char *paths[4096];
	int n, i, cut, *web;
	unsigned long len;
	unsigned char *d;

	if (ev->selection == a_clipboard && pastestage) {
		if (ev->property == None) {
			if (pastestage == 1) {
				pastestage = 2;
				XConvertSelection(dpy, a_clipboard, a_urilist, a_prop, win, lasttime);
			} else {
				pastestage = 0;
				alert(A_NONE, "OK", 0, "There's nothing to paste.",
				      "Copy some files first, here or in another program.", NULL);
			}
			return;
		}
		pastestage = 0;
		if (!(d = getprop(a_prop, &len)))
			return;
		n = parseuris((char *)d, paths, 4096, &cut, &web);
		XFree(d);
		if (!n)
			alert(A_NONE, "OK", 0, "The clipboard has no files on it.", NULL, NULL);
		{
			char *files[4096];
			int m = 0;
			for (i = 0; i < n; i++)
				if (!web[i])
					files[m++] = paths[i];
			pastepaths(files, m, cut, pastedest);
		}
		for (i = 0; i < n; i++)
			free(paths[i]);
		return;
	}
	if (ev->selection == xdndselection) {
		Window src = xsrc;
		int done = 0;
		if (ev->property != None && (d = getprop(a_dndprop, &len))) {
			n = parseuris((char *)d, paths, 4096, &cut, &web);
			XFree(d);
			if (xtotrash) {
				for (i = 0; i < n; i++)
					if (!web[i] && movetotrash(paths[i]) == 0)
						done = 1;
			} else {
				char *files[4096];
				int m = 0;
				for (i = 0; i < n; i++) {
					if (web[i])
						download(paths[i], xdest);
					else
						files[m++] = paths[i];
				}
				pastepaths(files, m, xaction == xdndmove, xdest);
				done = n > 0;
			}
			for (i = 0; i < n; i++)
				free(paths[i]);
		}
		if (src)
			xdndsend(src, xdndfinished, done, done ? (long)xaction : 0, 0, 0);
		xdndclear();
	}
}

/* Discovery dragging out: the XDND-aware window under the pointer, if any */
static Window
xdndwindowat(int rx, int ry, int *version)
{
	Window w = root, child, r;
	int depth, x, y;
	for (depth = 0; depth < 8; depth++) {
		Atom t;
		int f;
		unsigned long n, after;
		unsigned char *d = NULL;
		if (!XTranslateCoordinates(dpy, root, w, rx, ry, &x, &y, &child))
			return None;
		if (w != root && XGetWindowProperty(dpy, w, xdndaware, 0, 1, False, XA_ATOM, &t, &f,
		                                    &n, &after, &d) == Success && d && n) {
			*version = (int)*(Atom *)d;
			XFree(d);
			return w;
		}
		if (d)
			XFree(d);
		if (!child)
			return None;
		w = child;
	}
	(void)r;
	return None;
}

static void
dragout(int rx, int ry, int alt)
{
	int v = 0;
	Window t = xdndwindowat(rx, ry, &v);
	if (t == win)
		t = None;
	if (t != xcur) {
		if (xcur)
			xdndsend(xcur, xdndleave, 0, 0, 0, 0);
		xcur = t;
		xcuraccept = 0;
		if (xcur)
			xdndsend(xcur, xdndenter, (long)(v < 5 ? v : 5) << 24, a_urilist, a_gnomefiles, utf8);
	}
	if (xcur)
		xdndsend(xcur, xdndposition, 0, (rx << 16) | (ry & 0xffff), lasttime,
		         alt ? xdndmove : xdndcopy);
}

static void
startdragout(Win *w)
{
	int i;
	Window child;
	for (i = 0; i < ndragged; i++)
		free(dragged[i]);
	free(dragged);
	dragged = ecalloc(w->n ? w->n : 1, sizeof *dragged);
	ndragged = 0;
	for (i = 0; i < w->n; i++)
		if (w->e[i].sel)
			dragged[ndragged++] = xstrdup(w->e[i].real);
	XSetSelectionOwner(dpy, xdndselection, win, lasttime);
	XTranslateCoordinates(dpy, win, root, 0, 0, &originx, &originy, &child);
	/* the grab is on the root window, so it lasts if the card is hidden
	 * (dragging over the menu bar flips to the other cards) */
	grabbed = XGrabPointer(dpy, root, False, ButtonReleaseMask | PointerMotionMask,
	                       GrabModeAsync, GrabModeAsync, None, None, lasttime) == GrabSuccess;
	xcur = None;
}

static void
openitem(Win *w, int i)
{
	Ent *e = &w->e[i];
	if (e->isdir) {
		openfolder(e->real, w, 0);
		return;
	}
	if (w->type == W_TRASH) {
		alert(A_NONE, "OK", 0, "That's in the Trash.",
		      "Drag it out of the Trash, or use Put Away, to open it.", NULL);
		return;
	}
	{
		char *argv[] = { (char *)opencmd, e->real, NULL };
		run(argv);
	}
}

static Win *
selwin(void)
{
	Win *w = wins;
	if (deskfocus || !w || !isfolder(w))
		return NULL;
	return w;
}

static int
nsel(Win *w)
{
	int i, n = 0;
	for (i = 0; w && i < w->n; i++)
		n += w->e[i].sel;
	return n;
}

static void
selectnone(Win *w)
{
	int i;
	for (i = 0; w && i < w->n; i++)
		w->e[i].sel = 0;
}

static void
deskselectnone(void)
{
	int i;
	for (i = 0; i < ndicons; i++)
		dicons[i].sel = 0;
}

static void
startrename(Win *w, int i)
{
	if (!w || i < 0 || w->type == W_TRASH)
		return;
	rwin = w;
	rent = i;
	snprintf(rbuf, sizeof rbuf, "%s", w->e[i].name);
	rcur = strlen(rbuf);
	rall = 1;
	showitem(w, i);
	needdraw = 1;
}

static void
finishrename(int commit)
{
	char from[PATH_MAX], to[PATH_MAX];
	Win *w = rwin;
	rwin = NULL;
	needdraw = 1;
	if (!commit || !w || rent >= w->n || !strcmp(rbuf, w->e[rent].name) || !rbuf[0])
		return;
	if (strchr(rbuf, '/')) {
		alert(A_NONE, "OK", 0, "A name can't contain a slash (/).", NULL, NULL);
		return;
	}
	if (!strcmp(rbuf, ".") || !strcmp(rbuf, "..")) {
		alert(A_NONE, "OK", 0, "That name is taken by the system.", NULL, NULL);
		return;
	}
	joinpath(from, w->path, w->e[rent].name);
	joinpath(to, w->path, rbuf);
	if (exists(to)) {
		char m[400];
		snprintf(m, sizeof m, "There's already an item called “%s” here.", rbuf);
		alert(A_NONE, "OK", 0, m, "Choose a different name.", NULL);
		return;
	}
	if (rename(from, to) < 0) {
		alert(A_NONE, "OK", 0, "That item couldn't be renamed.", strerror(errno), NULL);
		return;
	}
	free(w->e[rent].name);
	w->e[rent].name = xstrdup(rbuf);
	scan(w);
}

static void
newfolder(Win *w)
{
	char p[PATH_MAX], name[NAME_MAX];
	int i, k;
	if (!w || w->type != W_FOLDER)
		return;
	for (k = 1; k < 1000; k++) {
		if (k == 1)
			snprintf(name, sizeof name, "untitled folder");
		else
			snprintf(name, sizeof name, "untitled folder %d", k);
		joinpath(p, w->path, name);
		if (mkdir(p, 0755) == 0)
			break;
		if (errno != EEXIST) {
			alert(A_NONE, "OK", 0, "A new folder couldn't be made here.", strerror(errno), NULL);
			return;
		}
	}
	scan(w);
	selectnone(w);
	for (i = 0; i < w->n; i++)
		if (!strcmp(w->e[i].name, name)) {
			w->e[i].sel = 1;
			startrename(w, i);
		}
}

static void
trashselected(Win *w)
{
	int i, failed = 0;
	if (!w || w->type != W_FOLDER || !nsel(w))
		return;
	for (i = 0; i < w->n; i++)
		if (w->e[i].sel && movetotrash(w->e[i].real) < 0)
			failed++;
	if (failed)
		alert(A_NONE, "OK", 0, "Some items couldn't be moved to the Trash.",
		      "You may not have permission to change this folder.", NULL);
	scan(w);
	{
		Win *t = findwin(W_TRASH, NULL);
		if (t)
			scan(t);
	}
}

static void
putaway(Win *w)
{
	int i;
	char par[PATH_MAX];
	if (!w || w->type != W_TRASH)
		return;
	for (i = 0; i < w->n; i++) {
		Ent *e = &w->e[i];
		if (!e->sel)
			continue;
		if (!e->orig) {
			alert(A_NONE, "OK", 0, "Discovery doesn't know where that came from.",
			      "Drag it to where you'd like it.", NULL);
			continue;
		}
		if (exists(e->orig)) {
			char m[400];
			snprintf(m, sizeof m, "Something called “%s” is back where that was.",
			         basename_of(e->orig));
			alert(A_NONE, "OK", 0, m, "Drag it out of the Trash instead.", NULL);
			continue;
		}
		parent_of(e->orig, par);
		mkdirs(par, 0755);
		if (rename(e->real, e->orig) == 0 && e->info)
			unlink(e->info);
	}
	scan(w);
}

static void
duplicate(Win *w)
{
	char *argv[1];
	char dst[PATH_MAX];
	int i;
	if (!w || w->type != W_FOLDER)
		return;
	for (i = 0; i < w->n; i++) {
		int k;
		if (!w->e[i].sel)
			continue;
		for (k = 1; k < 1000; k++) {
			char name[NAME_MAX + 16];
			if (k == 1)
				snprintf(name, sizeof name, "%s copy", w->e[i].name);
			else
				snprintf(name, sizeof name, "%s copy %d", w->e[i].name, k);
			joinpath(dst, w->path, name);
			if (!exists(dst))
				break;
		}
		{
			char *sv[1] = { w->e[i].real }, *dv[1] = { dst };
			startjob(sv, dv, 1, 0, w->path);
		}
	}
	(void)argv;
	needdraw = 1;
}

static off_t dusum;
static long ducount;

static int
duone(const char *p, const struct stat *sb, int f, struct FTW *ftw)
{
	(void)p; (void)ftw;
	if (f == FTW_F)
		dusum += sb->st_size;
	return ++ducount > 500000;
}

static void
getinfo(Win *from, int i)
{
	Ent *e;
	Win *w;
	char s[300], par[PATH_MAX];
	struct stat st;
	struct passwd *pw;
	int n = 0;

	if (!from || i < 0)
		return;
	e = &from->e[i];
	w = ecalloc(1, sizeof *w);
	w->type = W_INFO;
	w->wd = -1;
	snprintf(w->title, sizeof w->title, "%s Info", e->name);
	snprintf(w->path, sizeof w->path, "%s", e->real);
	w->bigicon = e->icon;
	snprintf(w->lines[n][0], 300, "Name:");
	snprintf(w->lines[n++][1], 300, "%s", e->name);
	snprintf(w->lines[n][0], 300, "Kind:");
	snprintf(w->lines[n++][1], 300, "%s", e->kind);
	lstat(e->real, &st);
	snprintf(w->lines[n][0], 300, "Size:");
	if (e->isdir) {
		/* count it now; a big folder takes a moment */
		dusum = 0;
		ducount = 0;
		nftw(e->real, duone, 32, FTW_PHYS);
		human(dusum, s, sizeof s);
		snprintf(w->lines[n++][1], 300, "%s in %ld item%s%s", s, ducount - 1,
		         ducount - 1 == 1 ? "" : "s", ducount > 500000 ? " (and more)" : "");
	} else {
		human(e->size, s, sizeof s);
		if (e->size >= 1024)
			snprintf(w->lines[n++][1], 300, "%s (%lld bytes)", s, (long long)e->size);
		else
			snprintf(w->lines[n++][1], 300, "%s", s);
	}
	parent_of(e->real, par);
	if (from->type == W_TRASH && e->orig) {
		snprintf(w->lines[n][0], 300, "Came from:");
		parent_of(e->orig, par);
	} else
		snprintf(w->lines[n][0], 300, "Where:");
	snprintf(w->lines[n++][1], 300, "%s", par);
	when(e->mtime, s, sizeof s);
	snprintf(w->lines[n][0], 300, "Modified:");
	snprintf(w->lines[n++][1], 300, "%s", s);
	snprintf(w->lines[n][0], 300, "Owner:");
	snprintf(w->lines[n++][1], 300, "%s", (pw = getpwuid(st.st_uid)) ? pw->pw_name : "?");
	{
		char m[11] = "----------";
		const char *r = "rwxrwxrwx";
		int k;
		m[0] = S_ISDIR(st.st_mode) ? 'd' : S_ISLNK(st.st_mode) ? 'l' : '-';
		for (k = 0; k < 9; k++)
			if (st.st_mode & (0400 >> k))
				m[k + 1] = r[k];
		snprintf(w->lines[n][0], 300, "Permissions:");
		snprintf(w->lines[n++][1], 300, "%s", m);
	}
	if (e->islink) {
		char t[PATH_MAX];
		ssize_t k = readlink(e->real, t, sizeof t - 1);
		if (k > 0) {
			t[k] = 0;
			snprintf(w->lines[n][0], 300, "Original:");
			snprintf(w->lines[n++][1], 300, "%s", t);
		}
	}
	w->nlines = n;
	w->w = P(340);
	w->h = P(TB) + P(ICON) + P(44) + (n - 1) * (ftitle->ascent + ftitle->descent + P(4));
	w->x = from->x + P(40);
	w->y = from->y + P(40);
	fitonscreen(w);
	w->next = wins;
	wins = w;
	needdraw = 1;
}

/* the path dropped items go to, or "" for none */
static int
droptarget(char *out)
{
	if (tdicon >= 0) {
		if (dicons[tdicon].istrash)
			return 2;
		snprintf(out, PATH_MAX, "%s", dicons[tdicon].path);
		return 1;
	}
	if (!twin)
		return 0;
	if (twin->type == W_TRASH)
		return 2;
	if (tent >= 0)
		snprintf(out, PATH_MAX, "%s", twin->e[tent].real);
	else
		snprintf(out, PATH_MAX, "%s", twin->path);
	return 1;
}

static void
drop(int copy)
{
	char dest[PATH_MAX], to[PATH_MAX];
	char *argv[4100], *dsts[4100];
	int t = droptarget(dest), i, n = 0;
	struct stat ds, ss;
	Win *src = dwin;

	if (!t || !src)
		return;
	if (t == 2) {
		if (src->type == W_FOLDER)
			trashselected(src);
		return;
	}
	if (src->type == W_TRASH) {
		/* dragging out of the Trash: a move, and its info file goes */
		for (i = 0; i < src->n; i++) {
			Ent *e = &src->e[i];
			if (!e->sel)
				continue;
			joinpath(to, dest, e->name);
			if (exists(to)) {
				char m[400];
				snprintf(m, sizeof m, "There's already an item called “%s” there.", e->name);
				alert(A_NONE, "OK", 0, m, NULL, NULL);
				continue;
			}
			if (rename(e->real, to) == 0 && e->info)
				unlink(e->info);
		}
		scan(src);
		return;
	}
	if (stat(dest, &ds) < 0 || !S_ISDIR(ds.st_mode))
		return;
	/* check them all first: nothing moves if anything would clash */
	for (i = 0; i < src->n; i++) {
		Ent *e = &src->e[i];
		size_t l = strlen(e->real);
		if (!e->sel)
			continue;
		if (!strcmp(dest, src->path))
			return;  /* dropped where they already are */
		if (!strncmp(dest, e->real, l) && (dest[l] == '/' || !dest[l])) {
			char m[400];
			snprintf(m, sizeof m, "“%s” can't go inside itself.", e->name);
			alert(A_NONE, "OK", 0, m, NULL, NULL);
			return;
		}
		joinpath(to, dest, e->name);
		if (exists(to)) {
			char m[400], m2[400];
			snprintf(m, sizeof m, "There's already an item called “%s”", e->name);
			snprintf(m2, sizeof m2, "in “%s”. Nothing was moved.", basename_of(dest));
			alert(A_NONE, "OK", 0, m, m2, "Rename one of them first.");
			return;
		}
	}
	for (i = 0; i < src->n && n < 4096; i++) {
		Ent *e = &src->e[i];
		if (!e->sel)
			continue;
		/* on the same disk, a move is a rename; another disk gets a copy,
		 * as the Finder did (and Alt asks for a copy anywhere) */
		if (!copy && lstat(e->real, &ss) == 0 && ss.st_dev == ds.st_dev) {
			joinpath(to, dest, e->name);
			if (rename(e->real, to) < 0)
				alert(A_NONE, "OK", 0, "That couldn't be moved.", strerror(errno), NULL);
			continue;
		}
		argv[n] = e->real;
		joinpath(to, dest, e->name);
		dsts[n] = xstrdup(to);
		n++;
	}
	if (n > 0)
		startjob(argv, dsts, n, 0, dest);
	for (i = 0; i < n; i++)
		free(dsts[i]);
	scan(src);
	if (twin && twin != src && isfolder(twin))
		scan(twin);
}

/* ------------------------------------------------------------ the desktop */

static void
layoutdesk(void)
{
	FILE *f;
	char line[1024], mp[PATH_MAX];
	int n = 0, i;

	snprintf(dicons[n].label, 64, "Platinum HD");
	snprintf(dicons[n].path, PATH_MAX, "/");
	dicons[n++].icon = iconof("drive-harddisk-system", 32);
	snprintf(dicons[n].label, 64, "Home");
	snprintf(dicons[n].path, PATH_MAX, "%s", home);
	dicons[n++].icon = iconof("user-home", 32);
	if ((f = fopen("/proc/self/mounts", "r"))) {
		while (n < MAXDICONS - 1 && fgets(line, sizeof line, f)) {
			if (sscanf(line, "%*s %4095s", mp) != 1)
				continue;
			if (strncmp(mp, "/media/", 7) && strncmp(mp, "/run/media/", 11))
				continue;
			snprintf(dicons[n].label, 64, "%s", basename_of(mp));
			snprintf(dicons[n].path, PATH_MAX, "%s", mp);
			dicons[n].istrash = 0;
			dicons[n++].icon = iconof("drive-removable-media", 32);
		}
		fclose(f);
	}
	for (i = 0; i < n; i++) {
		dicons[i].x = W - P(DICONW) - P(10);
		dicons[i].y = P(12) + i * P(72);
		dicons[i].istrash = 0;
	}
	snprintf(dicons[n].label, 64, "Trash");
	dicons[n].path[0] = 0;
	dicons[n].istrash = 1;
	dicons[n].x = W - P(DICONW) - P(10);
	dicons[n].y = H - P(ICON) - P(36);
	n++;
	for (i = n; i < ndicons; i++)
		dicons[i].sel = 0;
	ndicons = n;
}

static int
diconat(int x, int y)
{
	int i;
	for (i = 0; i < ndicons; i++) {
		Rect r = { dicons[i].x, dicons[i].y, P(DICONW), P(ICON) + P(6) + flabel->ascent + flabel->descent };
		if (inrect(r, x, y))
			return i;
	}
	return -1;
}

static void
opendicon(int i)
{
	if (dicons[i].istrash)
		openfolder(NULL, NULL, 1);
	else
		openfolder(dicons[i].path, NULL, 0);
}

/* ------------------------------------------------------------ the menu */

static void
menuadd(const char *label, int act)
{
	if (menu.n < 16) {
		snprintf(menu.label[menu.n], 48, "%s", label);
		menu.act[menu.n++] = act;
	}
}

static void
openmenu(int x, int y, Win *w, int item)
{
	int i, mw = 0, rh = ftitle->ascent + ftitle->descent + P(6);
	memset(&menu, 0, sizeof menu);
	menu.hover = -1;
	menu.open = 1;
	menu.x = x;
	menu.y = y;
	if (w && item >= 0) {
		menuadd("Open", M_OPEN);
		menuadd("Get Info", M_INFO);
		if (w->type == W_TRASH)
			menuadd("Put Away", M_PUTAWAY);
		else {
			menuadd("Rename", M_RENAME);
			menuadd("Duplicate", M_DUP);
			menuadd("Copy", M_COPY);
			menuadd("Cut", M_CUT);
			if (nsel(w) == 1 && (!strncmp(w->e[item].kind, "PNG", 3) ||
			                     !strncmp(w->e[item].kind, "JPEG", 4)))
				menuadd("Use as Desktop Picture", M_DESKPIC);
			menuadd("-", 0);
			menuadd("Move to Trash", M_TRASH);
		}
	} else if (w) {
		if (w->type == W_FOLDER) {
			menuadd("New Folder", M_NEWFOLDER);
			menuadd("Paste", M_PASTE);
		}
		menuadd(w->view == V_ICONS ? "View as List" : "View as Icons",
		        w->view == V_ICONS ? M_LIST : M_ICONS);
		if (w->type == W_FOLDER) {
			menuadd(showhidden ? "Hide Hidden Files" : "Show Hidden Files", M_HIDDEN);
			if (strcmp(w->path, "/"))
				menuadd("Open Enclosing Folder", M_ENCLOSING);
		}
		if (w->type == W_TRASH) {
			menuadd("-", 0);
			menuadd("Empty Trash…", M_EMPTY);
		}
	} else {
		menuadd("Open Home", M_HOME);
		menuadd("Empty Trash…", M_EMPTY);
	}
	for (i = 0; i < menu.n; i++)
		if (textw(ftitle, menu.label[i]) > mw)
			mw = textw(ftitle, menu.label[i]);
	menu.w = mw + P(40);
	menu.h = P(6);
	for (i = 0; i < menu.n; i++)
		menu.h += strcmp(menu.label[i], "-") ? rh : P(8);
	if (menu.x + menu.w > W)
		menu.x = W - menu.w;
	if (menu.y + menu.h > H)
		menu.y = H - menu.h;
	needdraw = 1;
}

static int
menuitemat(int x, int y)
{
	int i, yy = menu.y + P(3), rh = ftitle->ascent + ftitle->descent + P(6);
	if (x < menu.x || x >= menu.x + menu.w)
		return -1;
	for (i = 0; i < menu.n; i++) {
		int h = strcmp(menu.label[i], "-") ? rh : P(8);
		if (y >= yy && y < yy + h)
			return strcmp(menu.label[i], "-") ? i : -1;
		yy += h;
	}
	return -1;
}

static int firstsel(Win *w);

static void
doaction(int act)
{
	Win *w = selwin();
	int i = firstsel(w);
	switch (act) {
	case M_OPEN:
		if (w)
			for (i = 0; i < w->n; i++)
				if (w->e[i].sel)
					openitem(w, i);
		break;
	case M_INFO: getinfo(w, i); break;
	case M_RENAME: startrename(w, i); break;
	case M_DUP: duplicate(w); break;
	case M_TRASH: trashselected(w); break;
	case M_PUTAWAY: putaway(w); break;
	case M_NEWFOLDER: newfolder(w); break;
	case M_ICONS:
	case M_LIST:
		if (w) {
			w->view = act == M_ICONS ? V_ICONS : V_LIST;
			w->scroll = 0;
			remember(w, 1);
			savestate();
		}
		break;
	case M_HIDDEN: {
		Win *x;
		showhidden = !showhidden;
		for (x = wins; x; x = x->next)
			if (x->type == W_FOLDER)
				scan(x);
		break;
	}
	case M_ENCLOSING:
		if (w) {
			char par[PATH_MAX];
			parent_of(w->path, par);
			openfolder(par, w, 0);
		}
		break;
	case M_EMPTY:
		if (!checktrash()) {
			alert(A_NONE, "OK", 0, "The Trash is already empty.", NULL, NULL);
			break;
		}
		alert(A_EMPTYTRASH, "Empty Trash", 1, "Empty the Trash?",
		      "Everything in it will be removed for good.", NULL);
		break;
	case M_HOME: openfolder(home, NULL, 0); break;
	case M_COPY: copysel(w, 0); break;
	case M_CUT: copysel(w, 1); break;
	case M_PASTE: pastehere(w); break;
	case M_DESKPIC:
		if (w && i >= 0) {
			char *argv[] = { "platinum-desktop", "-s", w->e[i].real, NULL };
			run(argv);
		}
		break;
	}
	needdraw = 1;
}

/* ------------------------------------------------------------ input */

static int
firstsel(Win *w)
{
	int i;
	for (i = 0; w && i < w->n; i++)
		if (w->e[i].sel)
			return i;
	return -1;
}

static Win *
winat(int x, int y)
{
	Win *w;
	for (w = wins; w; w = w->next) {
		int h = w->collapsed ? P(TB) + 2 * S : w->h;
		if (x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + h)
			return w;
	}
	return NULL;
}

static void
alertdone(Win *a, int ok)
{
	int act = a->action;
	closewin(a);
	if (ok && act == A_EMPTYTRASH) {
		Win *t;
		emptytrash();
		if ((t = findwin(W_TRASH, NULL)))
			scan(t);
	}
}

static void
press(XButtonEvent *ev)
{
	Win *w, *a = alertup();
	Parts p;
	int x = ev->x, y = ev->y, i;
	long t = nowms();
	int ctrl = ev->state & ControlMask, shift = ev->state & ShiftMask;

	if (menu.open) {
		int it = menuitemat(x, y);
		menu.open = 0;
		needdraw = 1;
		if (it >= 0)
			doaction(menu.act[it]);
		return;
	}
	if (rwin && ev->button == Button1)
		finishrename(1);
	if (a) {
		if (ev->button == Button1) {
			if (inrect(alertbutton(a, 0), x, y))
				alertdone(a, 1);
			else if (a->twobuttons && inrect(alertbutton(a, 1), x, y))
				alertdone(a, 0);
		}
		return;
	}
	if (ev->button == Button4 || ev->button == Button5) {
		if ((w = winat(x, y)) && isfolder(w)) {
			w->scroll += ev->button == Button4 ? -P(ROWH) * 2 : P(ROWH) * 2;
			clampscroll(w);
			needdraw = 1;
		}
		return;
	}
	w = winat(x, y);
	if (!w) {
		/* the desktop */
		int d = diconat(x, y);
		deskfocus = 1;
		needdraw = 1;
		if (ev->button == Button3) {
			deskselectnone();
			if (d >= 0)
				dicons[d].sel = 1;
			openmenu(x, y, NULL, -1);
			return;
		}
		if (d < 0) {
			deskselectnone();
			return;
		}
		if (!dicons[d].sel) {
			deskselectnone();
			dicons[d].sel = 1;
		}
		if (lastclickwin == NULL && lastclickitem == d && t - lastclick < dbltime) {
			opendicon(d);
			lastclickitem = -2;
			return;
		}
		lastclick = t;
		lastclickitem = d;
		lastclickwin = NULL;
		return;
	}
	if (wins != w || deskfocus) {
		tofront(w);
		deskfocus = 0;
		deskselectnone();
	}
	parts(w, &p);
	dwin = w;
	dx0 = dlastx = x;
	dy0 = dlasty = y;
	gx0 = w->x; gy0 = w->y; gw0 = w->w; gh0 = w->h;
	if (w->type == W_PROGRESS) {
		if (ev->button == Button1 && w->job &&
		    (inrect(stopbutton(w), x, y) || inrect(p.close, x, y))) {
			Job *j = w->job;
			if (j->pid > 0)
				kill(j->pid, SIGTERM);
			j->stopped = 1;
			needdraw = 1;
			return;
		}
		if (ev->button == Button1 && inrect(p.title, x, y))
			drag = D_MOVE;
		return;
	}
	if (ev->button == Button1 && inrect(p.close, x, y)) {
		closewin(w);
		return;
	}
	if (ev->button == Button1 && isfolder(w) && inrect(p.zoom, x, y)) {
		if (w->zoomed) {
			w->x = w->zx; w->y = w->zy; w->w = w->zw; w->h = w->zh;
			w->zoomed = 0;
		} else {
			w->zx = w->x; w->zy = w->y; w->zw = w->w; w->zh = w->h;
			w->x = P(8); w->y = P(8);
			w->w = W - P(DICONW) - P(30);
			w->h = H - P(16);
			w->zoomed = 1;
		}
		w->collapsed = 0;
		clampscroll(w);
		savestate();
		needdraw = 1;
		return;
	}
	if (ev->button == Button1 && isfolder(w) && inrect(p.shade, x, y)) {
		w->collapsed = !w->collapsed;
		savestate();
		needdraw = 1;
		return;
	}
	if (inrect(p.title, x, y)) {
		if (ev->button == Button1 && lastclickwin == w && lastclickitem == -1 &&
		    t - lastclick < dbltime && isfolder(w)) {
			w->collapsed = !w->collapsed;  /* double-click: windowshade */
			lastclickitem = -2;
			savestate();
		} else {
			drag = D_MOVE;
			lastclick = t;
			lastclickwin = w;
			lastclickitem = -1;
		}
		needdraw = 1;
		return;
	}
	if (w->type == W_INFO || w->collapsed)
		return;
	if (ev->button == Button1 && inrect(p.grow, x, y)) {
		drag = D_RESIZE;
		return;
	}
	if (ev->button == Button1 && inrect(p.sb, x, y)) {
		if (!p.scrollable)
			return;
		if (inrect(p.up, x, y))
			w->scroll -= P(ROWH);
		else if (inrect(p.down, x, y))
			w->scroll += P(ROWH);
		else if (inrect(p.thumb, x, y)) {
			drag = D_THUMB;
			scroll0 = w->scroll;
		} else if (y < p.thumb.y)
			w->scroll -= p.content.h - P(ROWH);
		else
			w->scroll += p.content.h - P(ROWH);
		clampscroll(w);
		needdraw = 1;
		return;
	}
	if (w->view == V_LIST && inrect(p.colhdr, x, y)) {
		/* sort by the column clicked */
		int nx = p.content.x + P(26), dw = P(150), sw = P(70), kw = P(120);
		int nw = p.content.w - P(26) - dw - sw - kw - P(10), showdate = 1, showkind = 1, cx;
		if (nw < P(120)) { showkind = 0; nw += kw; }
		if (nw < P(120)) { showdate = 0; nw += dw; }
		cx = nx + nw;
		if (x < cx)
			w->sort = S_NAME;
		else if (showdate && x < cx + dw)
			w->sort = S_DATE;
		else if (x < cx + (showdate ? dw : 0) + sw)
			w->sort = S_SIZE;
		else if (showkind)
			w->sort = S_KIND;
		scan(w);
		savestate();
		return;
	}
	if (!inrect(p.content, x, y))
		return;
	i = itemat(w, x, y);
	if (ev->button == Button3) {
		if (i >= 0 && !w->e[i].sel) {
			selectnone(w);
			w->e[i].sel = 1;
		} else if (i < 0)
			selectnone(w);
		openmenu(x, y, w, i);
		return;
	}
	if (ev->button != Button1)
		return;
	if (i < 0) {
		if (!ctrl && !shift)
			selectnone(w);
		drag = D_BAND;
		band = (Rect){ x, y, 0, 0 };
		needdraw = 1;
		return;
	}
	if (ctrl || shift)
		w->e[i].sel = !w->e[i].sel;
	else if (!w->e[i].sel) {
		selectnone(w);
		w->e[i].sel = 1;
	}
	if (lastclickwin == w && lastclickitem == i && t - lastclick < dbltime) {
		openitem(w, i);
		lastclickitem = -2;
		needdraw = 1;
		return;
	} else if (lastclickwin == w && lastclickitem == i && t - lastclick < 1500 &&
	           w->e[i].sel && !ctrl && !shift && nsel(w) == 1) {
		/* a slower second click on the name: rename, as the Finder did */
		Rect ic, lb;
		itemrects(w, &p, i, &ic, &lb);
		if (w->view == V_ICONS ? inrect(lb, x, y) : x > p.content.x + P(26)) {
			startrename(w, i);
			lastclickitem = -2;
			return;
		}
	}
	lastclick = t;
	lastclickwin = w;
	lastclickitem = i;
	drag = D_PENDING;
	needdraw = 1;
}

static void
findtarget(int x, int y)
{
	Win *w = winat(x, y);
	int old = tent, oldd = tdicon;
	Win *oldw = twin;

	twin = NULL;
	tent = -1;
	tdicon = -1;
	if (!w) {
		tdicon = diconat(x, y);
	} else if (isfolder(w) && !w->collapsed) {
		Parts p;
		int i;
		parts(w, &p);
		i = itemat(w, x, y);
		twin = w;
		if (i >= 0 && w->e[i].isdir && !w->e[i].sel && w->type == W_FOLDER)
			tent = i;
		else if (w == dwin && w->type != W_TRASH)
			twin = NULL;  /* back where they started */
		(void)p;
	} else if (isfolder(w))
		twin = w;
	if (old != tent || oldd != tdicon || oldw != twin)
		needdraw = 1;
}

static void
motion(XMotionEvent *ev)
{
	int x = ev->x, y = ev->y;
	Win *w = dwin;
	Parts p;

	if (menu.open) {
		int it = menuitemat(x, y);
		if (it != menu.hover) {
			menu.hover = it;
			needdraw = 1;
		}
		return;
	}
	if (!w || drag == D_NONE)
		return;
	dlastx = x;
	dlasty = y;
	switch (drag) {
	case D_MOVE:
		w->x = gx0 + x - dx0;
		w->y = gy0 + y - dy0;
		if (w->y < 0)
			w->y = 0;
		w->zoomed = 0;
		needdraw = 1;
		break;
	case D_RESIZE:
		w->w = gw0 + x - dx0;
		w->h = gh0 + y - dy0;
		if (w->w < P(200))
			w->w = P(200);
		if (w->h < P(120))
			w->h = P(120);
		w->zoomed = 0;
		clampscroll(w);
		needdraw = 1;
		break;
	case D_THUMB:
		parts(w, &p);
		if (p.track.h > p.thumb.h)
			w->scroll = scroll0 + (y - dy0) * p.maxscroll / (p.track.h - p.thumb.h);
		clampscroll(w);
		needdraw = 1;
		break;
	case D_BAND: {
		int i;
		Rect ic, lb;
		band.x = x < dx0 ? x : dx0;
		band.y = y < dy0 ? y : dy0;
		band.w = abs(x - dx0);
		band.h = abs(y - dy0);
		parts(w, &p);
		for (i = 0; i < w->n; i++) {
			itemrects(w, &p, i, &ic, &lb);
			if (w->view == V_LIST)
				ic = (Rect){ lb.x, lb.y, P(26) + textw(flabel, w->e[i].name), lb.h };
			w->e[i].sel = ic.x < band.x + band.w && ic.x + ic.w > band.x &&
			              ic.y < band.y + band.h && ic.y + ic.h > band.y;
		}
		needdraw = 1;
		break;
	}
	case D_PENDING:
		if (abs(x - dx0) > P(4) || abs(y - dy0) > P(4)) {
			drag = D_ITEMS;
			startdragout(w);
		}
		/* fall through */
	case D_ITEMS:
		if (drag == D_ITEMS) {
			int rx = ev->x_root, ry = ev->y_root;
			/* over this card: Discovery's own drop; anywhere else (the
			 * menu bar, another card): the other program's, by XDND */
			Window top = None;
			int tx, ty;
			XTranslateCoordinates(dpy, root, root, rx, ry, &tx, &ty, &top);
			dragoutside = !(mapped && top == win);
			if (!dragoutside) {
				if (xcur) {
					xdndsend(xcur, xdndleave, 0, 0, 0, 0);
					xcur = None;
				}
				findtarget(x, y);
			} else {
				twin = NULL;
				tent = tdicon = -1;
				dragout(rx, ry, ev->state & ShiftMask);
			}
			needdraw = 1;
		}
		break;
	}
}

static void
release(XButtonEvent *ev)
{
	if (grabbed) {
		XUngrabPointer(dpy, ev->time);
		grabbed = 0;
	}
	if (drag == D_ITEMS && xcur) {
		/* dropped on another program */
		if (xcuraccept)
			xdndsend(xcur, xdnddrop, 0, ev->time, 0, 0);
		else
			xdndsend(xcur, xdndleave, 0, 0, 0, 0);
		xcur = None;
	} else if (drag == D_ITEMS) {
		drop(ev->state & Mod1Mask);
	}
	if (drag == D_ITEMS) {
		twin = NULL;
		tent = tdicon = -1;
		dragoutside = 0;
	}
	if (drag == D_MOVE || drag == D_RESIZE) {
		fitonscreen(dwin);
		savestate();
	}
	drag = D_NONE;
	needdraw = 1;
}

static void
movesel(Win *w, int delta)
{
	int i = firstsel(w), j;
	if (!w || !w->n)
		return;
	j = i < 0 ? 0 : i + delta;
	if (j < 0)
		j = 0;
	if (j >= w->n)
		j = w->n - 1;
	selectnone(w);
	w->e[j].sel = 1;
	showitem(w, j);
	needdraw = 1;
}

static void
typeselect(Win *w, const char *s)
{
	long t = nowms();
	int i;
	if (t - tlast > 1000)
		tbuf[0] = 0;
	tlast = t;
	if (strlen(tbuf) + strlen(s) < sizeof tbuf)
		strcat(tbuf, s);
	for (i = 0; i < w->n; i++)
		if (!strncasecmp(w->e[i].name, tbuf, strlen(tbuf)))
			break;
	if (i == w->n)
		return;
	selectnone(w);
	w->e[i].sel = 1;
	showitem(w, i);
	needdraw = 1;
}

static void
renamekey(KeySym ks, const char *s, int len)
{
	int n = strlen(rbuf);
	switch (ks) {
	case XK_Return: case XK_KP_Enter: finishrename(1); return;
	case XK_Escape: finishrename(0); return;
	case XK_Left:
		if (rall) { rcur = 0; rall = 0; }
		else while (rcur > 0 && ((rbuf[--rcur] & 0xc0) == 0x80));
		break;
	case XK_Right:
		if (rall) { rcur = n; rall = 0; }
		else while (rcur < n && ((rbuf[++rcur] & 0xc0) == 0x80));
		break;
	case XK_Home: rcur = 0; rall = 0; break;
	case XK_End: rcur = n; rall = 0; break;
	case XK_BackSpace:
		if (rall) { rbuf[0] = 0; rcur = 0; rall = 0; break; }
		if (rcur > 0) {
			int k = rcur;
			while (k > 0 && ((rbuf[--k] & 0xc0) == 0x80));
			memmove(rbuf + k, rbuf + rcur, n - rcur + 1);
			rcur = k;
		}
		break;
	case XK_Delete:
		if (rall) { rbuf[0] = 0; rcur = 0; rall = 0; break; }
		if (rcur < n) {
			int k = rcur + 1;
			while (k < n && ((rbuf[k] & 0xc0) == 0x80))
				k++;
			memmove(rbuf + rcur, rbuf + k, n - k + 1);
		}
		break;
	default:
		if (len <= 0 || (unsigned char)s[0] < 32 || s[0] == 127)
			return;
		if (rall) {
			rbuf[0] = 0;
			rcur = 0;
			n = 0;
			rall = 0;
		}
		if (n + len < NAME_MAX) {
			memmove(rbuf + rcur + len, rbuf + rcur, n - rcur + 1);
			memcpy(rbuf + rcur, s, len);
			rcur += len;
		}
	}
	needdraw = 1;
}

static void
keypress(XKeyEvent *ev)
{
	char s[32];
	KeySym ks;
	Status st;
	int len, ctrl = ev->state & ControlMask, shift = ev->state & ShiftMask;
	Win *w, *a = alertup();

	if (xic)
		len = Xutf8LookupString(xic, ev, s, sizeof s - 1, &ks, &st);
	else
		len = XLookupString(ev, s, sizeof s - 1, &ks, NULL);
	if (len < 0)
		len = 0;
	s[len] = 0;
	if (menu.open) {
		if (ks == XK_Escape)
			menu.open = 0;
		needdraw = 1;
		return;
	}
	if (a) {
		if (ks == XK_Return || ks == XK_KP_Enter)
			alertdone(a, 1);
		else if (ks == XK_Escape || (ctrl && ks == XK_period))
			alertdone(a, 0);
		return;
	}
	if (rwin) {
		renamekey(ks, s, len);
		return;
	}
	w = selwin();
	if (ctrl) {
		switch (ks) {
		case XK_o: doaction(M_OPEN); return;
		case XK_c: copysel(w, 0); return;
		case XK_x: copysel(w, 1); return;
		case XK_v: pastehere(w); return;
		case XK_Down: doaction(M_OPEN); return;
		case XK_Up: doaction(M_ENCLOSING); return;
		case XK_w: if (wins) closewin(wins); return;
		case XK_n: newfolder(w); return;
		case XK_i: getinfo(w, firstsel(w)); return;
		case XK_d: duplicate(w); return;
		case XK_y: putaway(w); return;
		case XK_h: doaction(M_HIDDEN); return;
		case XK_1: doaction(M_ICONS); return;
		case XK_2: doaction(M_LIST); return;
		case XK_a:
			if (w) {
				int i;
				for (i = 0; i < w->n; i++)
					w->e[i].sel = 1;
				needdraw = 1;
			}
			return;
		case XK_BackSpace:
		case XK_Delete:
			if (shift)
				doaction(M_EMPTY);
			else
				trashselected(w);
			return;
		}
		if (shift && (ks == XK_H || ks == XK_h)) {
			openfolder(home, NULL, 0);
			return;
		}
		return;
	}
	if (deskfocus) {
		int i, sel = -1;
		for (i = 0; i < ndicons; i++)
			if (dicons[i].sel)
				sel = i;
		if (ks == XK_Return && sel >= 0)
			opendicon(sel);
		else if (ks == XK_Down || ks == XK_Up) {
			deskselectnone();
			sel = sel < 0 ? 0 : (sel + (ks == XK_Down ? 1 : ndicons - 1)) % ndicons;
			dicons[sel].sel = 1;
			needdraw = 1;
		}
		return;
	}
	if (!w)
		return;
	switch (ks) {
	case XK_Return: case XK_KP_Enter: startrename(w, firstsel(w)); return;
	case XK_Delete: trashselected(w); return;
	case XK_Escape: selectnone(w); needdraw = 1; return;
	case XK_Left: movesel(w, -1); return;
	case XK_Right: movesel(w, 1); return;
	case XK_Up: {
		Parts p;
		parts(w, &p);
		movesel(w, w->view == V_LIST ? -1 : -cols_of(w, &p));
		return;
	}
	case XK_Down: {
		Parts p;
		parts(w, &p);
		movesel(w, w->view == V_LIST ? 1 : cols_of(w, &p));
		return;
	}
	case XK_Home: movesel(w, -w->n); return;
	case XK_End: movesel(w, w->n); return;
	case XK_Page_Up: case XK_Page_Down: {
		Parts p;
		parts(w, &p);
		w->scroll += ks == XK_Page_Up ? -p.content.h : p.content.h;
		clampscroll(w);
		needdraw = 1;
		return;
	}
	}
	if (len > 0 && (unsigned char)s[0] >= 32 && s[0] != 127)
		typeselect(w, s);
}

/* ------------------------------------------------------------ setup and the loop */

static void
newbuffer(int w, int h)
{
	if (buf) {
		XftDrawDestroy(xd);
		XRenderFreePicture(dpy, bufpic);
		XFreePixmap(dpy, buf);
	}
	W = w;
	H = h;
	{
		Window child;
		XTranslateCoordinates(dpy, win, root, 0, 0, &originx, &originy, &child);
	}
	buf = XCreatePixmap(dpy, win, W, H, DefaultDepth(dpy, scr));
	xd = XftDrawCreate(dpy, buf, visual, cmap);
	bufpic = XRenderCreatePicture(dpy, buf, XRenderFindVisualFormat(dpy, visual), 0, NULL);
	layoutdesk();
	{
		Win *x;
		for (x = wins; x; x = x->next) {
			if (x->type == W_ALERT) {
				x->x = (W - x->w) / 2;
				x->y = (H - x->h) / 3;
			} else
				fitonscreen(x);
			if (isfolder(x))
				clampscroll(x);
		}
	}
	needdraw = 1;
}

static void
inotifyread(void)
{
	char b[8192] __attribute__((aligned(__alignof__(struct inotify_event))));
	ssize_t n = read(inofd, b, sizeof b);
	char *p;
	for (p = b; n > 0 && p < b + n;) {
		struct inotify_event *ev = (struct inotify_event *)p;
		Win *w;
		for (w = wins; w; w = w->next)
			if (w->wd == ev->wd)
				w->rescan = 1;
		p += sizeof *ev + ev->len;
	}
}

/* another "discovery /some/folder" asked this one to open a folder */
static void
openrequest(void)
{
	Atom type;
	int fmt;
	unsigned long n, after;
	unsigned char *data = NULL;
	XEvent ev;

	if (XGetWindowProperty(dpy, win, openatom, 0, PATH_MAX, True, AnyPropertyType, &type, &fmt,
	                       &n, &after, &data) != Success || !data)
		return;
	if (n) {
		struct stat st;
		if (!strcmp((char *)data, "trash:"))
			openfolder(NULL, NULL, 1);
		else if (stat((char *)data, &st) == 0 && S_ISDIR(st.st_mode))
			openfolder((char *)data, NULL, 0);
	}
	XFree(data);
	/* and come forward: platinum-wm brings the card to the front */
	memset(&ev, 0, sizeof ev);
	ev.xclient.type = ClientMessage;
	ev.xclient.window = win;
	ev.xclient.message_type = netactive;
	ev.xclient.format = 32;
	ev.xclient.data.l[0] = 2;
	XSendEvent(dpy, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
}

static void
handle(XEvent *ev)
{
	switch (ev->type) {
	case Expose:
		if (ev->xexpose.count == 0)
			needdraw = 1;
		break;
	case ConfigureNotify:
		if (ev->xconfigure.window != win)
			break;
		if (ev->xconfigure.width != W || ev->xconfigure.height != H)
			newbuffer(ev->xconfigure.width, ev->xconfigure.height);
		else {
			Window child;
			XTranslateCoordinates(dpy, win, root, 0, 0, &originx, &originy, &child);
			needdraw = 1;
		}
		break;
	case ButtonPress:
		lasttime = ev->xbutton.time;
		press(&ev->xbutton);
		break;
	case ButtonRelease:
		lasttime = ev->xbutton.time;
		if (ev->xbutton.window != win) {
			ev->xbutton.x = ev->xbutton.x_root - originx;
			ev->xbutton.y = ev->xbutton.y_root - originy;
		}
		release(&ev->xbutton);
		break;
	case MotionNotify:
		while (XCheckTypedEvent(dpy, MotionNotify, ev))
			;
		lasttime = ev->xmotion.time;
		if (ev->xmotion.window != win) {  /* grabbed on the root window */
			ev->xmotion.x = ev->xmotion.x_root - originx;
			ev->xmotion.y = ev->xmotion.y_root - originy;
		}
		motion(&ev->xmotion);
		break;
	case KeyPress:
		lasttime = ev->xkey.time;
		keypress(&ev->xkey);
		break;
	case MapNotify: mapped = 1; break;
	case UnmapNotify: mapped = 0; break;
	case SelectionRequest: selrequest(&ev->xselectionrequest); break;
	case SelectionNotify: selnotify(&ev->xselection); break;
	case SelectionClear:
		if (ev->xselectionclear.selection == a_clipboard) {
			int i;
			for (i = 0; i < nclip; i++)
				free(clip[i]);
			nclip = 0;
		}
		break;
	case PropertyNotify:
		if (ev->xproperty.window == root && ev->xproperty.atom == a_rootpmap)
			getrootpm();
		else if (ev->xproperty.atom == openatom && ev->xproperty.state == PropertyNewValue)
			openrequest();
		break;
	case ClientMessage:
		if (ev->xclient.message_type == wmprotocols && (Atom)ev->xclient.data.l[0] == wmdelete) {
			savestate();
			exit(0);
		}
		if (ev->xclient.message_type == xdndenter || ev->xclient.message_type == xdndposition ||
		    ev->xclient.message_type == xdndleave || ev->xclient.message_type == xdnddrop ||
		    ev->xclient.message_type == xdndstatus)
			xdndincoming(&ev->xclient);
		break;
	}
}

static void
quitsig(int s)
{
	(void)s;
	savestate();
	_exit(0);
}

int
main(int argc, char *argv[])
{
	XSetWindowAttributes wa;
	XClassHint ch = { "discovery", "Discovery" };
	const char *xdg;
	char start[PATH_MAX] = "";
	Window owner;
	int xfd, opened = 0;
	long tick = 0;
	pid_t pid = getpid();
	Saved *s;

	setlocale(LC_CTYPE, "");
	if (argc > 1) {
		if (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")) {
			puts("usage: discovery [folder | trash:]");
			return 0;
		}
		if (!strcmp(argv[1], "trash:"))
			snprintf(start, sizeof start, "trash:");
		else if (!realpath(argv[1], start))
			die("discovery: %s: %s", argv[1], strerror(errno));
	}
	if (!(dpy = XOpenDisplay(NULL)))
		die("discovery: can't open the display");
	scr = DefaultScreen(dpy);
	root = RootWindow(dpy, scr);
	ownatom = XInternAtom(dpy, "_PLATINUM_DISCOVERY", False);
	openatom = XInternAtom(dpy, "_PLATINUM_DISCOVERY_OPEN", False);
	utf8 = XInternAtom(dpy, "UTF8_STRING", False);

	/* one Discovery: if one is running, ask it to open the folder */
	if ((owner = XGetSelectionOwner(dpy, ownatom)) != None) {
		const char *p = start[0] ? start : getenv("HOME");
		XChangeProperty(dpy, owner, openatom, utf8, 8, PropModeReplace,
		                (const unsigned char *)p, strlen(p));
		XSync(dpy, False);
		return 0;
	}

	snprintf(home, sizeof home, "%s", getenv("HOME") ? getenv("HOME") : "/");
	xdg = getenv("XDG_DATA_HOME");
	if (xdg && *xdg)
		snprintf(hometrash, sizeof hometrash, "%s/Trash", xdg);
	else
		snprintf(hometrash, sizeof hometrash, "%s/.local/share/Trash", home);
	xdg = getenv("XDG_CONFIG_HOME");
	if (xdg && *xdg)
		snprintf(statefile, sizeof statefile, "%s/platinum/discovery-windows", xdg);
	else
		snprintf(statefile, sizeof statefile, "%s/.config/platinum/discovery-windows", home);

	visual = DefaultVisual(dpy, scr);
	cmap = DefaultColormap(dpy, scr);
	S = DisplayHeight(dpy, scr) >= 2100 ? 3 : DisplayHeight(dpy, scr) >= 1300 ? 2 : 1;
	if (getenv("DISCOVERY_SCALE"))
		S = atoi(getenv("DISCOVERY_SCALE")) > 0 ? atoi(getenv("DISCOVERY_SCALE")) : S;
	ftitle = font(titlefont);
	flabel = font(labelfont);
	c_desk = col(col_desktop); c_face = col(col_face); c_light = col(col_light);
	c_shadow = col(col_shadow); c_dark = col(col_dark); c_black = col(col_black);
	c_stripe = col(col_stripe); c_dim = col(col_dimtext); c_content = col(col_content);
	c_hilite = col(col_hilite); c_sorted = col(col_sorted); c_track = col(col_track);
	c_white = col("#FFFFFF");
	c_yellow = col("#FFCC00");
	c_bar = col("#6666CC");
	c_barlight = col("#9999EE");

	wa.background_pixel = c_desk.pix;
	wa.event_mask = ExposureMask | KeyPressMask | ButtonPressMask | ButtonReleaseMask |
	                PointerMotionMask | StructureNotifyMask | PropertyChangeMask;
	win = XCreateWindow(dpy, root, 0, 0, DisplayWidth(dpy, scr), DisplayHeight(dpy, scr), 0,
	                    CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWEventMask, &wa);
	XSetClassHint(dpy, win, &ch);
	XStoreName(dpy, win, "Discovery");
	netname = XInternAtom(dpy, "_NET_WM_NAME", False);
	netpid = XInternAtom(dpy, "_NET_WM_PID", False);
	netactive = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
	XChangeProperty(dpy, win, netname, utf8, 8, PropModeReplace, (unsigned char *)"Discovery", 9);
	XChangeProperty(dpy, win, netpid, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1);
	wmprotocols = XInternAtom(dpy, "WM_PROTOCOLS", False);
	wmdelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	XSetWMProtocols(dpy, win, &wmdelete, 1);
	XSetSelectionOwner(dpy, ownatom, win, CurrentTime);
	a_clipboard = XInternAtom(dpy, "CLIPBOARD", False);
	a_targets = XInternAtom(dpy, "TARGETS", False);
	a_urilist = XInternAtom(dpy, "text/uri-list", False);
	a_gnomefiles = XInternAtom(dpy, "x-special/gnome-copied-files", False);
	a_textplain = XInternAtom(dpy, "text/plain;charset=utf-8", False);
	a_prop = XInternAtom(dpy, "_DISCOVERY_PASTE", False);
	a_dndprop = XInternAtom(dpy, "_DISCOVERY_DROP", False);
	a_rootpmap = XInternAtom(dpy, "_XROOTPMAP_ID", False);
	XSelectInput(dpy, root, PropertyChangeMask);
	getrootpm();
	xdndaware = XInternAtom(dpy, "XdndAware", False);
	xdndenter = XInternAtom(dpy, "XdndEnter", False);
	xdndposition = XInternAtom(dpy, "XdndPosition", False);
	xdndstatus = XInternAtom(dpy, "XdndStatus", False);
	xdndleave = XInternAtom(dpy, "XdndLeave", False);
	xdnddrop = XInternAtom(dpy, "XdndDrop", False);
	xdndfinished = XInternAtom(dpy, "XdndFinished", False);
	xdndselection = XInternAtom(dpy, "XdndSelection", False);
	xdndcopy = XInternAtom(dpy, "XdndActionCopy", False);
	xdndmove = XInternAtom(dpy, "XdndActionMove", False);
	xdndtypelist = XInternAtom(dpy, "XdndTypeList", False);
	{
		Atom v = 5;
		XChangeProperty(dpy, win, xdndaware, XA_ATOM, 32, PropModeReplace, (unsigned char *)&v, 1);
	}
	gc = XCreateGC(dpy, win, 0, NULL);
	XSetLineAttributes(dpy, gc, S, LineSolid, CapButt, JoinMiter);
	if (XSetLocaleModifiers("") && (xim = XOpenIM(dpy, NULL, NULL, NULL)))
		xic = XCreateIC(xim, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
		                XNClientWindow, win, XNFocusWindow, win, NULL);

	inofd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	signal(SIGCHLD, sigchld);
	signal(SIGTERM, quitsig);
	signal(SIGHUP, quitsig);

	newbuffer(DisplayWidth(dpy, scr), DisplayHeight(dpy, scr));
	trashfull = checktrash();
	loadstate();
	/* the windows that were open last time, as they were */
	for (s = saved; s; s = s->next)
		if (s->open) {
			struct stat st;
			if (!strcmp(s->path, hometrash))
				openfolder(NULL, NULL, 1), opened++;
			else if (stat(s->path, &st) == 0 && S_ISDIR(st.st_mode) && openfolder(s->path, NULL, 0))
				opened++;
		}
	if (!strcmp(start, "trash:"))
		openfolder(NULL, NULL, 1);
	else if (start[0])
		openfolder(start, NULL, 0);
	else if (!opened)
		openfolder(home, NULL, 0);
	XMapWindow(dpy, win);

	xfd = ConnectionNumber(dpy);
	for (;;) {
		fd_set fds;
		struct timeval tv = { 0, 250000 };
		Win *w;

		while (XPending(dpy)) {
			XEvent ev;
			XNextEvent(dpy, &ev);
			if (XFilterEvent(&ev, None))
				continue;
			handle(&ev);
		}
		if (gotchld) {
			gotchld = 0;
			/* only launched programs: copies are reaped by jobread */
			{
				pid_t pid;
				int st;
				Job *j;
				while ((pid = waitpid(-1, &st, WNOHANG)) > 0)
					for (j = jobs; j; j = j->next)
						if (j->pid == pid)
							j->pid = -1;
			}
			needdraw = 1;
		}
		for (w = wins; w; w = w->next)
			if (w->rescan)
				scan(w);
		if (needdraw)
			draw();
		FD_ZERO(&fds);
		FD_SET(xfd, &fds);
		if (inofd >= 0)
			FD_SET(inofd, &fds);
		{
			int maxfd = xfd > inofd ? xfd : inofd;
			Job *j, *nj;
			for (j = jobs; j; j = j->next) {
				FD_SET(j->fd, &fds);
				if (j->fd > maxfd)
					maxfd = j->fd;
				/* a window only for copies that take a moment */
				if (!j->pw && nowms() - j->start > 400)
					progresswin(j);
			}
			if (jobs)
				tv.tv_usec = 100000;
			if (select(maxfd + 1, &fds, NULL, NULL, &tv) > 0) {
				if (inofd >= 0 && FD_ISSET(inofd, &fds))
					inotifyread();
				for (j = jobs; j; j = nj) {
					nj = j->next;
					if (FD_ISSET(j->fd, &fds))
						jobread(j);
				}
			}
		}
		/* every couple of seconds: disks come and go, the Trash fills */
		if (++tick % 8 == 0) {
			int full = checktrash(), old = ndicons;
			char before[MAXDICONS][PATH_MAX];
			int i, changed = 0;
			for (i = 0; i < ndicons; i++)
				snprintf(before[i], PATH_MAX, "%s", dicons[i].path);
			layoutdesk();
			if (old != ndicons)
				changed = 1;
			for (i = 0; !changed && i < ndicons; i++)
				if (strcmp(before[i], dicons[i].path))
					changed = 1;
			if (full != trashfull || changed) {
				trashfull = full;
				needdraw = 1;
			}
		}
	}
}
