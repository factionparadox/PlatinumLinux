/*
 * Startup: Platinum Linux's boot loader.
 *
 * A UEFI program that shows a Mac OS 9 style window listing the kernels in
 * startup.conf, counts down, and starts one, saying what it does as it goes:
 * which file it loads, how big it is, the options it hands to Linux. No
 * file systems of its own, no scripting, no modules: the firmware reads the
 * EFI partition, Startup reads one text file and loads one kernel (Linux's
 * own EFI stub then takes it from there).
 *
 *   \EFI\platinum\startup.conf
 *       # comment
 *       timeout 3                 seconds before the default starts (0: wait)
 *       default 1                 which entry, counting from 1
 *       entry Title | \EFI\platinum\vmlinuz.efi | root=... ro quiet
 *       firmware Firmware settings
 *
 * Keys: Up/Down choose, Return starts, 1-9 start that entry, E edits the
 * chosen entry's options for this start only, F opens the firmware's
 * settings. Any key stops the countdown.
 */
#include <efi.h>
#include <efilib.h>

#define VERSION L"1.0"
#define CONF_PATH L"\\EFI\\platinum\\startup.conf"
#define MAX_ENTRIES 12
#define MAX_LOG 64
#define LINE 160

struct glyph {
	unsigned char w, h;
	signed char left, top;
	unsigned char adv;
	UINT32 rows[48];
};
#include "chicago.h"

/* Platinum's colours */
#define C_DESK    0xdddddd
#define C_FACE    0xdddddd
#define C_LIGHT   0xffffff
#define C_SHADOW  0x888888
#define C_DARK    0x555555
#define C_BLACK   0x000000
#define C_WHITE   0xffffff
#define C_PANEL   0xeeeeee
#define C_STRIPE  0xaaaaaa
#define C_HILITE  0xccccff
#define C_GREY    0x999999

enum { E_LINUX, E_FIRMWARE };

struct entry {
	int kind;
	CHAR16 title[64];
	CHAR16 path[128];
	CHAR16 options[512];
	UINT64 size;      /* bytes, 0 if missing */
	BOOLEAN missing;
};

static EFI_HANDLE self;
static EFI_LOADED_IMAGE *loaded;
static EFI_GRAPHICS_OUTPUT_PROTOCOL *gop;
static EFI_GRAPHICS_OUTPUT_BLT_PIXEL *fb;   /* back buffer */
static UINTN W, H, S = 1;                   /* screen size, scale */

static struct entry entries[MAX_ENTRIES];
static int nentries, chosen, timeout = 3;
static CHAR16 logbuf[MAX_LOG][LINE];
static int nlog;
static CHAR16 footer[LINE];

/* ------------------------------------------------------------ the log */

static UINTN text_width(const CHAR16 *s);
static UINTN log_room;   /* pixels across the log panel, once the screen is known */

static void
push_line(const CHAR16 *s)
{
	if (nlog == MAX_LOG) {
		CopyMem(logbuf[0], logbuf[1], sizeof logbuf[0] * (MAX_LOG - 1));
		nlog--;
	}
	StrnCpy(logbuf[nlog], s, LINE - 1);
	logbuf[nlog++][LINE - 1] = 0;
}

/* adds a line to the log, wrapped at spaces to fit the panel */
static void
logline(const CHAR16 *fmt, ...)
{
	CHAR16 buf[LINE * 4], part[LINE], *p;
	va_list ap;
	va_start(ap, fmt);
	VSPrint(buf, sizeof buf, fmt, ap);
	va_end(ap);
	if (!gop) {   /* text mode: the log is the screen */
		Print(L"%s\n", buf);
		push_line(buf);
		return;
	}
	p = buf;
	for (;;) {
		UINTN n = 0, cut = 0;
		while (p[n] && n < LINE - 1) {
			part[n] = p[n];
			part[n + 1] = 0;
			if (text_width(part) > log_room)
				break;
			if (p[n] == ' ')
				cut = n;
			n++;
		}
		if (!p[n]) {
			push_line(p);
			return;
		}
		if (!cut)
			cut = n;
		CopyMem(part, p, cut * sizeof(CHAR16));
		part[cut] = 0;
		push_line(part);
		p += cut;
		while (*p == ' ') p++;
		/* carry on indented */
		if (*p && p - buf >= 3) {
			p -= 3;
			p[0] = p[1] = p[2] = ' ';
		}
	}
}

