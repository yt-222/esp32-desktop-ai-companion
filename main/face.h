/* Facial expressions on the 1.3" OLED (128x64).
 *
 * One call per state keeps the face in sync with the LED ring and the servos:
 *
 *     face_init();
 *     face_set_state("在听");     // 待机 / 在听 / 思考中 / 说话 / 保持安静 / 休眠
 *     face_note_audio_level(peak); // while speaking, drives the mouth
 *     face_express("开心");        // transient 1.5 s overlay
 *     face_shake(400);             // quick "no" head shake
 */
#pragma once

#include <stdbool.h>

void face_init(void);

/* Switch the persistent expression. Unknown labels fall back to 待机. */
void face_set_state(const char *state);

/* Show a transient expression for 1.5 s: 开心 / 疑惑 / 生气 / 故障. */
void face_express(const char *name);

/* Shake the face horizontally for `ms` (used on errors or refusals). */
void face_shake(int ms);

/* Last audio peak (0..32767); the speaking mouth scales with it. */
void face_note_audio_level(int peak);
