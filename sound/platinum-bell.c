/* platinum-bell: Platinum's alert sound.
 *
 * Every X bell (a terminal's beep, the lock screen refusing a password)
 * plays the alert sound instead of the PC speaker's buzz, the way a
 * classic Mac played its chosen alert. Runs for the whole session.
 * The sound itself is played by "platinum-sound alert".
 */
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

int
main(void)
{
	int xkbev, xkberr, major = XkbMajorVersion, minor = XkbMinorVersion;
	struct timespec last = {0, 0}, now;
	Display *dpy;
	XEvent ev;

	signal(SIGCHLD, SIG_IGN); /* no zombies from the players */
	dpy = XkbOpenDisplay(NULL, &xkbev, &xkberr, &major, &minor, NULL);
	if (!dpy) {
		fputs("platinum-bell: can't open the display\n", stderr);
		return 1;
	}
	/* the server stays quiet; we're told about each bell instead */
	XkbChangeEnabledControls(dpy, XkbUseCoreKbd, XkbAudibleBellMask, 0);
	XkbSelectEvents(dpy, XkbUseCoreKbd, XkbBellNotifyMask, XkbBellNotifyMask);
	XSync(dpy, False);

	for (;;) {
		XNextEvent(dpy, &ev);
		if (ev.type != xkbev || ((XkbAnyEvent *)&ev)->xkb_type != XkbBellNotify)
			continue;
		/* a burst of bells (a terminal printing a binary) is one sound */
		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((last.tv_sec || last.tv_nsec) && (now.tv_sec - last.tv_sec) * 1000000000L
		    + now.tv_nsec - last.tv_nsec < 300000000L)
			continue;
		last = now;
		if (fork() == 0) {
			signal(SIGCHLD, SIG_DFL); /* the player's own children are its business */
			close(ConnectionNumber(dpy));
			execlp("platinum-sound", "platinum-sound", "alert", (char *)NULL);
			_exit(127);
		}
	}
}