/* ------------------------------------------------------------ drawing */

static void
fill(UINTN x, UINTN y, UINTN w, UINTN h, UINT32 rgb)
{
	EFI_GRAPHICS_OUTPUT_BLT_PIXEL p = { rgb & 0xff, (rgb >> 8) & 0xff, (rgb >> 16) & 0xff, 0 };
	UINTN i, j;
	if (x >= W || y >= H)
		return;
	if (x + w > W) w = W - x;
	if (y + h > H) h = H - y;
	for (j = y; j < y + h; j++)
		for (i = x; i < x + w; i++)
			fb[j * W + i] = p;
}

/* a 1-pixel (times the scale) line box */
static void
frame(UINTN x, UINTN y, UINTN w, UINTN h, UINT32 tl, UINT32 br)
{
	fill(x, y, w, S, tl);
	fill(x, y, S, h, tl);
	fill(x, y + h - S, w, S, br);
	fill(x + w - S, y, S, h, br);
}

static UINTN
text_width(const CHAR16 *s)
{
	UINTN w = 0;
	for (; *s; s++) {
		CHAR16 c = *s;
		if (c < 32 || c > 126) c = '?';
		w += chicago_glyphs[c - 32].adv * S;
	}
	return w;
}

/* draws s with its baseline at y; stops before x+maxw (with "...") */
static void
text(UINTN x, UINTN y, const CHAR16 *s, UINT32 rgb, UINTN maxw)
{
	UINTN x0 = x, dots = text_width(L"..."), r, c2;
	for (; *s; s++) {
		CHAR16 c = *s;
		const struct glyph *g;
		if (c < 32 || c > 126) c = '?';
		g = &chicago_glyphs[c - 32];
		if (maxw && x + g->adv * S > x0 + maxw - dots && s[1]) {
			if (x + dots <= x0 + maxw) text(x, y, L"...", rgb, 0);
			return;
		}
		for (r = 0; r < g->h; r++)
			for (c2 = 0; c2 < g->w; c2++)
				if (g->rows[r] & (1u << (31 - c2)))
					fill(x + (g->left + c2) * S, y - (g->top - r) * S, S, S, rgb);
		x += g->adv * S;
	}
}

static void
present(void)
{
	uefi_call_wrapper(gop->Blt, 10, gop, fb, EfiBltBufferToVideo, 0, 0, 0, 0, W, H, 0);
}

/* The window: a Platinum title bar with pinstripes, the list of entries,
 * the log underneath, and a line of hints. */
