const std = @import("std");

export fn zig_rle_encode(
    input_data: [*c]const u8,
    input_size: usize,
    compressed_data: [*c]u8,
    actual_compressed_size: [*c]u32,
) c_int {
    if (input_data == null or compressed_data == null or actual_compressed_size == null or input_size == 0) {
        return 0;
    }

    var comp_pos: usize = 0;
    var i: usize = 0;

    while (i < input_size) {
        const current_char = input_data[i];
        var run_length: u8 = 1;

        // count consecutive identical characters
        while (i + run_length < input_size and
            input_data[i + run_length] == current_char and
            run_length < 255)
        {
            run_length += 1;
        }

        // ensure we don't overflow the output buffer
        if (comp_pos + 1 >= input_size * 2) {
            return 0;
        }

        compressed_data[comp_pos] = run_length;
        compressed_data[comp_pos + 1] = current_char;
        comp_pos += 2;

        i += run_length;
    }

    actual_compressed_size.* = @intCast(comp_pos);
    return 1;
}

export fn zig_rle_decode(
    compressed_data: [*c]const u8,
    compressed_size: u32,
    output_data: [*c]u8,
    expected_output_size: usize,
) c_int {
    if (compressed_data == null or output_data == null or compressed_size == 0) {
        return 0;
    }

    // compressed data must be even length (count + char pairs)
    if (compressed_size % 2 != 0) {
        return 0;
    }

    var comp_pos: usize = 0;
    var out_pos: usize = 0;

    while (comp_pos + 1 < compressed_size) {
        const run_length = compressed_data[comp_pos];
        const character = compressed_data[comp_pos + 1];
        comp_pos += 2;

        // zero run length is invalid
        if (run_length == 0) {
            return 0;
        }

        // check bounds
        if (out_pos + run_length > expected_output_size) {
            return 0;
        }

        // fill the run
        var j: u8 = 0;
        while (j < run_length) : (j += 1) {
            output_data[out_pos] = character;
            out_pos += 1;
        }
    }

    // verify we consumed all compressed data and filled exact output size
    if (comp_pos != compressed_size or out_pos != expected_output_size) {
        return 0;
    }

    return 1;
}

export fn zig_gray_to_ascii(
    gray_data: [*c]const u8,
    width: c_int,
    height: c_int,
    stride: c_int,
    ramp: [*c]const u8,
    ramp_len: c_int,
    output_ascii: [*c]u8,
) void {
    if (gray_data == null or ramp == null or output_ascii == null) return;
    if (width <= 0 or height <= 0 or ramp_len <= 1) return;

    const w = @as(usize, @intCast(width));
    const h = @as(usize, @intCast(height));
    const s = @as(usize, @intCast(stride));
    const rlen = @as(usize, @intCast(ramp_len));

    var y: usize = 0;
    while (y < h) : (y += 1) {
        const row_offset = y * s;
        const out_row_offset = y * w;

        var x: usize = 0;
        while (x < w) : (x += 1) {
            const gray_value = gray_data[row_offset + x];

            // map gray value [0,255] to ramp index [0, ramp_len-1]
            const idx_num = @as(u32, gray_value) * (rlen - 1);
            var idx = idx_num / 255;
            if (idx >= rlen) idx = rlen - 1;

            output_ascii[out_row_offset + x] = ramp[idx];
        }
    }
}

export fn zig_estimate_compression_ratio(
    input_data: [*c]const u8,
    input_size: usize,
) f32 {
    if (input_data == null or input_size == 0) return 1.0;

    var run_count: usize = 0;
    var i: usize = 0;

    while (i < input_size) {
        const current_char = input_data[i];
        var run_length: usize = 1;

        while (i + run_length < input_size and
            input_data[i + run_length] == current_char)
        {
            run_length += 1;
        }

        run_count += 1;
        i += run_length;
    }
    // each run = count + char
    const compressed_size = run_count * 2;
    return @as(f32, @floatFromInt(compressed_size)) / @as(f32, @floatFromInt(input_size));
}

