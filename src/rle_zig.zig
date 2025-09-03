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
