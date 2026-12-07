/*
 * platinum-desktop - put a picture behind the cards.
 *
 *   platinum-desktop                    the saved picture (or Platinum's own)
 *   platinum-desktop [-m MODE] FILE     this picture, for now
 *   platinum-desktop -s [-m MODE] FILE  this picture, from now on
 *
 * MODE is how a picture meets a screen of another shape:
 *   fit     the whole picture, its edges carried out to the screen's
 *           (the default: nothing is cut off, and there are no bars)
 *   fill    the screen filled, the picture's sides or top cut off
 *   centre  the picture at its own size, in the middle
 *   tile    the picture repeated, for patterns
 *
 * PNG and JPEG. The picture becomes the root window's background, and its
 * pixmap is published in _XROOTPMAP_ID, as other programs (Discovery's
 * desktop among them) expect. The choice is kept in
 * ~/.config/platinum/desktop-picture, as "mode<TAB>file".
 */
#define _GNU_SOURCE
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <errno.h>
#include <stdarg.h>
#include <limits.h>
#include <png.h>
#include <setjmp.h>
#include <stdio.h>
#include <jpeglib.h>   /* after stdio.h: it uses FILE */
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define DEFAULT_PICTURE "/usr/share/backgrounds/platinum/peek-into-the-system.png"
#define FALLBACK 0xDDDDDD

enum { FIT, FILL, CENTRE, TILE };

typedef struct {
	int w, h;
	unsigned char *px;   /* RGB, 3 bytes a pixel */
} Image;

