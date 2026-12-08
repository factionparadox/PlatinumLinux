/*
 * platinum-init: Platinum Linux's init. PID 1 in one small file.
 *
 * As PID 1 it:
 *   1. runs /etc/platinum/rc.boot once and waits for it
 *   2. keeps /etc/platinum/rc.console running (the login on tty1),
 *      starting it again whenever it exits
 *   3. reaps every orphaned process
 *   4. on a signal, runs /etc/platinum/rc.shutdown, stops everything,
 *      syncs, and powers off or restarts
 *
 * Signals (same as busybox init, so tools that know it work):
 *   SIGUSR2 power off    SIGTERM, SIGINT (Ctrl+Alt+Del) restart    SIGUSR1 halt
 *
 * Run as anything else it is the remote control:
 *   platinum-init poweroff | reboot | halt
 * and it answers to those names through links (poweroff, reboot, halt).
 *
 * No runlevels, no service manager, no configuration language: the three
 * rc files are ordinary shell scripts.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define RC_BOOT     "/etc/platinum/rc.boot"
#define RC_CONSOLE  "/etc/platinum/rc.console"
#define RC_SHUTDOWN "/etc/platinum/rc.shutdown"

static volatile sig_atomic_t wanted;   /* signal asking for shutdown, or 0 */

static void on_signal(int sig) { wanted = sig; }

static void say(const char *msg)
{
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_CLOEXEC);
	if (fd < 0)
		return;
	dprintf(fd, "platinum-init: %s\n", msg);
	close(fd);
}

/* start a script in its own session; console says whether it owns the tty */
static pid_t spawn(const char *path, int console)
{
	sigset_t none;
	pid_t pid = fork();

	if (pid != 0)
		return pid;
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	signal(SIGINT, SIG_DFL); signal(SIGTERM, SIG_DFL);
	signal(SIGUSR1, SIG_DFL); signal(SIGUSR2, SIG_DFL);
	setsid();
	if (console) {
		int fd = open("/dev/console", O_RDWR);
		if (fd >= 0) {
			dup2(fd, 0); dup2(fd, 1); dup2(fd, 2);
			if (fd > 2)
				close(fd);
		}
	}
	execl(path, path, (char *)NULL);
	_exit(127);
}

/* run a script and wait for it, still reaping anything else that exits */
static void run_and_wait(const char *path)
{
	pid_t pid = spawn(path, 1), got;

	if (pid < 0)
		return;
	do {
		got = wait(NULL);
	} while (got != pid && !(got < 0 && errno == ECHILD));
}

static void nap(long ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
	while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
		;
}

static void shut_down(int sig)
{
	say(sig == SIGUSR2 ? "powering off" : sig == SIGUSR1 ? "halting" : "restarting");
	if (access(RC_SHUTDOWN, X_OK) == 0)
		run_and_wait(RC_SHUTDOWN);
	kill(-1, SIGTERM);
	nap(2000);
	kill(-1, SIGKILL);
	while (waitpid(-1, NULL, WNOHANG) > 0)
		;
	sync();
	reboot(sig == SIGUSR2 ? RB_POWER_OFF : sig == SIGUSR1 ? RB_HALT_SYSTEM : RB_AUTOBOOT);
	for (;;)            /* reboot() failed (not really PID 1 of the machine) */
		pause();
}

static int remote(const char *what)
{
	int sig = !strcmp(what, "poweroff") ? SIGUSR2 :
	          !strcmp(what, "reboot")   ? SIGTERM :
	          !strcmp(what, "halt")     ? SIGUSR1 : 0;

	if (!sig) {
		fprintf(stderr, "usage: platinum-init poweroff | reboot | halt\n");
		return 1;
	}
	if (kill(1, sig) < 0) {
		/* an ordinary user: doas lets the wheel group do exactly this
		 * without a password (see /etc/doas.conf) */
		if (errno == EPERM && geteuid() != 0) {
			execl("/usr/bin/doas", "doas", "-n", "/usr/bin/platinum-init", what, (char *)NULL);
			fprintf(stderr, "platinum-init: only root can do that\n");
			return 1;
		}
		perror("platinum-init");
		return 1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *name = strrchr(argv[0], '/');
	struct sigaction sa;
	sigset_t block, none;
	pid_t console = -1;
	time_t last = 0;
	int quick = 0;

	name = name ? name + 1 : argv[0];
	if (getpid() != 1)
		return remote(!strcmp(name, "poweroff") || !strcmp(name, "reboot") ||
		              !strcmp(name, "halt") ? name : argc > 1 ? argv[1] : "");

	/* Started by an initramfs that didn't bring /dev along (some initramfs
	 * switches root without it): mount the device folder ourselves, and
	 * talk to the console rather than wherever the initramfs pointed us */
	if (access("/dev/console", F_OK) < 0) {
		mkdir("/dev", 0755);
		mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, "mode=0755");
	}
	{
		int fd = open("/dev/console", O_RDWR | O_NOCTTY);
		if (fd >= 0) {
			dup2(fd, 0); dup2(fd, 1); dup2(fd, 2);
			if (fd > 2)
				close(fd);
		}
	}

	/* Ctrl+Alt+Del sends us SIGINT instead of restarting the machine itself */
	reboot(RB_DISABLE_CAD);

	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_signal;
	sigaction(SIGINT, &sa, NULL);  sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGUSR1, &sa, NULL); sigaction(SIGUSR2, &sa, NULL);

	/* shutdown signals are only taken at one place: sigsuspend below */
	sigemptyset(&none);
	sigemptyset(&block);
	sigaddset(&block, SIGINT);  sigaddset(&block, SIGTERM);
	sigaddset(&block, SIGUSR1); sigaddset(&block, SIGUSR2);
	sigaddset(&block, SIGCHLD);
	sigprocmask(SIG_BLOCK, &block, NULL);
	sa.sa_handler = on_signal;      /* SIGCHLD just has to wake sigsuspend */
	sigaction(SIGCHLD, &sa, NULL);

	setenv("PATH", "/usr/bin:/usr/sbin:/bin:/sbin", 1);
	if (chdir("/") < 0)
		say("cannot chdir to /");
	run_and_wait(RC_BOOT);

	for (;;) {
		pid_t pid;

		while ((pid = waitpid(-1, NULL, WNOHANG)) > 0)
			if (pid == console)
				console = -1;
		if (wanted && wanted != SIGCHLD)
			shut_down(wanted);
		wanted = 0;
		if (console < 0) {
			/* a console that dies at once, over and over, gets a pause */
			time_t now = time(NULL);
			quick = (now - last < 2) ? quick + 1 : 0;
			last = now;
			if (quick >= 5) {
				say(RC_CONSOLE " keeps exiting; trying again in 10 seconds");
				sigprocmask(SIG_SETMASK, &none, NULL);
				nap(10000);
				sigprocmask(SIG_BLOCK, &block, NULL);
				quick = 0;
				if (wanted && wanted != SIGCHLD)
					continue;
			}
			console = spawn(RC_CONSOLE, 0);
		}
		if (!wanted)
			sigsuspend(&none);
	}
}