static void
draw(void)
{
	UINTN lh = chicago_HEIGHT * S, ww, wh, wx, wy, tb = 22 * S, i;
	UINTN lx, ly, lw, lhgt, gx, gy, gw, gh, nl, first, tw;

	if (!gop)
		return;
	ww = 760 * S;
	if (ww > W - 20 * S) ww = W - 20 * S;
	wh = tb + 16 * S + (MAX_ENTRIES > nentries ? nentries : MAX_ENTRIES) * (lh + 4 * S)
	     + 12 * S + 10 * (lh - 2 * S) + 16 * S + lh + 12 * S;
	if (wh > H - 20 * S) wh = H - 20 * S;
	wx = (W - ww) / 2;
	wy = (H - wh) / 2;

	fill(0, 0, W, H, C_DESK);
	/* the window: black outline, light and shadow bevel, grey face */
	fill(wx + 2 * S, wy + 2 * S, ww, wh, C_SHADOW);   /* drop shadow */
	fill(wx, wy, ww, wh, C_FACE);
	frame(wx, wy, ww, wh, C_BLACK, C_BLACK);
	frame(wx + S, wy + S, ww - 2 * S, wh - 2 * S, C_LIGHT, C_SHADOW);

	/* the title bar: pinstripes either side of the title */
	for (i = wy + 5 * S; i + S < wy + tb - 3 * S; i += 2 * S) {
		fill(wx + 6 * S, i, ww - 12 * S, S, C_STRIPE);
		fill(wx + 6 * S, i + S, ww - 12 * S, S, C_LIGHT);
	}
	tw = text_width(L"Platinum Startup");
	fill(wx + (ww - tw) / 2 - 8 * S, wy + 3 * S, tw + 16 * S, tb - 4 * S, C_FACE);
	text(wx + (ww - tw) / 2, wy + 3 * S + chicago_ASCENT * S, L"Platinum Startup", C_BLACK, 0);
	fill(wx + S, wy + tb, ww - 2 * S, S, C_SHADOW);

	/* the list: a sunken white panel */
	lx = wx + 12 * S;
	ly = wy + tb + 10 * S;
	lw = ww - 24 * S;
	lhgt = nentries * (lh + 4 * S) + 6 * S;
	fill(lx, ly, lw, lhgt, C_WHITE);
	frame(lx - S, ly - S, lw + 2 * S, lhgt + 2 * S, C_SHADOW, C_LIGHT);
	for (i = 0; i < (UINTN)nentries; i++) {
		UINTN ey = ly + 3 * S + i * (lh + 4 * S);
		CHAR16 num[8];
		UINT32 col = entries[i].missing ? C_GREY : C_BLACK;
		if ((int)i == chosen)
			fill(lx + 2 * S, ey, lw - 4 * S, lh + 4 * S, C_HILITE);
		SPrint(num, sizeof num, L"%d", (int)i + 1);
		text(lx + 10 * S, ey + 2 * S + chicago_ASCENT * S, num, C_GREY, 0);
		text(lx + 30 * S, ey + 2 * S + chicago_ASCENT * S, entries[i].title, col, lw - 40 * S);
	}

	/* the log: what Startup has done, newest at the bottom */
	gx = lx;
	gy = ly + lhgt + 12 * S;
	gw = lw;
	gh = wy + wh - gy - lh - 18 * S;
	fill(gx, gy, gw, gh, C_PANEL);
	frame(gx - S, gy - S, gw + 2 * S, gh + 2 * S, C_SHADOW, C_LIGHT);
	nl = gh / lh;
	first = nlog > (int)nl ? nlog - nl : 0;
	for (i = first; i < (UINTN)nlog; i++)
		text(gx + 6 * S, gy + 2 * S + (i - first) * lh + chicago_ASCENT * S,
		     logbuf[i], C_DARK, gw - 12 * S);

	/* the footer */
	text(lx, wy + wh - 10 * S, footer, C_BLACK, lw);
	present();
}

/* ------------------------------------------------------------ files */

static EFI_FILE_HANDLE root;

static void *
read_file(const CHAR16 *path, UINTN *len)
{
	EFI_FILE_HANDLE f;
	EFI_FILE_INFO *info;
	void *buf;
	UINTN n;
	EFI_STATUS st;
	if (!root) {
		logline(L"No file system on Startup's own disk.");
		return NULL;
	}
	st = uefi_call_wrapper(root->Open, 5, root, &f, (CHAR16 *)path, EFI_FILE_MODE_READ, 0);
	if (EFI_ERROR(st)) {
		logline(L"Opening %s: %r.", path, st);
		return NULL;
	}
	info = LibFileInfo(f);
	if (!info) {
		uefi_call_wrapper(f->Close, 1, f);
		return NULL;
	}
	n = info->FileSize;
	FreePool(info);
	buf = AllocatePool(n + 1);
	if (buf && uefi_call_wrapper(f->Read, 3, f, &n, buf) == EFI_SUCCESS) {
		((char *)buf)[n] = 0;
		*len = n;
	} else if (buf) {
		FreePool(buf);
		buf = NULL;
	}
	uefi_call_wrapper(f->Close, 1, f);
	return buf;
}

static UINT64
file_size(const CHAR16 *path)
{
	EFI_FILE_HANDLE f;
	EFI_FILE_INFO *info;
	UINT64 n = 0;
	if (!root || uefi_call_wrapper(root->Open, 5, root, &f, (CHAR16 *)path, EFI_FILE_MODE_READ, 0) != EFI_SUCCESS)
		return 0;
	info = LibFileInfo(f);
	if (info) {
		n = info->FileSize;
		FreePool(info);
	}
	uefi_call_wrapper(f->Close, 1, f);
	return n;
}

/* ------------------------------------------------------------ startup.conf */