static void
die(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fputs("platinum-desktop: ", stderr);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

/* ------------------------------------------------------------ reading pictures */

static int
loadpng(const char *path, Image *im)
{
	png_image p;
	memset(&p, 0, sizeof p);
	p.version = PNG_IMAGE_VERSION;
	if (!png_image_begin_read_from_file(&p, path))
		return 0;
	p.format = PNG_FORMAT_RGB;
	im->w = p.width;
	im->h = p.height;
	im->px = malloc(PNG_IMAGE_SIZE(p));
	if (!im->px || !png_image_finish_read(&p, NULL, im->px, 0, NULL)) {
		free(im->px);
		png_image_free(&p);
		return 0;
	}
	return 1;
}

struct jerr {
	struct jpeg_error_mgr pub;
	jmp_buf jb;
};

static void
jpegfail(j_common_ptr c)
{
	longjmp(((struct jerr *)c->err)->jb, 1);
}

static int
loadjpeg(const char *path, Image *im)
{
	struct jpeg_decompress_struct c;
	struct jerr e;
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	c.err = jpeg_std_error(&e.pub);
	e.pub.error_exit = jpegfail;
	if (setjmp(e.jb)) {
		jpeg_destroy_decompress(&c);
		fclose(f);
		free(im->px);
		im->px = NULL;
		return 0;
	}
	jpeg_create_decompress(&c);
	jpeg_stdio_src(&c, f);
	jpeg_read_header(&c, TRUE);
	c.out_color_space = JCS_RGB;
	jpeg_start_decompress(&c);
	im->w = c.output_width;
	im->h = c.output_height;
	im->px = malloc((size_t)im->w * im->h * 3);
	if (!im->px)
		longjmp(e.jb, 1);
	while (c.output_scanline < c.output_height) {
		JSAMPROW row = im->px + (size_t)c.output_scanline * im->w * 3;
		jpeg_read_scanlines(&c, &row, 1);
	}
	jpeg_finish_decompress(&c);
	jpeg_destroy_decompress(&c);
	fclose(f);
	return 1;
}

static int
load(const char *path, Image *im)
{
	unsigned char magic[4] = { 0 };
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	if (fread(magic, 1, 4, f) < 4)
		magic[0] = 0;
	fclose(f);
	if (magic[0] == 0x89 && magic[1] == 'P')
		return loadpng(path, im);
	if (magic[0] == 0xff && magic[1] == 0xd8)
		return loadjpeg(path, im);
	return 0;
}

/* ------------------------------------------------------------ scaling
 *
 * Area averaging when a picture shrinks (each new pixel is the average of
 * the old ones it covers, so text stays clean), bilinear when it grows.
 * Done along rows, then down columns. */

static void
resample1d(const unsigned char *src, int sn, int sstride, unsigned char *dst, int dn,
           int dstride)
{
	double f = (double)sn / dn;
	int i, c;
	for (i = 0; i < dn; i++) {
		double acc[3] = { 0, 0, 0 }, wsum = 0;
		if (f >= 1) {
			double a = i * f, b = (i + 1) * f;
			int k;
			for (k = (int)a; k < sn && k < b; k++) {
				double w = (k + 1 < b ? k + 1 : b) - (k > a ? k : a);
				for (c = 0; c < 3; c++)
					acc[c] += w * src[(size_t)k * sstride + c];
				wsum += w;
			}
		} else {
			double x = (i + 0.5) * f - 0.5;
			int k0 = x < 0 ? 0 : (int)x, k1 = k0 + 1 < sn ? k0 + 1 : k0;
			double t = x - k0;
			if (t < 0)
				t = 0;
			for (c = 0; c < 3; c++)
				acc[c] = (1 - t) * src[(size_t)k0 * sstride + c] + t * src[(size_t)k1 * sstride + c];
			wsum = 1;
		}
		for (c = 0; c < 3; c++)
			dst[(size_t)i * dstride + c] = (unsigned char)(acc[c] / wsum + 0.5);
	}
}

static Image
scale(Image *s, int w, int h)
{
	Image tmp = { w, s->h, malloc((size_t)w * s->h * 3) }, out = { w, h, malloc((size_t)w * h * 3) };
	int y, x;
	if (!tmp.px || !out.px)
		die("out of memory");
	for (y = 0; y < s->h; y++)
		resample1d(s->px + (size_t)y * s->w * 3, s->w, 3, tmp.px + (size_t)y * w * 3, w, 3);
	for (x = 0; x < w; x++)
		resample1d(tmp.px + (size_t)x * 3, s->h, w * 3, out.px + (size_t)x * 3, h, w * 3);
	free(tmp.px);
	return out;
}

/* ------------------------------------------------------------ the screen */

static int
shiftof(unsigned long mask)
{
	int s = 0;
	while (mask && !(mask & 1)) {
		mask >>= 1;
		s++;
	}
	return s;
}

/* the screen-sized picture, laid out by mode */
static void
compose(Image *im, int mode, int W, int H, unsigned char *rgb)
{
	Image sc = { 0, 0, NULL };
	int ox = 0, oy = 0, x, y;

	if (mode == FIT || mode == FILL) {
		double sx = (double)W / im->w, sy = (double)H / im->h;
		double s = mode == FIT ? (sx < sy ? sx : sy) : (sx > sy ? sx : sy);
		int w = (int)(im->w * s + 0.5), h = (int)(im->h * s + 0.5);
		if (w < 1) w = 1;
		if (h < 1) h = 1;
		sc = scale(im, w, h);
		ox = (W - w) / 2;
		oy = (H - h) / 2;
	} else {
		sc = *im;
		ox = (W - im->w) / 2;
		oy = (H - im->h) / 2;
	}
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			int px, py;
			if (mode == TILE) {
				px = x % sc.w;
				py = y % sc.h;
			} else {
				/* outside the picture: its nearest edge, carried on */
				px = x - ox;
				py = y - oy;
				if (px < 0) px = 0;
				if (py < 0) py = 0;
				if (px >= sc.w) px = sc.w - 1;
				if (py >= sc.h) py = sc.h - 1;
			}
			memcpy(rgb + ((size_t)y * W + x) * 3, sc.px + ((size_t)py * sc.w + px) * 3, 3);
		}
	if (sc.px != im->px)
		free(sc.px);
}