// true color rle encoding: input is 4 bytes per pixel (char, r, g, b)
// output format: [count(1)][char(1)][r(1)][g(1)][b(1)] = 5 bytes per run
export fn zig_rle_encode_color(
    input_data: [*c]const u8,
    pixel_count: usize,
    compressed_data: [*c]u8,
    actual_compressed_size: [*c]u32,
) c_int {
    if (input_data == null or compressed_data == null or actual_compressed_size == null or pixel_count == 0) {
        return 0;
    }

    var comp_pos: usize = 0;
    var i: usize = 0;
    const input_size = pixel_count * 4;

    while (i < input_size) {
        const pixel_idx = i / 4;
        const current_char = input_data[i];
        const current_r = input_data[i + 1];
        const current_g = input_data[i + 2];
        const current_b = input_data[i + 3];
        var run_length: u8 = 1;

        // count consecutive identical pixels (same char and color)
        while (pixel_idx + run_length < pixel_count and run_length < 255) {
            const next_idx = (pixel_idx + run_length) * 4;
            if (input_data[next_idx] == current_char and
                input_data[next_idx + 1] == current_r and
                input_data[next_idx + 2] == current_g and
                input_data[next_idx + 3] == current_b)
            {
                run_length += 1;
            } else {
                break;
            }
        }

        // ensure we don't overflow output buffer (5 bytes per run, max runs = pixel_count)
        if (comp_pos + 4 >= pixel_count * 8) {
            return 0;
        }

        compressed_data[comp_pos] = run_length;
        compressed_data[comp_pos + 1] = current_char;
        compressed_data[comp_pos + 2] = current_r;
        compressed_data[comp_pos + 3] = current_g;
        compressed_data[comp_pos + 4] = current_b;
        comp_pos += 5;

        i += @as(usize, run_length) * 4;
    }

    actual_compressed_size.* = @intCast(comp_pos);
    return 1;
}

// true color rle decoding: output is 4 bytes per pixel (char, r, g, b)
export fn zig_rle_decode_color(
    compressed_data: [*c]const u8,
    compressed_size: u32,
    output_data: [*c]u8,
    pixel_count: usize,
) c_int {
    if (compressed_data == null or output_data == null or compressed_size == 0) {
        return 0;
    }

    // compressed data must be in 5-byte chunks
    if (compressed_size % 5 != 0) {
        return 0;
    }

    var comp_pos: usize = 0;
    var out_pixel: usize = 0;
    const expected_output_size = pixel_count * 4;

    while (comp_pos + 4 < compressed_size) {
        const run_length = compressed_data[comp_pos];
        const character = compressed_data[comp_pos + 1];
        const r = compressed_data[comp_pos + 2];
        const g = compressed_data[comp_pos + 3];
        const b = compressed_data[comp_pos + 4];
        comp_pos += 5;

        if (run_length == 0) {
            return 0;
        }

        // check bounds
        if ((out_pixel + run_length) * 4 > expected_output_size) {
            return 0;
        }

        // fill the run
        var j: u8 = 0;
        while (j < run_length) : (j += 1) {
            const out_idx = out_pixel * 4;
            output_data[out_idx] = character;
            output_data[out_idx + 1] = r;
            output_data[out_idx + 2] = g;
            output_data[out_idx + 3] = b;
            out_pixel += 1;
        }
    }

    // verify we consumed all compressed data and filled exact output size
    if (comp_pos != compressed_size or out_pixel != pixel_count) {
        return 0;
    }

    return 1;
}

