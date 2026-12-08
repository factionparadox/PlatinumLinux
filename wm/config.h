/* platinum-wm configuration. Edit, then rebuild: make && make install */

/* Bar font (ChicagoFLF). Size is in points, so Xft.dpi scales it. */
static const char *barfont = "ChicagoFLF:size=10";

/* Mac OS 9 Platinum palette */
static const char *col_bar      = "#DCDCDC"; /* menu bar grey        */
static const char *col_stripe   = "#CFCFCF"; /* pinstripe            */
static const char *col_text     = "#000000"; /* bar text             */
static const char *col_dim      = "#6E6E6E"; /* secondary bar text   */
static const char *col_line     = "#000000"; /* line under the bar   */
static const char *col_border   = "#000000"; /* floating dialogs     */

static const int   nworkspaces  = 9;    /* stacks */
static const int   statusevery  = 30;   /* seconds between status refreshes */
static const int   floatborder  = 1;    /* px border around floating dialogs */

/* Programs */
#define TERM "platina"
static const char *termcmd[]   = { TERM, NULL };
static const char *homecmd[]   = { TERM, "-c", "platinum-home", "-t", "Home", "-e", "platinum-home", NULL };
static const char *browsercmd[]= { "firefox", NULL };
static const char *searchcmd[] = { "platinum-search", NULL };
static const char *lockcmd[]   = { "platinum-lock", NULL };
static const char *suspendcmd[]= { "platinum-suspend", NULL };
static const char *hibernatecmd[]= { "platinum-hibernate", NULL };
static const char *shotcmd[]   = { "platinum-shot", NULL };
static const char *wificmd[]   = { "platinum-wifi", NULL };
static const char *discoverycmd[] = { "discovery", NULL };
static const char *vesktopcmd[] = { "vesktop", NULL };
static const char *mountcmd[]  = { "platinum-mount", NULL };
static const char *volupcmd[]  = { "platinum-volume", "+5", NULL };
static const char *voldncmd[]  = { "platinum-volume", "-5", NULL };
static const char *volmutecmd[]= { "platinum-volume", "mute", NULL };
static const char *briupcmd[]  = { "platinum-brightness", "+5", NULL };
static const char *bridncmd[]  = { "platinum-brightness", "-5", NULL };
static const char *playercmd[] = { "mpv", "--player-operation-mode=pseudo-gui", NULL };

/* Run on every card change with: <visible pid> [hidden pids...] */
static const char *naphook = "platinum-nap";

#define SUPER Mod4Mask
#define CTRL  ControlMask
#define SHIFT ShiftMask

#define WSKEYS(KEY, N) \
	{ SUPER,         KEY, view,     {.i = N} }, \
	{ SUPER|SHIFT,   KEY, sendtows, {.i = N} },

static const Key keys[] = {
	/* HyperCard Go menu, on Ctrl+Super chords */
	{ CTRL|SUPER,  XK_1,          cardfirst,  {0} },
	{ CTRL|SUPER,  XK_2,          cardprev,   {0} },
	{ CTRL|SUPER,  XK_3,          cardnext,   {0} },
	{ CTRL|SUPER,  XK_4,          cardlast,   {0} },
	{ CTRL|SUPER,  XK_Left,       cardprev,   {0} },
	{ CTRL|SUPER,  XK_Right,      cardnext,   {0} },
	{ CTRL|SUPER,  XK_grave,      back,       {0} },
	{ SUPER,       XK_Tab,        back,       {0} },
	{ CTRL|SUPER,  XK_h,          home,       {0} },
	{ SUPER,       XK_e,          home,       {0} },

	/* Windows and session */
	{ SUPER,       XK_q,          killclient, {0} },
	{ SUPER,       XK_x,          spawn,      {.v = lockcmd} },
	{ SUPER,       XK_z,          spawn,      {.v = suspendcmd} },
	{ SUPER|SHIFT, XK_z,          spawn,      {.v = hibernatecmd} },
	{ SUPER|SHIFT, XK_s,          spawn,      {.v = shotcmd} },
	{ CTRL|SUPER|SHIFT, XK_Escape, quit,      {0} },

	/* Apps */
	{ SUPER,       XK_space,      spawn,      {.v = searchcmd} },
	{ SUPER,       XK_t,          spawn,      {.v = termcmd} },
	{ SUPER,       XK_w,          spawn,      {.v = browsercmd} },
	{ SUPER,       XK_f,          spawn,      {.v = discoverycmd} }, /* F for Finder */
	{ SUPER,       XK_d,          spawn,      {.v = vesktopcmd} },   /* D for Discord */
	{ SUPER,       XK_v,          spawn,      {.v = playercmd} },
	{ CTRL|SUPER,  XK_n,          spawn,      {.v = wificmd} },
	{ CTRL|SUPER,  XK_m,          spawn,      {.v = mountcmd} },

	/* Laptop keys */
	{ 0, XF86XK_AudioRaiseVolume,  spawn, {.v = volupcmd} },
	{ 0, XF86XK_AudioLowerVolume,  spawn, {.v = voldncmd} },
	{ 0, XF86XK_AudioMute,         spawn, {.v = volmutecmd} },
	{ 0, XF86XK_MonBrightnessUp,   spawn, {.v = briupcmd} },
	{ 0, XF86XK_MonBrightnessDown, spawn, {.v = bridncmd} },

	/* Stacks */
	WSKEYS(XK_1, 0) WSKEYS(XK_2, 1) WSKEYS(XK_3, 2)
	WSKEYS(XK_4, 3) WSKEYS(XK_5, 4) WSKEYS(XK_6, 5)
	WSKEYS(XK_7, 6) WSKEYS(XK_8, 7) WSKEYS(XK_9, 8)
};
