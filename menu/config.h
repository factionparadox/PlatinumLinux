/* platinummenu configuration: Mac OS 9 Platinum. Rebuild after editing. */

static int topbar = 1;                      /* -b  option; if 0, appears at bottom */
/* -fn option overrides fonts[0] */
static const char *fonts[] = {
	"ChicagoFLF:size=10",
	"Fira Mono:size=10",
};
static const char *prompt      = NULL;      /* -p  option; prompt left of the input */
static const char *colors[SchemeLast][2] = {
	/*               fg         bg       */
	[SchemeNorm] = { "#000000", "#DCDCDC" },   /* platinum grey   */
	[SchemeSel]  = { "#000000", "#9999FF" },   /* lavender select */
	[SchemeOut]  = { "#000000", "#C6C6C6" },   /* fg is also the dialog border */
};
/* -l option; if nonzero, a vertical list in a centred dialog */
static unsigned int lines      = 0;
/* dialog border and minimum width, in pixels */
static const int borderpx      = 2;
static const int mindialogw    = 800;

/* Characters not considered part of a word while deleting words */
static const char worddelimiters[] = " /?\"&[]";
