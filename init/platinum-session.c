/*
 * platinum-session USER: start the desktop as USER on this console.
 *
 * rc.console runs it as root, on tty1, which it has made this process's
 * controlling terminal. It becomes USER (with all of USER's groups, so
 * the screen, keyboard and sound are reachable), keeping that terminal:
 * X, started without root, may only switch to the console it runs on if
 * that console is its controlling terminal. (su -c starts the command in
 * a new session, losing it; that's why this exists.)
 *
 * Then it runs startx with Platinum's session, logging to
 * ~/.cache/xsession.log.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void die(const char *what)
{
	fprintf(stderr, "platinum-session: %s: %s\n", what, strerror(errno));
	sleep(5);	/* platinum-init would start us again at once */
	exit(1);
}

int main(int argc, char *argv[])
{
	struct passwd *pw;
	char path[4096];

	if (argc != 2) {
		fprintf(stderr, "usage: platinum-session USER\n");
		return 2;
	}
	if (!(pw = getpwnam(argv[1])))
		die("no such user");

	/* the console and the runtime folder become the user's */
	if (fchown(0, pw->pw_uid, -1) < 0)
		die("console");
	fchmod(0, 0600);
	snprintf(path, sizeof path, "/run/user/%u", (unsigned)pw->pw_uid);
	mkdir("/run/user", 0755);
	if (mkdir(path, 0700) < 0 && errno != EEXIST)
		die(path);
	if (chown(path, pw->pw_uid, pw->pw_gid) < 0)
		die(path);

	if (initgroups(pw->pw_name, pw->pw_gid) < 0 || setgid(pw->pw_gid) < 0 ||
	    setuid(pw->pw_uid) < 0)
		die("becoming the user");

	if (chdir(pw->pw_dir) < 0 && chdir("/") < 0)
		die("chdir");
	clearenv();
	setenv("HOME", pw->pw_dir, 1);
	setenv("USER", pw->pw_name, 1);
	setenv("LOGNAME", pw->pw_name, 1);
	setenv("SHELL", pw->pw_shell && *pw->pw_shell ? pw->pw_shell : "/bin/sh", 1);
	setenv("PATH", "/usr/local/bin:/usr/bin", 1);
	setenv("XDG_RUNTIME_DIR", path, 1);
	setenv("XDG_SESSION_TYPE", "x11", 1);
	setenv("LANG", "en_GB.UTF-8", 0);

	/* ~/.cache/xsession.log gets everything the session says */
	snprintf(path, sizeof path, "%s/.cache", pw->pw_dir);
	mkdir(path, 0700);
	snprintf(path, sizeof path, "%s/.cache/xsession.log", pw->pw_dir);
	int log = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (log >= 0) {
		dup2(log, 1);
		dup2(log, 2);
	}
	execl("/usr/bin/startx", "startx", "/usr/share/platinum/session", "--",
	      "-nolisten", "tcp", "vt1", "-keeptty", (char *)NULL);
	die("startx");
	return 1;
}
