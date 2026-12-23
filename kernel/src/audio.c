#include "audio.h"
#include "io.h"
#include "pci.h"
#include "sched.h"
#include "idt.h"

#define PIT_CH2_DATA   0x42
#define PIT_CMD_PORT   0x43
#define PCSPK_CTRL     0x61
#define PIT_BASE_HZ    1193182U

static int         g_enabled   = 1;
static int         g_has_ac97  = 0;
static int         g_has_audio = 0;
static const char *g_ctrl_name = "PC Speaker (legacy PIT ch2)";

void audio_init(void) {
    g_has_ac97  = 0;
    g_has_audio = 0;
    g_ctrl_name = "PC Speaker (legacy PIT ch2)";

    size_t count = pci_get_device_count();
    for (size_t i = 0; i < count; i++) {
        const pci_device_t *d = pci_get_device(i);
        if (!d) continue;

        if (d->vendor_id == 0x8086 && d->device_id == 0x2415) {
            g_has_ac97  = 1;
            g_has_audio = 1;
            g_ctrl_name = "Intel AC97 (8086:2415) + PC Speaker";
            return;
        }
        if (d->class_code == 0x04) {
            g_has_audio = 1;
            g_ctrl_name = "PCI Audio Controller + PC Speaker";
        }
    }
}

void audio_set_enabled(int enabled) {
    g_enabled = enabled ? 1 : 0;
}

int audio_is_enabled(void) {
    return g_enabled;
}

int audio_has_ac97(void) {
    return g_has_ac97;
}

const char *audio_get_controller_name(void) {
    return g_ctrl_name;
}

static void speaker_on(uint32_t freq_hz) {
    if (freq_hz < 20 || freq_hz > 20000) return;
    uint32_t div = PIT_BASE_HZ / freq_hz;
    outb(PIT_CMD_PORT, 0xB6); /* Channel 2, lobyte/hibyte, square wave */
    outb(PIT_CH2_DATA, (uint8_t)(div & 0xFF));
    outb(PIT_CH2_DATA, (uint8_t)((div >> 8) & 0xFF));

    uint8_t tmp = inb(PCSPK_CTRL);
    if ((tmp & 0x03) != 0x03) {
        outb(PCSPK_CTRL, (uint8_t)(tmp | 0x03));
    }
}

static void speaker_off(void) {
    uint8_t tmp = (uint8_t)(inb(PCSPK_CTRL) & 0xFC);
    outb(PCSPK_CTRL, tmp);
}

void audio_beep(uint32_t freq_hz, uint32_t duration_ms) {
    if (!g_enabled || freq_hz < 20 || duration_ms == 0) {
        return;
    }
    if (duration_ms > 2000) {
        duration_ms = 2000;
    }

    speaker_on(freq_hz);
    uint64_t ticks = (duration_ms + 9) / 10; /* 100 Hz PIT = 10 ms/tick */
    if (ticks == 0) ticks = 1;
    task_sleep(ticks);
    speaker_off();
}

void audio_startup_chord(void) {
    if (!g_enabled) return;
    /* Crisp 3-note Nyx chord (A4 -> C#5 -> E5) */
    audio_beep(440, 60);
    audio_beep(554, 60);
    audio_beep(659, 90);
}
