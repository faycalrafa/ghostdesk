#pragma once

#define GD_DESKTOP_PROGRAM "/usr/bin/ghostdesk-desktop"

/*
 * Turns this process into the desktop app. Returns only when that cannot be: the package
 * ghostdesk-desktop is not installed, there is no graphical session, or this is root, for
 * whom Chromium has no sandbox.
 */
void gd_desktop_open(const char *program);
