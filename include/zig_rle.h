#ifndef ZIG_RLE_H
#define ZIG_RLE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// zig-implemented rle compression
// returns 1 on success, 0 on failure
// compressed_data should be pre-allocated with enough space (at least input_size * 2)
// actual_compressed_size will contain the final compressed size
int zig_rle_encode(
    const uint8_t *input_data,
    size_t input_size,
    uint8_t *compressed_data,
    uint32_t *actual_compressed_size
);

// zig-implemented rle decompression
// returns 1 on success, 0 on failure
int zig_rle_decode(
    const uint8_t *compressed_data,
    uint32_t compressed_size,
    uint8_t *output_data,
    size_t expected_output_size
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

// utility function to estimate compression ratio
float zig_estimate_compression_ratio(
    const uint8_t *input_data,
    size_t input_size
);

#ifdef __cplusplus
}
#endif

#endif /* ZIG_RLE_H */
