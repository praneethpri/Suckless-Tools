/* See LICENSE file for license details. */
#define _XOPEN_SOURCE 500
#if HAVE_SHADOW_H
#include <shadow.h>
#endif

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <X11/extensions/Xrandr.h>
#include <X11/keysym.h>
#include <X11/Xlib.h>
#include <X11/Xft/Xft.h>
#include <fontconfig/fcfreetype.h>
#include <X11/Xutil.h>
#include <Imlib2.h>

#include "arg.h"
#include "util.h"

char *argv0;

enum {
	INIT,
	INPUT,
	FAILED,
	NUMCOLS
};

struct lock {
	int screen;
	Window root, win;
	Pixmap pmap, backgrounds[NUMCOLS];
	XftFont *font;
	unsigned long colors[NUMCOLS];
};

struct xrandr {
	int active;
	int evbase;
	int errbase;
};

#include "config.h"

static void
die(const char *errstr, ...)
{
	va_list ap;

	va_start(ap, errstr);
	vfprintf(stderr, errstr, ap);
	va_end(ap);
	exit(1);
}

#ifdef __linux__
#include <fcntl.h>
#include <linux/oom.h>

static void
dontkillme(void)
{
	FILE *f;
	const char oomfile[] = "/proc/self/oom_score_adj";

	if (!(f = fopen(oomfile, "w"))) {
		if (errno == ENOENT)
			return;
		die("slock: fopen %s: %s\n", oomfile, strerror(errno));
	}
	fprintf(f, "%d", OOM_SCORE_ADJ_MIN);
	if (fclose(f)) {
		if (errno == EACCES)
			die("slock: unable to disable OOM killer. "
			    "Make sure to suid or sgid slock.\n");
		else
			die("slock: fclose %s: %s\n", oomfile, strerror(errno));
	}
}
#endif

static const char *
gethash(void)
{
	const char *hash;
	struct passwd *pw;

	/* Check if the current user has a password entry */
	errno = 0;
	if (!(pw = getpwuid(getuid()))) {
		if (errno)
			die("slock: getpwuid: %s\n", strerror(errno));
		else
			die("slock: cannot retrieve password entry\n");
	}
	hash = pw->pw_passwd;

#if HAVE_SHADOW_H
	if (!strcmp(hash, "x")) {
		struct spwd *sp;
		if (!(sp = getspnam(pw->pw_name)))
			die("slock: getspnam: cannot retrieve shadow entry. "
			    "Make sure to suid or sgid slock.\n");
		hash = sp->sp_pwdp;
	}
#else
	if (!strcmp(hash, "*")) {
#ifdef __OpenBSD__
		if (!(pw = getpwuid_shadow(getuid())))
			die("slock: getpwnam_shadow: cannot retrieve shadow entry. "
			    "Make sure to suid or sgid slock.\n");
		hash = pw->pw_passwd;
#else
		die("slock: getpwuid: cannot retrieve shadow entry. "
		    "Make sure to suid or sgid slock.\n");
#endif /* __OpenBSD__ */
	}
#endif /* HAVE_SHADOW_H */

	return hash;
}

static XftFont *
openbannerfont(Display *dpy, int screen, FT_Face face)
{
	FcPattern *pattern;
	XftFont *font;

	if (!FcInit())
		return NULL;
	if (!face)
		return XftFontOpen(dpy, screen, XFT_FAMILY, XftTypeString, bannerfont,
		                   XFT_SIZE, XftTypeDouble, bannerfontsize, NULL);
	if (!(pattern = FcPatternCreate()))
		return NULL;
	FcPatternAddFTFace(pattern, FC_FT_FACE, face);
	FcPatternAddDouble(pattern, FC_SIZE, bannerfontsize);
	XftDefaultSubstitute(dpy, screen, pattern);
	FcDefaultSubstitute(pattern);
	if (!(font = XftFontOpenPattern(dpy, pattern)))
		FcPatternDestroy(pattern);
	return font;
}

static void
setbackground(Display *dpy, struct lock *lock, int color)
{
	if (lock->backgrounds[color])
		XSetWindowBackgroundPixmap(dpy, lock->win, lock->backgrounds[color]);
	else
		XSetWindowBackground(dpy, lock->win, lock->colors[color]);
	XClearWindow(dpy, lock->win);
}

