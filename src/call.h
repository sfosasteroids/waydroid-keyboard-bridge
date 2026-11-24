/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef CALL_H
#define CALL_H

/*
 * A call in an Android app is a call on Sailfish OS, as with App Support:
 * while Android's audio mode is a call's, the bridge holds a resource set
 * of the policy's class "aliencall" (Sailfish OS routes Android's voice
 * streams as a call: earpiece, headset or Bluetooth) and tells mce a call
 * is active (the display blanks near the ear).
 */
typedef struct call Call;

Call *call_new(void);
void call_free(Call *call);
/* Android's AudioManager.MODE_* */
void call_set_audio_mode(Call *call, int mode);

#endif
