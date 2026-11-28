# Suckless-Tools

This repository contains my versions of two suckless programs for X11, **slock** for locking the screen and **st** for the terminal. Each directory includes the source and the local configuration I use.

## slock 1.6

- Uses a JPEG wallpaper in place of the upstream solid-color lock screen. The wallpaper stays visible while the lock is idle, while I type, and after a wrong password.
- Shows a centered `Listning...` banner during password entry and a red `Password Incorrect` banner after a failed attempt. Both use Cascadia Code at 25 pt. Clearing a new entry returns to the idle view.
- Uses Imlib2 to render the wallpaper and Xft, Fontconfig, and FreeType to render the banners. The wallpaper and font paths in [slock/config.h](slock/config.h) point to files in my home directory. Adjust them before building on another machine.

Upstream project: [slock](https://tools.suckless.org/slock/).

## st 0.9.3

- Adds a 2,000-line scrollback buffer. The template in [st/config.def.h](st/config.def.h) binds Shift+Page Up and Shift+Page Down. My checked-in [st/config.h](st/config.h) does not currently bind those keys.
- Copies selected text to the X11 clipboard as well as the primary selection. This lets me paste a terminal selection into other applications with their usual paste shortcut.
- Adds `-G WIDTHxHEIGHT` for pixel-based window sizing. The usual `-g COLSxROWS` option still sizes the window in character cells.
- Uses Iosevka at 14 px in my local configuration and sets the terminal type to `xterm-256color`.

Upstream project: [st](https://st.suckless.org/).