static void
renderbackground(Display *dpy, struct lock *lock, Imlib_Image image,
                 int width, int height)
{
	static const char *const messages[NUMCOLS] = {
		[INPUT] = "Listning...",
		[FAILED] = "Password Incorrect",
	};
	int screen = lock->screen;
	int depth = DefaultDepth(dpy, screen);
	int state, bannerwidth, bannerheight, x, y;
	XftFont *font = lock->font;
	XftDraw *draw;
	XGlyphInfo extents;
	XftColor text = {
		.pixel = WhitePixel(dpy, screen),
		.color = { 0xffff, 0xffff, 0xffff, 0xffff },
	};
	Pixmap *backgrounds = lock->backgrounds;
	GC gc;

	for (state = INIT; state < NUMCOLS; state++) {
		if (backgrounds[state])
			XFreePixmap(dpy, backgrounds[state]);
		backgrounds[state] = XCreatePixmap(dpy, lock->win, width, height, depth);
	}

	gc = XCreateGC(dpy, backgrounds[INIT], 0, NULL);
	XSetForeground(dpy, gc, lock->colors[INIT]);
	XFillRectangle(dpy, backgrounds[INIT], gc, 0, 0, width, height);
	if (image) {
		imlib_context_set_display(dpy);
		imlib_context_set_visual(DefaultVisual(dpy, screen));
		imlib_context_set_colormap(DefaultColormap(dpy, screen));
		imlib_context_set_drawable(backgrounds[INIT]);
		imlib_context_set_image(image);
		imlib_render_image_on_drawable_at_size(0, 0, width, height);
	}

	for (state = INPUT; state < NUMCOLS; state++) {
		XCopyArea(dpy, backgrounds[INIT], backgrounds[state], gc,
		          0, 0, width, height, 0, 0);
		if (!font)
			continue;

		const FcChar8 *message = (const FcChar8 *)messages[state];
		int length = strlen(messages[state]);

		XftTextExtentsUtf8(dpy, font, message, length, &extents);
		bannerwidth = extents.width + 40;
		bannerheight = extents.height + 24;
		x = (width - bannerwidth) / 2;
		y = (height - bannerheight) / 2;
		XSetForeground(dpy, gc, lock->colors[state]);
		XFillRectangle(dpy, backgrounds[state], gc, x, y, bannerwidth, bannerheight);

		draw = XftDrawCreate(dpy, backgrounds[state],
		                     DefaultVisual(dpy, screen),
		                     DefaultColormap(dpy, screen));
		if (draw) {
			XftDrawStringUtf8(draw, &text, font, x + 20 + extents.x,
			                  y + 12 + extents.y, message, length);
			XftDrawDestroy(draw);
		}
	}
	XFreeGC(dpy, gc);
}

static void
readpw(Display *dpy, struct xrandr *rr, struct lock **locks, int nscreens,
       const char *hash, Imlib_Image image)
{
	XRRScreenChangeNotifyEvent *rre;
	char buf[32], passwd[256], *inputhash;
	int num, screen, running, failure, oldc;
	unsigned int len;
	int color;
	KeySym ksym;
	XEvent ev;

	len = 0;
	running = 1;
	failure = 0;
	oldc = INIT;

	while (running && !XNextEvent(dpy, &ev)) {
		if (ev.type == KeyPress) {
			explicit_bzero(&buf, sizeof(buf));
			num = XLookupString(&ev.xkey, buf, sizeof(buf), &ksym, 0);
			if (IsKeypadKey(ksym)) {
				if (ksym == XK_KP_Enter)
					ksym = XK_Return;
				else if (ksym >= XK_KP_0 && ksym <= XK_KP_9)
					ksym = (ksym - XK_KP_0) + XK_0;
			}
			if (IsFunctionKey(ksym) ||
			    IsKeypadKey(ksym) ||
			    IsMiscFunctionKey(ksym) ||
			    IsPFKey(ksym) ||
			    IsPrivateKeypadKey(ksym))
				continue;
			switch (ksym) {
			case XK_Return:
				passwd[len] = '\0';
				errno = 0;
				if (!(inputhash = crypt(passwd, hash)))
					fprintf(stderr, "slock: crypt: %s\n", strerror(errno));
				else
					running = !!strcmp(inputhash, hash);
				if (running) {
					XBell(dpy, 100);
					failure = 1;
				}
				explicit_bzero(&passwd, sizeof(passwd));
				len = 0;
				break;
			case XK_Escape:
				explicit_bzero(&passwd, sizeof(passwd));
				len = 0;
				break;
			case XK_BackSpace:
				if (len)
					passwd[--len] = '\0';
				break;
			default:
				if (num && !iscntrl((int)buf[0]) &&
				    (len + num < sizeof(passwd))) {
					memcpy(passwd + len, buf, num);
					len += num;
					failure = 0;
				} else if (buf[0] == '\025') { /* ctrl-u clears input */
					explicit_bzero(&passwd, sizeof(passwd));
					len = 0;
				}
				break;
			}
			color = len ? INPUT : (failure ? FAILED : INIT);
			if (running && oldc != color) {
				for (screen = 0; screen < nscreens; screen++)
					setbackground(dpy, locks[screen], color);
				oldc = color;
			}
		} else if (rr->active && ev.type == rr->evbase + RRScreenChangeNotify) {
			rre = (XRRScreenChangeNotifyEvent*)&ev;
			for (screen = 0; screen < nscreens; screen++) {
				if (locks[screen]->win == rre->window) {
					int rotated = rre->rotation == RR_Rotate_90 ||
					              rre->rotation == RR_Rotate_270;
					int width = rotated ? rre->height : rre->width;
					int height = rotated ? rre->width : rre->height;

					XResizeWindow(dpy, locks[screen]->win, width, height);
					renderbackground(dpy, locks[screen], image, width, height);
					setbackground(dpy, locks[screen], oldc);
					break;
				}
			}
		} else {
			for (screen = 0; screen < nscreens; screen++)
				XRaiseWindow(dpy, locks[screen]->win);
		}
	}
}