static void
trim_copy(CHAR16 *dst, UINTN max, const char *s, const char *e)
{
	UINTN n = 0;
	while (s < e && (*s == ' ' || *s == '\t')) s++;
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) e--;
	while (s < e && n + 1 < max) dst[n++] = (CHAR16)(unsigned char)*s++;
	dst[n] = 0;
}

static int
starts(const char *s, const char *word)
{
	while (*word)
		if (*s++ != *word++) return 0;
	return *s == ' ' || *s == '\t';
}

static int
number(const char *s)
{
	int n = 0;
	while (*s == ' ' || *s == '\t') s++;
	while (*s >= '0' && *s <= '9') n = n * 10 + (*s++ - '0');
	return n;
}

static void
read_conf(void)
{
	UINTN len;
	char *buf = read_file(CONF_PATH, &len), *line, *end;
	int def = 1;
	if (!buf) {
		logline(L"Couldn't read %s; only the firmware is on offer.", CONF_PATH);
		entries[0].kind = E_FIRMWARE;
		StrCpy(entries[0].title, L"Firmware settings");
		nentries = 1;
		timeout = 0;
		return;
	}
	for (line = buf; *line; line = *end ? end + 1 : end) {
		for (end = line; *end && *end != '\n'; end++)
			;
		while (*line == ' ' || *line == '\t') line++;
		if (*line == '#' || line == end)
			continue;
		if (starts(line, "timeout"))
			timeout = number(line + 7);
		else if (starts(line, "default"))
			def = number(line + 7);
		else if (starts(line, "firmware") && nentries < MAX_ENTRIES) {
			entries[nentries].kind = E_FIRMWARE;
			trim_copy(entries[nentries].title, 64, line + 8, end);
			nentries++;
		} else if (starts(line, "entry") && nentries < MAX_ENTRIES) {
			char *a = line + 5, *b, *c;
			struct entry *e = &entries[nentries];
			for (b = a; b < end && *b != '|'; b++) ;
			for (c = b < end ? b + 1 : b; c < end && *c != '|'; c++) ;
			if (b >= end)
				continue;
			e->kind = E_LINUX;
			trim_copy(e->title, 64, a, b);
			trim_copy(e->path, 128, b + 1, c);
			trim_copy(e->options, 512, c < end ? c + 1 : c, end);
			nentries++;
		}
	}
	FreePool(buf);
	chosen = (def >= 1 && def <= nentries) ? def - 1 : 0;
	if (timeout > 0)
		logline(L"Read %s: %d entries, default %d after %d second%s.", CONF_PATH,
		        nentries, chosen + 1, timeout, timeout == 1 ? L"" : L"s");
	else
		logline(L"Read %s: %d entries, waiting for a choice.", CONF_PATH, nentries);
}

/* ------------------------------------------------------------ starting */

static void
start_linux(struct entry *e)
{
	EFI_DEVICE_PATH *dp;
	EFI_HANDLE img;
	EFI_LOADED_IMAGE *li;
	EFI_STATUS st;
	UINTN i, n;

	logline(L"Loading %s (%d KB)...", e->path, (int)(e->size / 1024));
	draw();
	dp = FileDevicePath(loaded->DeviceHandle, e->path);
	st = uefi_call_wrapper(BS->LoadImage, 6, FALSE, self, dp, NULL, 0, &img);
	if (EFI_ERROR(st)) {
		logline(L"The firmware wouldn't load it: %r.", st);
		return;
	}
	uefi_call_wrapper(BS->HandleProtocol, 3, img, &LoadedImageProtocol, (void **)&li);
	li->LoadOptions = e->options;
	li->LoadOptionsSize = (StrLen(e->options) + 1) * sizeof(CHAR16);
	logline(L"Options for Linux: %s", e->options[0] ? e->options : L"(none)");
	/* the initrds the kernel's stub will load: say if one's missing */
	for (i = 0, n = StrLen(e->options); i < n; i++) {
		if ((i == 0 || e->options[i - 1] == ' ') && StrnCmp(e->options + i, L"initrd=", 7) == 0) {
			CHAR16 path[128];
			UINTN k = 0;
			UINT64 sz;
			for (i += 7; i < n && e->options[i] != ' ' && k < 127; i++)
				path[k++] = e->options[i] == '/' ? '\\' : e->options[i];
			path[k] = 0;
			sz = file_size(path);
			if (sz)
				logline(L"Initrd %s, %d KB.", path, (int)(sz / 1024));
			else
				logline(L"Initrd %s is missing; Linux will stop.", path);
		}
	}
	logline(L"Handing over to Linux. Goodbye from Startup.");
	SPrint(footer, sizeof footer, L"Starting \"%s\"...", e->title);
	draw();
	st = uefi_call_wrapper(BS->StartImage, 3, img, NULL, NULL);
	/* only back here if the kernel couldn't start */
	uefi_call_wrapper(BS->UnloadImage, 1, img);
	logline(L"Linux came back: %r. Choose again, or F for the firmware.", st);
}

