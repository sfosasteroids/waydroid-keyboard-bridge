/*
 * The display's state from mce: Android follows it (the input method's
 * process puts Android to sleep and wakes it), so its apps pause when the
 * screen is off, as on a phone.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKB_DISPLAY_H
#define WKB_DISPLAY_H

typedef struct display_watch DisplayWatch;

/* Called on the main loop with the state at start and on every change:
 * on is also dimmed, off is blanked */
typedef void (*DisplayChanged)(int on, void *data);

DisplayWatch *display_watch_new(DisplayChanged changed, void *data);
void display_watch_free(DisplayWatch *watch);

#endif