static struct lock *
lockscreen(Display *dpy, struct xrandr *rr, int screen, Imlib_Image image,
           XftFont *font)
{
	char curs[] = {0, 0, 0, 0, 0, 0, 0, 0};
	int i, ptgrab, kbgrab;
	struct lock *lock;
	XColor color, dummy;
	XSetWindowAttributes wa;
	Cursor invisible;

	if (dpy == NULL || screen < 0 || !(lock = calloc(1, sizeof(struct lock))))
		return NULL;

	lock->screen = screen;
	lock->font = font;
	lock->root = RootWindow(dpy, lock->screen);

	for (i = 0; i < NUMCOLS; i++) {
		XAllocNamedColor(dpy, DefaultColormap(dpy, lock->screen),
		                 colorname[i], &color, &dummy);
		lock->colors[i] = color.pixel;
	}

	/* init */
	wa.override_redirect = 1;
	wa.background_pixel = lock->colors[INIT];
	lock->win = XCreateWindow(dpy, lock->root, 0, 0,
	                          DisplayWidth(dpy, lock->screen),
	                          DisplayHeight(dpy, lock->screen),
	                          0, DefaultDepth(dpy, lock->screen),
	                          CopyFromParent,
	                          DefaultVisual(dpy, lock->screen),
	                          CWOverrideRedirect | CWBackPixel, &wa);
	lock->pmap = XCreateBitmapFromData(dpy, lock->win, curs, 8, 8);
	invisible = XCreatePixmapCursor(dpy, lock->pmap, lock->pmap,
	                                &color, &color, 0, 0);
	XDefineCursor(dpy, lock->win, invisible);

	renderbackground(dpy, lock, image, DisplayWidth(dpy, screen),
	                 DisplayHeight(dpy, screen));
	setbackground(dpy, lock, INIT);

	/* Try to grab mouse pointer *and* keyboard for 600ms, else fail the lock */
	for (i = 0, ptgrab = kbgrab = -1; i < 6; i++) {
		if (ptgrab != GrabSuccess) {
			ptgrab = XGrabPointer(dpy, lock->root, False,
			                      ButtonPressMask | ButtonReleaseMask |
			                      PointerMotionMask, GrabModeAsync,
			                      GrabModeAsync, None, invisible, CurrentTime);
		}
		if (kbgrab != GrabSuccess) {
			kbgrab = XGrabKeyboard(dpy, lock->root, True,
			                       GrabModeAsync, GrabModeAsync, CurrentTime);
		}

		/* input is grabbed: we can lock the screen */
		if (ptgrab == GrabSuccess && kbgrab == GrabSuccess) {
			XMapRaised(dpy, lock->win);
			if (rr->active)
				XRRSelectInput(dpy, lock->win, RRScreenChangeNotifyMask);

			XSelectInput(dpy, lock->root, SubstructureNotifyMask);
			return lock;
		}

		/* retry on AlreadyGrabbed but fail on other errors */
		if ((ptgrab != AlreadyGrabbed && ptgrab != GrabSuccess) ||
		    (kbgrab != AlreadyGrabbed && kbgrab != GrabSuccess))
			break;

		usleep(100000);
	}

	/* we couldn't grab all input: fail out */
	if (ptgrab != GrabSuccess)
		fprintf(stderr, "slock: unable to grab mouse pointer for screen %d\n",
		        screen);
	if (kbgrab != GrabSuccess)
		fprintf(stderr, "slock: unable to grab keyboard for screen %d\n",
		        screen);
	return NULL;
}