// convert rgb image to ascii with color data
// rgb_data: 3 bytes per pixel (r, g, b), row-major with stride
// output: 4 bytes per pixel (char, r, g, b)
export fn zig_rgb_to_ascii_color(
    rgb_data: [*c]const u8,
    width: c_int,
    height: c_int,
    stride: c_int,
    ramp: [*c]const u8,
    ramp_len: c_int,
    output_color_data: [*c]u8,
) void {
    if (rgb_data == null or ramp == null or output_color_data == null) return;
    if (width <= 0 or height <= 0 or ramp_len <= 1) return;

    const w = @as(usize, @intCast(width));
    const h = @as(usize, @intCast(height));
    const s = @as(usize, @intCast(stride));
    const rlen = @as(usize, @intCast(ramp_len));

    var y: usize = 0;
    while (y < h) : (y += 1) {
        const row_offset = y * s;
        const out_row_offset = y * w * 4;

        var x: usize = 0;
        while (x < w) : (x += 1) {
            const rgb_idx = row_offset + x * 3;
            const r = rgb_data[rgb_idx];
            const g = rgb_data[rgb_idx + 1];
            const b = rgb_data[rgb_idx + 2];

            // calculate luminance for ascii character selection
            // using standard luminance formula: 0.299*R + 0.587*G + 0.114*B
            const lum_r = @as(u32, r) * 299;
            const lum_g = @as(u32, g) * 587;
            const lum_b = @as(u32, b) * 114;
            const gray_value: u8 = @intCast((lum_r + lum_g + lum_b) / 1000);

            // map gray value to ramp index
            const idx_num = @as(u32, gray_value) * (rlen - 1);
            var idx = idx_num / 255;
            if (idx >= rlen) idx = rlen - 1;

            const out_idx = out_row_offset + x * 4;
            output_color_data[out_idx] = ramp[idx];
            output_color_data[out_idx + 1] = r;
            output_color_data[out_idx + 2] = g;
            output_color_data[out_idx + 3] = b;
        }
    }
}

// helper to compare pixels
fn pixels_equal(a: [*c]const u8, b: [*c]const u8, bpp: usize) bool {
    var i: usize = 0;
    while (i < bpp) : (i += 1) {
        if (a[i] != b[i]) return false;
    }
    return true;
}

// delta encoding for inter-frame compression
// format: repeated [skip(2)][count(2)][pixels...], terminated by skip=0,count=0
// skip = unchanged pixels from previous frame
// count = changed pixels following
export fn zig_delta_encode(
    prev_frame: [*c]const u8,
    curr_frame: [*c]const u8,
    pixel_count_arg: usize,
    bytes_per_pixel: c_int,
    output: [*c]u8,
    output_size: [*c]u32,
) c_int {
    if (prev_frame == null or curr_frame == null or output == null or output_size == null) {
        return 0;
    }
    if (pixel_count_arg == 0 or bytes_per_pixel <= 0) {
        return 0;
    }

    const pixel_count = pixel_count_arg;
    const bpp = @as(usize, @intCast(bytes_per_pixel));
    var out_pos: usize = 0;
    var pixel_idx: usize = 0;

    // max output size estimate: 4 bytes header per segment + all pixel data
    const max_output = pixel_count * bpp + pixel_count * 4;

    while (pixel_idx < pixel_count) {
        // count unchanged pixels (skip)
        var skip_count: u16 = 0;
        while (pixel_idx + skip_count < pixel_count and skip_count < 65535) {
            const offset = (pixel_idx + skip_count) * bpp;
            if (!pixels_equal(prev_frame + offset, curr_frame + offset, bpp)) {
                break;
            }
            skip_count += 1;
        }

        pixel_idx += skip_count;

        // count changed pixels
        var change_count: u16 = 0;
        const change_start = pixel_idx;
        while (pixel_idx + change_count < pixel_count and change_count < 65535) {
            const offset = (pixel_idx + change_count) * bpp;
            if (pixels_equal(prev_frame + offset, curr_frame + offset, bpp)) {
                // look ahead: if next few are also same, stop here
                var lookahead: usize = 1;
                var all_same = true;
                while (lookahead < 4 and pixel_idx + change_count + lookahead < pixel_count) {
                    const la_offset = (pixel_idx + change_count + lookahead) * bpp;
                    if (!pixels_equal(prev_frame + la_offset, curr_frame + la_offset, bpp)) {
                        all_same = false;
                        break;
                    }
                    lookahead += 1;
                }
                if (all_same and lookahead >= 3) {
                    break;
                }
            }
            change_count += 1;
        }

        // write segment header: [skip(2)][count(2)]
        if (out_pos + 4 > max_output) return 0;
        output[out_pos] = @intCast(skip_count & 0xFF);
        output[out_pos + 1] = @intCast((skip_count >> 8) & 0xFF);
        output[out_pos + 2] = @intCast(change_count & 0xFF);
        output[out_pos + 3] = @intCast((change_count >> 8) & 0xFF);
        out_pos += 4;

        // write changed pixel data
        if (change_count > 0) {
            const data_bytes = @as(usize, change_count) * bpp;
            if (out_pos + data_bytes > max_output) return 0;

            const src_offset = change_start * bpp;
            var i: usize = 0;
            while (i < data_bytes) : (i += 1) {
                output[out_pos + i] = curr_frame[src_offset + i];
            }
            out_pos += data_bytes;
        }

        pixel_idx += change_count;

        // if no changes, we're done
        if (skip_count == 0 and change_count == 0) {
            break;
        }
    }

    // write terminator: skip=0, count=0
    if (out_pos + 4 > max_output) return 0;
    output[out_pos] = 0;
    output[out_pos + 1] = 0;
    output[out_pos + 2] = 0;
    output[out_pos + 3] = 0;
    out_pos += 4;

    output_size.* = @intCast(out_pos);
    return 1;
}

