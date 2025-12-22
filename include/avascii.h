#ifndef AVASCII_H
#define AVASCII_H

#include <stdint.h>

/* ---- avascii header (fixed 64 bytes) ----
 *
 * version 1: grayscale ascii only (1 byte per pixel), rle per frame
 * version 2: supports color mode via flags field, rle per frame
 * version 3: inter-frame compression (delta encoding)
 * version 4: optimized compression with separate streams + diff masks
 * version 5: zstd compressed (v4 encoding + zstd on entire video section)
 *            flags[2] = compression level (1-22, 0 = default 3)
 *
 * color modes (in flags byte 0):
 *   0x00 = grayscale (1 byte per pixel)
 *   0x01 = true color foreground (4 bytes per pixel: char + r + g + b)
 *
 * v3 frame format:
 *   [frame_type(1)][compressed_size(4)][data...]
 *   p-frame: stream of [skip(2)][count(2)][pixels...]
 *
 * v4 frame format (optimized):
 *   [frame_type(1)][total_size(4)][data...]
 *   
 *   I-frame data:
 *     [char_size(4)][char_rle...][color_size(4)][color_rle...]
 *     - chars and colors compressed separately for better rle
 *   
 *   P-frame data:
 *     [mask_size(4)][diff_mask_rle...][changed_chars...][changed_colors...]
 *     - diff_mask: 1 bit per pixel (1=changed, 0=unchanged), rle compressed
 *     - only changed pixel data follows (no skip counts needed)
 *     - chars and colors are separate streams for changed pixels only
 *
 * flags byte 1 (v3/v4): keyframe interval (0 = auto/30)
 */

#define AVASCII_VERSION_GRAYSCALE   1
#define AVASCII_VERSION_COLOR       2
#define AVASCII_VERSION_DELTA       3
#define AVASCII_VERSION_OPTIMIZED   4
#define AVASCII_VERSION_COMPRESSED  5

#define AVASCII_COLOR_MODE_GRAYSCALE  0x00
#define AVASCII_COLOR_MODE_TRUECOLOR  0x01

#define AVASCII_FRAME_TYPE_I  0x00
#define AVASCII_FRAME_TYPE_P  0x01

#define AVASCII_DEFAULT_KEYFRAME_INTERVAL 30

struct AvasciiHeader {
    char     magic[8];         /* "AVASCII\0" */
    uint16_t version;          /* 1, 2, or 3 */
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

    /* flags[0] = color mode
     * flags[1] = keyframe interval (v3, 0 = default 30)
     * flags[2-9] = reserved (must be zero)
     */
    uint8_t  flags[10];
};

#endif /* AVASCII_H */