static void
start_firmware(void)
{
	UINT64 ind = 0, sup = 0;
	UINTN sz = sizeof sup;
	EFI_STATUS st;
	st = uefi_call_wrapper(RT->GetVariable, 5, L"OsIndicationsSupported", &EfiGlobalVariable, NULL, &sz, &sup);
	if (EFI_ERROR(st) || !(sup & EFI_OS_INDICATIONS_BOOT_TO_FW_UI)) {
		logline(L"This firmware can't be asked to open its settings; press its key at power-on.");
		return;
	}
	sz = sizeof ind;
	uefi_call_wrapper(RT->GetVariable, 5, L"OsIndications", &EfiGlobalVariable, NULL, &sz, &ind);
	ind |= EFI_OS_INDICATIONS_BOOT_TO_FW_UI;
	uefi_call_wrapper(RT->SetVariable, 5, L"OsIndications", &EfiGlobalVariable,
	                  EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
	                  sizeof ind, &ind);
	logline(L"Restarting into the firmware's settings...");
	draw();
	uefi_call_wrapper(RT->ResetSystem, 4, EfiResetCold, EFI_SUCCESS, 0, NULL);
}

static void
start(int i)
{
	struct entry *e = &entries[i];
	if (e->kind == E_FIRMWARE) {
		start_firmware();
		return;
	}
	if (e->missing) {
		logline(L"%s isn't there, so \"%s\" can't start.", e->path, e->title);
		return;
	}
	start_linux(e);
}

/* E: edit the chosen entry's options, for this start only */
static void
edit(void)
{
	struct entry *e = &entries[chosen];
	EFI_INPUT_KEY k;
	UINTN n;
	if (e->kind != E_LINUX)
		return;
	for (;;) {
		n = StrLen(e->options);
		SPrint(footer, sizeof footer, L"Options: %s_", n > 60 ? e->options + n - 60 : e->options);
		draw();
		WaitForSingleEvent(ST->ConIn->WaitForKey, 0);
		if (uefi_call_wrapper(ST->ConIn->ReadKeyStroke, 2, ST->ConIn, &k) != EFI_SUCCESS)
			continue;
		if (k.ScanCode == SCAN_ESC) {
			SPrint(footer, sizeof footer, L"Up/Down choose   Return start   E options   F firmware");
			return;
		}
		if (k.UnicodeChar == CHAR_CARRIAGE_RETURN) {
			logline(L"Options changed for this start.");
			start(chosen);
			return;
		}
		if (k.UnicodeChar == CHAR_BACKSPACE && n > 0)
			e->options[n - 1] = 0;
		else if (k.UnicodeChar >= 32 && k.UnicodeChar < 127 && n + 1 < 512) {
			e->options[n] = k.UnicodeChar;
			e->options[n + 1] = 0;
		}
	}
}

/* ------------------------------------------------------------ main */

static void
setup_screen(void)
{
	EFI_STATUS st = LibLocateProtocol(&GraphicsOutputProtocol, (void **)&gop);
	if (EFI_ERROR(st) || !gop) {
		gop = NULL;
		return;
	}
	W = gop->Mode->Info->HorizontalResolution;
	H = gop->Mode->Info->VerticalResolution;
	S = H >= 2100 ? 3 : H >= 1300 ? 2 : 1;
	log_room = (W - 20 * S < 760 * S ? W - 20 * S : 760 * S) - 36 * S;
	fb = AllocatePool(W * H * sizeof *fb);
	if (!fb)
		gop = NULL;
}