// delta decoding: applies delta to reconstruct current frame
// output_frame should be pre-filled with previous frame data
export fn zig_delta_decode(
    delta_data: [*c]const u8,
    delta_size: u32,
    output_frame: [*c]u8,
    pixel_count_arg: usize,
    bytes_per_pixel: c_int,
) c_int {
    if (delta_data == null or output_frame == null) {
        return 0;
    }
    if (pixel_count_arg == 0 or bytes_per_pixel <= 0 or delta_size < 4) {
        return 0;
    }

    const pixel_count = pixel_count_arg;
    const bpp = @as(usize, @intCast(bytes_per_pixel));
    var in_pos: usize = 0;
    var pixel_idx: usize = 0;

    while (in_pos + 3 < delta_size) {
        // read segment header
        const skip_lo = @as(u16, delta_data[in_pos]);
        const skip_hi = @as(u16, delta_data[in_pos + 1]);
        const count_lo = @as(u16, delta_data[in_pos + 2]);
        const count_hi = @as(u16, delta_data[in_pos + 3]);
        const skip_count = skip_lo | (skip_hi << 8);
        const change_count = count_lo | (count_hi << 8);
        in_pos += 4;

        // terminator
        if (skip_count == 0 and change_count == 0) {
            break;
        }

        // skip unchanged pixels (they're already in output from prev frame copy)
        pixel_idx += skip_count;

        // apply changed pixels
        if (change_count > 0) {
            const data_bytes = @as(usize, change_count) * bpp;
            if (in_pos + data_bytes > delta_size) return 0;
            if ((pixel_idx + change_count) * bpp > pixel_count * bpp) return 0;

            const dst_offset = pixel_idx * bpp;
            var i: usize = 0;
            while (i < data_bytes) : (i += 1) {
                output_frame[dst_offset + i] = delta_data[in_pos + i];
            }
            in_pos += data_bytes;
            pixel_idx += change_count;
        }
    }

    return 1;
}

// calculate percentage of pixels that differ between frames
export fn zig_frame_diff_ratio(
    prev_frame: [*c]const u8,
    curr_frame: [*c]const u8,
    pixel_count_arg: usize,
    bytes_per_pixel: c_int,
) f32 {
    if (prev_frame == null or curr_frame == null or pixel_count_arg == 0 or bytes_per_pixel <= 0) {
        return 1.0;
    }

    const pixel_count = pixel_count_arg;
    const bpp = @as(usize, @intCast(bytes_per_pixel));
    var diff_count: usize = 0;

    var i: usize = 0;
    while (i < pixel_count) : (i += 1) {
        const offset = i * bpp;
        if (!pixels_equal(prev_frame + offset, curr_frame + offset, bpp)) {
            diff_count += 1;
        }
    }

    return @as(f32, @floatFromInt(diff_count)) / @as(f32, @floatFromInt(pixel_count));
}

// helper: write u32 little-endian
fn write_u32_le(buf: [*c]u8, val: u32) void {
    buf[0] = @intCast(val & 0xFF);
    buf[1] = @intCast((val >> 8) & 0xFF);
    buf[2] = @intCast((val >> 16) & 0xFF);
    buf[3] = @intCast((val >> 24) & 0xFF);
}