static void
usage(void)
{
	die("usage: slock [-v] [cmd [arg ...]]\n");
}

int
main(int argc, char **argv) {
	struct xrandr rr;
	struct lock **locks;
	struct passwd *pwd;
	struct group *grp;
	uid_t duid, euid;
	gid_t dgid;
	const char *hash;
	Display *dpy;
	int s, nlocks, nscreens, imgfd, fontfd;
	struct stat fontstat;
	void *fontdata = MAP_FAILED;
	FT_Library freetype = NULL;
	FT_Face face = NULL;
	Imlib_Image image = NULL;

	ARGBEGIN {
	case 'v':
		puts("slock-"VERSION);
		return 0;
	default:
		usage();
	} ARGEND

	/* validate drop-user and -group */
	errno = 0;
	if (!(pwd = getpwnam(user)))
		die("slock: getpwnam %s: %s\n", user,
		    errno ? strerror(errno) : "user entry not found");
	duid = pwd->pw_uid;
	errno = 0;
	if (!(grp = getgrnam(group)))
		die("slock: getgrnam %s: %s\n", group,
		    errno ? strerror(errno) : "group entry not found");
	dgid = grp->gr_gid;

#ifdef __linux__
	dontkillme();
#endif

	hash = gethash();
	errno = 0;
	if (!crypt("", hash))
		die("slock: crypt: %s\n", strerror(errno));

	if (!(dpy = XOpenDisplay(NULL)))
		die("slock: cannot open display\n");

	nscreens = ScreenCount(dpy);
	/* Open private assets as the invoking user, then drop privileges before parsing. */
	euid = geteuid();
	if (seteuid(getuid()) < 0)
		die("slock: seteuid: %s\n", strerror(errno));
	imgfd = open(imgpath, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (imgfd < 0)
		fprintf(stderr, "slock: %s: %s\n", imgpath, strerror(errno));
	fontfd = open(bannerfontfile, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (seteuid(euid) < 0)
		die("slock: seteuid: %s\n", strerror(errno));

	/* drop privileges */
	if (setgroups(0, NULL) < 0)
		die("slock: setgroups: %s\n", strerror(errno));
	if (setgid(dgid) < 0)
		die("slock: setgid: %s\n", strerror(errno));
	if (setuid(duid) < 0)
		die("slock: setuid: %s\n", strerror(errno));

	if (imgfd >= 0 && !(image = imlib_load_image_fd(imgfd, imgpath)))
		fprintf(stderr, "slock: unable to decode %s\n", imgpath);

	if (fontfd >= 0) {
		if (fstat(fontfd, &fontstat) == 0 && S_ISREG(fontstat.st_mode) &&
		    fontstat.st_size > 0 && !FT_Init_FreeType(&freetype)) {
			fontdata = mmap(NULL, fontstat.st_size, PROT_READ, MAP_PRIVATE, fontfd, 0);
			if (fontdata != MAP_FAILED)
				FT_New_Memory_Face(freetype, fontdata, fontstat.st_size, 0, &face);
		}
		close(fontfd);
	}

	/* check for Xrandr support */
	rr.active = XRRQueryExtension(dpy, &rr.evbase, &rr.errbase);

	/* blank all screens */
	if (!(locks = calloc(nscreens, sizeof(struct lock *))))
		die("slock: out of memory\n");
	for (nlocks = 0, s = 0; s < nscreens; s++) {
		if ((locks[s] = lockscreen(dpy, &rr, s, image,
		                          openbannerfont(dpy, s, face))) != NULL)
			nlocks++;
		else
			break;
	}
	XSync(dpy, 0);

	/* did we manage to lock everything? */
	if (nlocks != nscreens)
		return 1;

	/* run post-lock command */
	if (argc > 0) {
		pid_t pid;
		extern char **environ;
		int err = posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ);
		if (err) {
			die("slock: failed to execute post-lock command: %s: %s\n",
			    argv[0], strerror(err));
		}
	}

	/* everything is now blank. Wait for the correct password */
	readpw(dpy, &rr, locks, nscreens, hash, image);
	for (s = 0; s < nscreens; s++)
		if (locks[s]->font)
			XftFontClose(dpy, locks[s]->font);
	if (image) {
		imlib_context_set_image(image);
		imlib_free_image();
	}
	XCloseDisplay(dpy);
	if (face)
		FT_Done_Face(face);
	if (fontdata != MAP_FAILED)
		munmap(fontdata, fontstat.st_size);
	if (freetype)
		FT_Done_FreeType(freetype);


	return 0;
}