EFI_STATUS
efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *systab)
{
	EFI_EVENT tick, ev[2];
	EFI_INPUT_KEY k;
	int i, left;

	InitializeLib(image, systab);
	self = image;
	uefi_call_wrapper(BS->SetWatchdogTimer, 4, 0, 0, 0, NULL);
	uefi_call_wrapper(BS->HandleProtocol, 3, image, &LoadedImageProtocol, (void **)&loaded);
	setup_screen();
	{
		EFI_FILE_IO_INTERFACE *vol;
		EFI_STATUS st = uefi_call_wrapper(BS->HandleProtocol, 3, loaded->DeviceHandle, &FileSystemProtocol, (void **)&vol);
		if (!EFI_ERROR(st))
			st = uefi_call_wrapper(vol->OpenVolume, 2, vol, &root);
		if (EFI_ERROR(st)) {
			root = NULL;
			logline(L"Startup's own disk has no file system the firmware can read: %r.", st);
		}
	}

	logline(L"Startup %s, Platinum Linux's boot loader.", VERSION);
	logline(L"Firmware: %s, revision %d.%d.", ST->FirmwareVendor,
	        ST->FirmwareRevision >> 16, ST->FirmwareRevision & 0xffff);
	if (gop)
		logline(L"Screen: %dx%d, drawn %dx.", (int)W, (int)H, (int)S);
	else
		logline(L"No graphics; this is the text version.");
	read_conf();
	for (i = 0; i < nentries; i++) {
		struct entry *e = &entries[i];
		if (e->kind != E_LINUX)
			continue;
		e->size = file_size(e->path);
		e->missing = e->size == 0;
		if (e->missing)
			logline(L"%d. %s: %s is missing.", i + 1, e->title, e->path);
		else
			logline(L"%d. %s: %s, %d KB.", i + 1, e->title, e->path, (int)(e->size / 1024));
	}
	if (entries[chosen].missing)
		timeout = 0;

	if (!gop) {
		Print(L"\nChoose with a number:\n");
		for (i = 0; i < nentries; i++)
			Print(L"  %d. %s\n", i + 1, entries[i].title);
	}

	uefi_call_wrapper(BS->CreateEvent, 5, EVT_TIMER, 0, NULL, NULL, &tick);
	left = timeout;
	if (left > 0)
		uefi_call_wrapper(BS->SetTimer, 3, tick, TimerPeriodic, 10000000);
	for (;;) {
		UINTN which;
		if (left > 0)
			SPrint(footer, sizeof footer, L"Starting \"%s\" in %d...   (any key to wait)",
			       entries[chosen].title, left);
		else
			SPrint(footer, sizeof footer, L"Up/Down choose   Return start   E options   F firmware");
		draw();
		ev[0] = ST->ConIn->WaitForKey;
		ev[1] = tick;
		uefi_call_wrapper(BS->WaitForEvent, 3, left > 0 ? 2 : 1, ev, &which);
		if (which == 1) {
			if (--left == 0) {
				uefi_call_wrapper(BS->SetTimer, 3, tick, TimerCancel, 0);
				start(chosen);
			}
			continue;
		}
		if (uefi_call_wrapper(ST->ConIn->ReadKeyStroke, 2, ST->ConIn, &k) != EFI_SUCCESS)
			continue;
		if (left > 0) {
			left = 0;
			uefi_call_wrapper(BS->SetTimer, 3, tick, TimerCancel, 0);
		}
		if (k.ScanCode == SCAN_UP && chosen > 0)
			chosen--;
		else if (k.ScanCode == SCAN_DOWN && chosen + 1 < nentries)
			chosen++;
		else if (k.UnicodeChar == CHAR_CARRIAGE_RETURN)
			start(chosen);
		else if (k.UnicodeChar >= '1' && k.UnicodeChar <= '9' && k.UnicodeChar - '1' < nentries) {
			chosen = k.UnicodeChar - '1';
			start(chosen);
		} else if (k.UnicodeChar == 'e' || k.UnicodeChar == 'E')
			edit();
		else if (k.UnicodeChar == 'f' || k.UnicodeChar == 'F')
			start_firmware();
	}
	return EFI_SUCCESS;
}
