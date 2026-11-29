/* motion.h - expressive output for the desktop companion.
 *
 * Two SG90 servos (pan / nod) and one WS2812B strip (60 LEDs) react to the
 * robot's state: idle, listening, thinking, speaking, quiet and sleep.
 * Build-time switch: CONFIG_COMPANION_ENABLE_MOTION (see Kconfig.projbuild).
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Initialise the PWM servos and the WS2812B strip. Safe to call once; on any
 * driver failure it logs a warning and degrades to a no-op. */
void motion_init(void);

/* The same labels the OLED uses ("待机", "在听", "思考中", "说话", "保持安静",
 * "休眠", "启动中"), so ui_state() can drive both outputs with one call. */
void motion_set_state(const char *state_label);

/* Called when a TTS sentence starts playing: nods once and keeps the strip
 * warm while the answer is audible. */
void motion_note_answer(void);

/* Feed an audio level (0..32767) so the strip can follow the voice. Optional;
 * passing 0 just leaves the default speaking animation. */
void motion_note_audio_level(int level);

#ifdef __cplusplus
}
#endif
