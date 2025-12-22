#ifndef ZIG_RLE_H
#define ZIG_RLE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// zig-implemented rle compression for grayscale (1 byte per pixel)
// returns 1 on success, 0 on failure
// compressed_data should be pre-allocated with enough space (at least input_size * 2)
// actual_compressed_size will contain the final compressed size
int zig_rle_encode(
    const uint8_t *input_data,
    size_t input_size,
    uint8_t *compressed_data,
    uint32_t *actual_compressed_size
);

// zig-implemented rle decompression for grayscale
// returns 1 on success, 0 on failure
int zig_rle_decode(
    const uint8_t *compressed_data,
    uint32_t compressed_size,
    uint8_t *output_data,
    size_t expected_output_size
);

// zig-implemented rle compression for true color (4 bytes per pixel: char + r + g + b)
// compressed_data should be pre-allocated with enough space (at least pixel_count * 8)
// format: [count(1)][char(1)][r(1)][g(1)][b(1)] per run = 5 bytes
int zig_rle_encode_color(
    const uint8_t *input_data,
    size_t pixel_count,
    uint8_t *compressed_data,
    uint32_t *actual_compressed_size
);

// zig-implemented rle decompression for true color
// output_data should hold pixel_count * 4 bytes
int zig_rle_decode_color(
    const uint8_t *compressed_data,
    uint32_t compressed_size,
    uint8_t *output_data,
    size_t pixel_count
);

// zig-optimized gray-to-ascii conversion
void zig_gray_to_ascii(
    const uint8_t *gray_data,
    int width,
    int height,
    int stride,
    const uint8_t *ramp,
    int ramp_len,
    uint8_t *output_ascii
);

// zig-optimized rgb-to-ascii-with-color conversion
// rgb_data: interleaved rgb (3 bytes per pixel, row-major)
// output_color_data: interleaved char+r+g+b (4 bytes per pixel)
void zig_rgb_to_ascii_color(
    const uint8_t *rgb_data,
    int width,
    int height,
    int stride,
    const uint8_t *ramp,
    int ramp_len,
    uint8_t *output_color_data
);

// utility function to estimate compression ratio
float zig_estimate_compression_ratio(
    const uint8_t *input_data,
    size_t input_size
);

// delta encoding for inter-frame compression (v3)
// compares current frame to previous frame, outputs only changes
// format: [skip(2)][count(2)][pixels...] repeated, ends with skip=0,count=0
// returns 1 on success, 0 on failure
int zig_delta_encode(
    const uint8_t *prev_frame,
    const uint8_t *curr_frame,
    size_t pixel_count,
    int bytes_per_pixel,
    uint8_t *output,
    uint32_t *output_size
);

// delta decoding: applies delta to previous frame to reconstruct current frame
// modifies output_frame in place (should be initialized with previous frame data)
int zig_delta_decode(
    const uint8_t *delta_data,
    uint32_t delta_size,
    uint8_t *output_frame,
    size_t pixel_count,
    int bytes_per_pixel
);

// returns percentage of pixels that changed (0.0 - 1.0)
float zig_frame_diff_ratio(
    const uint8_t *prev_frame,
    const uint8_t *curr_frame,
    size_t pixel_count,
    int bytes_per_pixel
);

// v4: encode I-frame with separate char and color streams
// output format: [char_size(4)][char_rle...][color_size(4)][color_rle...]
int zig_encode_iframe_v4(
    const uint8_t *frame_data,
    size_t pixel_count,
    int color_mode,
    uint8_t *output,
    uint32_t *output_size
);

// v4: decode I-frame with separate streams
int zig_decode_iframe_v4(
    const uint8_t *compressed,
    uint32_t compressed_size,
    uint8_t *output,
    size_t pixel_count,
    int color_mode
);

// v4: encode P-frame with diff mask + changed data only
// output format: [mask_size(4)][mask_rle...][changed_chars...][changed_colors...]
int zig_encode_pframe_v4(
    const uint8_t *prev_frame,
    const uint8_t *curr_frame,
    size_t pixel_count,
    int color_mode,
    uint8_t *output,
    uint32_t *output_size
);

// v4: decode P-frame, applies to prev_frame buffer (modified in place)
int zig_decode_pframe_v4(
    const uint8_t *compressed,
    uint32_t compressed_size,
    uint8_t *frame_buffer,
    size_t pixel_count,
    int color_mode
);

#ifdef __cplusplus
}
#endif

#endif /* ZIG_RLE_H */