// helper: read u32 little-endian
fn read_u32_le(buf: [*c]const u8) u32 {
    return @as(u32, buf[0]) |
        (@as(u32, buf[1]) << 8) |
        (@as(u32, buf[2]) << 16) |
        (@as(u32, buf[3]) << 24);
}

// v4: encode I-frame with separate char and color streams
// format: [char_size(4)][char_rle...][color_size(4)][color_rle...]
export fn zig_encode_iframe_v4(
    frame_data: [*c]const u8,
    pixel_count_arg: usize,
    color_mode: c_int,
    output: [*c]u8,
    output_size: [*c]u32,
) c_int {
    if (frame_data == null or output == null or output_size == null or pixel_count_arg == 0) {
        return 0;
    }

    const pixel_count = pixel_count_arg;
    const has_color = color_mode != 0;
    var out_pos: usize = 0;

    // extract chars into temp buffer and rle compress
    var char_buf: [512 * 1024]u8 = undefined;
    var i: usize = 0;
    while (i < pixel_count) : (i += 1) {
        const src_idx = if (has_color) i * 4 else i;
        char_buf[i] = frame_data[src_idx];
    }

    // rle compress chars
    var char_rle: [1024 * 1024]u8 = undefined;
    var char_rle_size: u32 = 0;
    if (zig_rle_encode(&char_buf, pixel_count, &char_rle, &char_rle_size) == 0) {
        return 0;
    }

    // write char size and data
    write_u32_le(output + out_pos, char_rle_size);
    out_pos += 4;
    var j: usize = 0;
    while (j < char_rle_size) : (j += 1) {
        output[out_pos + j] = char_rle[j];
    }
    out_pos += char_rle_size;

    if (has_color) {
        // extract colors (rgb) and rle compress
        // colors are 3 bytes each, we'll rle them as a byte stream
        var color_buf: [512 * 1024 * 3]u8 = undefined;
        var ci: usize = 0;
        while (ci < pixel_count) : (ci += 1) {
            const src_idx = ci * 4;
            color_buf[ci * 3] = frame_data[src_idx + 1]; // r
            color_buf[ci * 3 + 1] = frame_data[src_idx + 2]; // g
            color_buf[ci * 3 + 2] = frame_data[src_idx + 3]; // b
        }

        var color_rle: [2 * 1024 * 1024]u8 = undefined;
        var color_rle_size: u32 = 0;
        if (zig_rle_encode(&color_buf, pixel_count * 3, &color_rle, &color_rle_size) == 0) {
            return 0;
        }

        write_u32_le(output + out_pos, color_rle_size);
        out_pos += 4;
        var k: usize = 0;
        while (k < color_rle_size) : (k += 1) {
            output[out_pos + k] = color_rle[k];
        }
        out_pos += color_rle_size;
    }

    output_size.* = @intCast(out_pos);
    return 1;
}

// v4: decode I-frame
export fn zig_decode_iframe_v4(
    compressed: [*c]const u8,
    compressed_size: u32,
    output: [*c]u8,
    pixel_count_arg: usize,
    color_mode: c_int,
) c_int {
    if (compressed == null or output == null or compressed_size < 4 or pixel_count_arg == 0) {
        return 0;
    }

    const pixel_count = pixel_count_arg;
    const has_color = color_mode != 0;
    var in_pos: usize = 0;

    // read char rle size
    const char_rle_size = read_u32_le(compressed + in_pos);
    in_pos += 4;
    if (in_pos + char_rle_size > compressed_size) return 0;

    // decode chars to temp buffer
    var char_buf: [512 * 1024]u8 = undefined;
    if (zig_rle_decode(compressed + in_pos, char_rle_size, &char_buf, pixel_count) == 0) {
        return 0;
    }
    in_pos += char_rle_size;

    if (has_color) {
        // read color rle size
        if (in_pos + 4 > compressed_size) return 0;
        const color_rle_size = read_u32_le(compressed + in_pos);
        in_pos += 4;
        if (in_pos + color_rle_size > compressed_size) return 0;

        // decode colors
        var color_buf: [512 * 1024 * 3]u8 = undefined;
        if (zig_rle_decode(compressed + in_pos, color_rle_size, &color_buf, pixel_count * 3) == 0) {
            return 0;
        }

        // interleave char + rgb into output
        var i: usize = 0;
        while (i < pixel_count) : (i += 1) {
            output[i * 4] = char_buf[i];
            output[i * 4 + 1] = color_buf[i * 3];
            output[i * 4 + 2] = color_buf[i * 3 + 1];
            output[i * 4 + 3] = color_buf[i * 3 + 2];
        }
    } else {
        // grayscale: just copy chars
        var i: usize = 0;
        while (i < pixel_count) : (i += 1) {
            output[i] = char_buf[i];
        }
    }

    return 1;
}

