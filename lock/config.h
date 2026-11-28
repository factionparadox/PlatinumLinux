/* platinum-lock configuration: Mac OS 9 Platinum. Rebuild after editing. */

static const char *titlefont = "ChicagoFLF:size=11";
static const char *bodyfont  = "ChicagoFLF:size=10";
static const char *locktitle = "Platinum Linux";

static const char *col_desktop = "#C6C6C6";  /* behind the dialog */
static const char *col_stripe  = "#BEBEBE";  /* faint pinstripes  */
static const char *col_face    = "#DCDCDC";  /* dialog grey       */
static const char *col_light   = "#FFFFFF";  /* bevel highlight   */
static const char *col_shadow  = "#8F8F8F";  /* bevel shadow      */
static const char *col_field   = "#F4F4F4";  /* password box      */
static const char *col_text    = "#000000";
static const char *col_dim     = "#4A4A4A";
static const char *col_error   = "#AA0000";

/* PAM services: /etc/pam.d/platinum-lock and platinum-lock-fingerprint */
static const char *passservice = "platinum-lock";
static const char *fpservice   = "platinum-lock-fingerprint";
static const int usefingerprint = 1;
