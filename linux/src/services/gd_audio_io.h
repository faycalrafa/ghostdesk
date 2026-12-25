#pragma once

#include <stddef.h>
#include <stdint.h>

/* S16LE sound through PipeWire: the default output and microphone, and our own virtual devices.
 * All streams share one PipeWire thread. */

typedef enum {
    GD_AUDIO_PLAY,   /* to the default output */
    GD_AUDIO_RECORD, /* from the default microphone */
    GD_AUDIO_SINK,   /* a virtual output: gives what apps play into it */
    GD_AUDIO_SOURCE, /* a virtual microphone: apps record what is written */
} gd_audio_kind_t;

typedef struct {
    gd_audio_kind_t kind;
    int rate;     /* 8000 to 192000; PipeWire converts */
    int channels; /* 1 or 2, interleaved */
    /* SINK and SOURCE are called "GhostDesk: <label>", both as node.name and as the name
     * people see. PLAY and RECORD show the label as what the stream is. */
    const char *label;
    /* RECORD and SINK: called on the PipeWire thread. It must not close a stream. */
    void (*on_samples)(void *user, const int16_t *samples, size_t frames);
    void *user;
} gd_audio_config_t;

typedef struct gd_audio gd_audio_t;

/* NULL without PipeWire. */
gd_audio_t *gd_audio_open(const gd_audio_config_t *cfg);
/* PLAY and SOURCE: queues frames. At most 200 ms wait; the oldest go first. Any thread. */
void gd_audio_write(gd_audio_t *a, const int16_t *samples, size_t frames);
/* Peak of the last block that passed, 0 to 100. */
int gd_audio_level(const gd_audio_t *a);
/* After it returns, on_samples is not called again. Never call it from on_samples, or while
 * holding a lock that on_samples takes. */
void gd_audio_close(gd_audio_t *a);