// v4: encode P-frame with diff mask + only changed data
// format: [mask_rle_size(4)][mask_rle...][changed_char_rle_size(4)][changed_chars...][changed_color_rle_size(4)][changed_colors...]
export fn zig_encode_pframe_v4(
    prev_frame: [*c]const u8,
    curr_frame: [*c]const u8,
    pixel_count_arg: usize,
    color_mode: c_int,
    output: [*c]u8,
    output_size: [*c]u32,
) c_int {
    if (prev_frame == null or curr_frame == null or output == null or output_size == null or pixel_count_arg == 0) {
        return 0;
    }

    const pixel_count = pixel_count_arg;
    const has_color = color_mode != 0;
    const bpp: usize = if (has_color) 4 else 1;
    var out_pos: usize = 0;

    // build diff mask (1 bit per pixel, packed into bytes)
    const mask_bytes = (pixel_count + 7) / 8;
    var diff_mask: [128 * 1024]u8 = undefined;
    @memset(diff_mask[0..mask_bytes], 0);

    var changed_count: usize = 0;
    var i: usize = 0;
    while (i < pixel_count) : (i += 1) {
        const offset = i * bpp;
        if (!pixels_equal(prev_frame + offset, curr_frame + offset, bpp)) {
            diff_mask[i / 8] |= @as(u8, 1) << @intCast(i % 8);
            changed_count += 1;
        }
    }

    // rle compress the diff mask
    var mask_rle: [256 * 1024]u8 = undefined;
    var mask_rle_size: u32 = 0;
    if (zig_rle_encode(&diff_mask, mask_bytes, &mask_rle, &mask_rle_size) == 0) {
        return 0;
    }

    // write mask
    write_u32_le(output + out_pos, mask_rle_size);
    out_pos += 4;
    var mi: usize = 0;
    while (mi < mask_rle_size) : (mi += 1) {
        output[out_pos + mi] = mask_rle[mi];
    }
    out_pos += mask_rle_size;

    // extract changed chars
    var changed_chars: [512 * 1024]u8 = undefined;
    var cc_idx: usize = 0;
    i = 0;
    while (i < pixel_count) : (i += 1) {
        if ((diff_mask[i / 8] & (@as(u8, 1) << @intCast(i % 8))) != 0) {
            const src_idx = if (has_color) i * 4 else i;
            changed_chars[cc_idx] = curr_frame[src_idx];
            cc_idx += 1;
        }
    }

    // rle compress changed chars
    var chars_rle: [1024 * 1024]u8 = undefined;
    var chars_rle_size: u32 = 0;
    if (changed_count > 0) {
        if (zig_rle_encode(&changed_chars, changed_count, &chars_rle, &chars_rle_size) == 0) {
            return 0;
        }
    }

    write_u32_le(output + out_pos, chars_rle_size);
    out_pos += 4;
    var ci: usize = 0;
    while (ci < chars_rle_size) : (ci += 1) {
        output[out_pos + ci] = chars_rle[ci];
    }
    out_pos += chars_rle_size;

    if (has_color) {
        // extract changed colors
        var changed_colors: [512 * 1024 * 3]u8 = undefined;
        var col_idx: usize = 0;
        i = 0;
        while (i < pixel_count) : (i += 1) {
            if ((diff_mask[i / 8] & (@as(u8, 1) << @intCast(i % 8))) != 0) {
                const src_idx = i * 4;
                changed_colors[col_idx] = curr_frame[src_idx + 1];
                changed_colors[col_idx + 1] = curr_frame[src_idx + 2];
                changed_colors[col_idx + 2] = curr_frame[src_idx + 3];
                col_idx += 3;
            }
        }

        // rle compress changed colors
        var colors_rle: [2 * 1024 * 1024]u8 = undefined;
        var colors_rle_size: u32 = 0;
        if (changed_count > 0) {
            if (zig_rle_encode(&changed_colors, changed_count * 3, &colors_rle, &colors_rle_size) == 0) {
                return 0;
            }
        }

        write_u32_le(output + out_pos, colors_rle_size);
        out_pos += 4;
        var cri: usize = 0;
        while (cri < colors_rle_size) : (cri += 1) {
            output[out_pos + cri] = colors_rle[cri];
        }
        out_pos += colors_rle_size;
    }

    output_size.* = @intCast(out_pos);
    return 1;
}

