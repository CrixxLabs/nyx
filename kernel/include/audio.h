#ifndef NYX_AUDIO_H
#define NYX_AUDIO_H

#include <stdint.h>

/* Probes PCI audio controllers (incl. Intel AC97 8086:2415) and prepares PC speaker. */
void audio_init(void);

void audio_beep(uint32_t freq_hz, uint32_t duration_ms);
void audio_startup_chord(void);

void audio_set_enabled(int enabled);
int audio_is_enabled(void);

int audio_has_ac97(void);
const char *audio_get_controller_name(void);

#endif /* NYX_AUDIO_H */
