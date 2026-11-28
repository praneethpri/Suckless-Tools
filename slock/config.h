/* user and group to drop privileges to */
static const char *user  = "nobody";
static const char *group = "nobody";

static const char *colorname[NUMCOLS] = {
	[INIT] =   "#DFCA20",     /* after initialization */
	[INPUT] =  "#005577",   /* during input */
	[FAILED] = "#CC3333",   /* wrong password */
};

/* JPEG shown behind the lock screen. */
static const char *imgpath = "/home/priyankara/Wallpaper/wallpaper.jpg";

static const double bannerfontsize = 25;
static const char *bannerfont = "Cascadia Code";
static const char *bannerfontfile = "/home/priyankara/.local/share/fonts/Cascadia_Code/CascadiaCode.ttf";