// v4: decode P-frame, modifies frame_buffer in place
export fn zig_decode_pframe_v4(
    compressed: [*c]const u8,
    compressed_size: u32,
    frame_buffer: [*c]u8,
    pixel_count_arg: usize,
    color_mode: c_int,
) c_int {
    if (compressed == null or frame_buffer == null or compressed_size < 8 or pixel_count_arg == 0) {
        return 0;
    }

    const pixel_count = pixel_count_arg;
    const has_color = color_mode != 0;
    var in_pos: usize = 0;

    // read and decode diff mask
    const mask_bytes = (pixel_count + 7) / 8;
    const mask_rle_size = read_u32_le(compressed + in_pos);
    in_pos += 4;
    if (in_pos + mask_rle_size > compressed_size) return 0;

    var diff_mask: [128 * 1024]u8 = undefined;
    if (zig_rle_decode(compressed + in_pos, mask_rle_size, &diff_mask, mask_bytes) == 0) {
        return 0;
    }
    in_pos += mask_rle_size;

    // count changed pixels
    var changed_count: usize = 0;
    var i: usize = 0;
    while (i < pixel_count) : (i += 1) {
        if ((diff_mask[i / 8] & (@as(u8, 1) << @intCast(i % 8))) != 0) {
            changed_count += 1;
        }
    }

    // read and decode changed chars
    if (in_pos + 4 > compressed_size) return 0;
    const chars_rle_size = read_u32_le(compressed + in_pos);
    in_pos += 4;

    var changed_chars: [512 * 1024]u8 = undefined;
    if (chars_rle_size > 0) {
        if (in_pos + chars_rle_size > compressed_size) return 0;
        if (zig_rle_decode(compressed + in_pos, chars_rle_size, &changed_chars, changed_count) == 0) {
            return 0;
        }
        in_pos += chars_rle_size;
    }

    var changed_colors: [512 * 1024 * 3]u8 = undefined;
    if (has_color) {
        if (in_pos + 4 > compressed_size) return 0;
        const colors_rle_size = read_u32_le(compressed + in_pos);
        in_pos += 4;

        if (colors_rle_size > 0) {
            if (in_pos + colors_rle_size > compressed_size) return 0;
            if (zig_rle_decode(compressed + in_pos, colors_rle_size, &changed_colors, changed_count * 3) == 0) {
                return 0;
            }
        }
    }

    // apply changes to frame buffer
    var cc_idx: usize = 0;
    i = 0;
    while (i < pixel_count) : (i += 1) {
        if ((diff_mask[i / 8] & (@as(u8, 1) << @intCast(i % 8))) != 0) {
            if (has_color) {
                frame_buffer[i * 4] = changed_chars[cc_idx];
                frame_buffer[i * 4 + 1] = changed_colors[cc_idx * 3];
                frame_buffer[i * 4 + 2] = changed_colors[cc_idx * 3 + 1];
                frame_buffer[i * 4 + 3] = changed_colors[cc_idx * 3 + 2];
            } else {
                frame_buffer[i] = changed_chars[cc_idx];
            }
            cc_idx += 1;
        }
    }

    return 1;
}
