/*
 * The Sailfish keyboard (maliit-server) as an input method client sees it:
 * maliit's peer-to-peer D-Bus protocol (com.meego.inputmethod.uiserver1 and
 * .inputcontext1), with one text field that is shown, updated and hidden.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKB_MALIIT_H
#define WKB_MALIIT_H

#include <glib.h>

typedef struct maliit Maliit;

/* What the keyboard sends; called on the main loop */
typedef struct maliit_callbacks {
    /* Text to commit, after removing replace_length characters from
     * replace_start (relative to the cursor) when replace_length > 0 */
    void (*commit)(const char *text, int replace_start, int replace_length, void *data);
    /* The word in progress */
    void (*preedit)(const char *text, void *data);
    /* A key without text (Qt::Key) */
    void (*key)(int qt_key, void *data);
    /* Height of the keyboard on screen, 0 when hidden */
    void (*area)(int height, void *data);
    /* The user closed the keyboard */
    void (*hidden)(void *data);
} MaliitCallbacks;

/* The text field: what the keyboard adapts to */
typedef struct maliit_field {
    int content_type;     /* maliit: 0 text, 1 number, 2 phone, 3 email, 4 URL */
    int enter_key_type;   /* Qt::EnterKeyType */
    gboolean auto_capitalize;
    gboolean prediction;
    gboolean hidden_text;
    const char *surrounding_text;
    int cursor;           /* in characters, within surrounding_text */
} MaliitField;

Maliit *maliit_new(const MaliitCallbacks *callbacks, void *data);
void maliit_free(Maliit *maliit);

/* Connects to maliit-server when not connected (it may restart) */
void maliit_show(Maliit *maliit, const MaliitField *field);
void maliit_hide(Maliit *maliit);
void maliit_update_surrounding(Maliit *maliit, const char *text, int cursor);

#endif
