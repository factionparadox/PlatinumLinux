/* Discovery settings. Sizes are at 1x; Discovery doubles them on a HiDPI
 * screen (1300 pixels tall or more), as Startup does. */

/* fonts: Chicago for window titles and menus, and for icon labels */
static const char *titlefont = "ChicagoFLF:pixelsize=12:antialias=true";
static const char *labelfont = "ChicagoFLF:pixelsize=11:antialias=true";

/* the desktop behind the windows: Mac OS 9's default blue-violet */
static const char *col_desktop  = "#6670A8";
/* Platinum */
static const char *col_face     = "#DDDDDD"; /* window frame, title bar   */
static const char *col_light    = "#FFFFFF"; /* bevel highlight           */
static const char *col_shadow   = "#888888"; /* bevel shadow              */
static const char *col_dark     = "#555555"; /* boxes, arrows             */
static const char *col_black    = "#000000";
static const char *col_stripe   = "#AAAAAA"; /* title-bar pinstripes      */
static const char *col_dimtext  = "#808080"; /* inactive titles           */
static const char *col_content  = "#FFFFFF"; /* inside a window           */
static const char *col_hilite   = "#CCCCFF"; /* selected rows, drop target */
static const char *col_sorted   = "#C4C4C4"; /* the sorted list column    */
static const char *col_track    = "#BBBBBB"; /* scroll bar track          */

/* where the icons come from (32 and 16 pixel sizes are used) */
static const char *icondir = "/usr/share/icons/RetroismIcons";

/* what opens files (folders open in Discovery itself) */
static const char *opencmd = "platinum-open";

/* double-click time, milliseconds */
static const int dbltime = 400;
