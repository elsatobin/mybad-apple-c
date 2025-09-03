#ifndef AVASCII_H
#define AVASCII_H

#include <stdint.h>

/* ---- avascii v1 header (fixed 64 bytes) ---- */

struct AvasciiHeader {
    char     magic[8];         /* "AVASCII\0" */
    uint16_t version;          /* 1 */
    uint16_t width;
    uint16_t height;
    uint16_t fps_num;
    uint16_t fps_den;
    uint32_t frame_count;

    uint32_t sample_rate;      /* e.g., 44100; 0 if no audio */
    uint16_t channels;         /* 1 or 2; 0 if no audio */
    uint16_t bits_per_sample;  /* 8 or 16; 0 if no audio */
    uint64_t audio_samples;    /* total samples per channel; 0 if no audio */

    uint64_t video_offset;     /* usually 64 */
    uint64_t audio_offset;     /* 0 if no audio */

    uint8_t  reserved[10];     /* must be zero */
};

#endif /* AVASCII_H */