static void
setroot(Display *dpy, unsigned char *rgb, int W, int H, unsigned long solid)
{
	int scr = DefaultScreen(dpy), depth = DefaultDepth(dpy, scr), x, y;
	Window root = RootWindow(dpy, scr);
	Visual *v = DefaultVisual(dpy, scr);
	Pixmap pm = XCreatePixmap(dpy, root, W, H, depth);
	GC gc = XCreateGC(dpy, pm, 0, NULL);
	Atom rootpmap = XInternAtom(dpy, "_XROOTPMAP_ID", False);
	Atom esetroot = XInternAtom(dpy, "ESETROOT_PMAP_ID", False);
	Atom type;
	int fmt;
	unsigned long n, after;
	unsigned char *d = NULL;

	if (rgb) {
		XImage *img = XCreateImage(dpy, v, depth, ZPixmap, 0, NULL, W, H, 32, 0);
		int rs = shiftof(v->red_mask), gs = shiftof(v->green_mask), bs = shiftof(v->blue_mask);
		if (!img)
			die("can't make the picture for this screen");
		img->data = malloc((size_t)img->bytes_per_line * H);
		if (!img->data)
			die("out of memory");
		for (y = 0; y < H; y++)
			for (x = 0; x < W; x++) {
				unsigned char *p = rgb + ((size_t)y * W + x) * 3;
				XPutPixel(img, x, y, ((unsigned long)p[0] << rs) | ((unsigned long)p[1] << gs) |
				                     ((unsigned long)p[2] << bs));
			}
		XPutImage(dpy, pm, gc, img, 0, 0, 0, 0, W, H);
		XDestroyImage(img);
	} else {
		XSetForeground(dpy, gc, solid);
		XFillRectangle(dpy, pm, gc, 0, 0, W, H);
	}
	XFreeGC(dpy, gc);

	/* free the last picture, if this tool (or another like it) left one */
	if (XGetWindowProperty(dpy, root, esetroot, 0, 1, False, XA_PIXMAP, &type, &fmt, &n, &after,
	                       &d) == Success && d && n) {
		Pixmap old = *(Pixmap *)d;
		unsigned char *d2 = NULL;
		if (XGetWindowProperty(dpy, root, rootpmap, 0, 1, False, XA_PIXMAP, &type, &fmt, &n,
		                       &after, &d2) == Success && d2 && n && *(Pixmap *)d2 == old)
			XKillClient(dpy, old);
		if (d2)
			XFree(d2);
	}
	if (d)
		XFree(d);
	XChangeProperty(dpy, root, rootpmap, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&pm, 1);
	XChangeProperty(dpy, root, esetroot, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&pm, 1);
	XSetWindowBackgroundPixmap(dpy, root, pm);
	XClearWindow(dpy, root);
	/* the pixmap outlives this program, as the root's background */
	XSetCloseDownMode(dpy, RetainPermanent);
	XFlush(dpy);
}

/* ------------------------------------------------------------ the saved choice */

static void
confpath(char *out)
{
	const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
	if (x && *x)
		snprintf(out, PATH_MAX, "%s/platinum/desktop-picture", x);
	else
		snprintf(out, PATH_MAX, "%s/.config/platinum/desktop-picture", h ? h : "/");
}

static int
modeof(const char *s)
{
	if (!strcmp(s, "fit")) return FIT;
	if (!strcmp(s, "fill")) return FILL;
	if (!strcmp(s, "centre") || !strcmp(s, "center")) return CENTRE;
	if (!strcmp(s, "tile")) return TILE;
	die("no such mode \"%s\" (fit, fill, centre or tile)", s);
	return FIT;
}

static const char *modename[] = { "fit", "fill", "centre", "tile" };

int
main(int argc, char *argv[])
{
	char conf[PATH_MAX], file[PATH_MAX] = "", line[PATH_MAX + 16];
	int mode = -1, save = 0, i, W, H;
	Display *dpy;
	Image im = { 0, 0, NULL };
	unsigned char *rgb = NULL;
	FILE *f;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-s"))
			save = 1;
		else if (!strcmp(argv[i], "-m") && i + 1 < argc)
			mode = modeof(argv[++i]);
		else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
			puts("usage: platinum-desktop [-s] [-m fit|fill|centre|tile] [picture]");
			return 0;
		} else if (!realpath(argv[i], file))
			die("%s: %s", argv[i], strerror(errno));
	}
	confpath(conf);
	if (!file[0] && (f = fopen(conf, "r"))) {
		/* "mode<TAB>file" */
		if (fgets(line, sizeof line, f)) {
			char *tab = strchr(line, '\t');
			line[strcspn(line, "\n")] = 0;
			if (tab) {
				*tab = 0;
				if (mode < 0)
					mode = modeof(line);
				snprintf(file, sizeof file, "%s", tab + 1);
			}
		}
		fclose(f);
	}
	if (!file[0])
		snprintf(file, sizeof file, "%s", DEFAULT_PICTURE);
	if (mode < 0)
		mode = FIT;
	if (save) {
		char dir[PATH_MAX], *sl;
		snprintf(dir, sizeof dir, "%s", conf);
		if ((sl = strrchr(dir, '/'))) {
			*sl = 0;
			mkdir(dir, 0755);
		}
		if ((f = fopen(conf, "w"))) {
			fprintf(f, "%s\t%s\n", modename[mode], file);
			fclose(f);
		}
	}

	if (!(dpy = XOpenDisplay(NULL)))
		die("can't open the display");
	W = DisplayWidth(dpy, DefaultScreen(dpy));
	H = DisplayHeight(dpy, DefaultScreen(dpy));
	if (load(file, &im)) {
		rgb = malloc((size_t)W * H * 3);
		if (!rgb)
			die("out of memory");
		compose(&im, mode, W, H, rgb);
	} else
		fprintf(stderr, "platinum-desktop: can't read %s as a PNG or JPEG; plain grey instead\n", file);
	setroot(dpy, rgb, W, H, FALLBACK);
	XCloseDisplay(dpy);
	return 0;
}
