#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <errno.h>

#include "avascii.h"
#include "zig_rle.h"
#include <zstd.h>

#if defined(__APPLE__) || defined(__linux__)
#define AVASCII_POSIX 1
#include <unistd.h>
#endif

// structure to store frames for scrollback replay
struct FrameStorage {
    uint8_t **frames;
    size_t frame_size;
    uint32_t frame_count;
    uint32_t capacity;
};

static int framestorage_init(struct FrameStorage *fs, size_t frame_size, uint32_t initial_capacity) {
    if (fs == NULL || frame_size == 0) return 0;
    
    fs->frames = (uint8_t**)malloc(sizeof(uint8_t*) * initial_capacity);
    if (fs->frames == NULL) return 0;
    
    uint32_t i;
    for (i = 0; i < initial_capacity; i++) {
        fs->frames[i] = NULL;
    }
    
    fs->frame_size = frame_size;
    fs->frame_count = 0;
    fs->capacity = initial_capacity;
    return 1;
}

static int framestorage_add(struct FrameStorage *fs, const uint8_t *frame_data) {
    if (fs == NULL || frame_data == NULL) return 0;
    
    if (fs->frame_count >= fs->capacity) {
        uint32_t new_capacity = fs->capacity * 2;
        uint8_t **new_frames = (uint8_t**)realloc(fs->frames, sizeof(uint8_t*) * new_capacity);
        if (new_frames == NULL) return 0;
        
        fs->frames = new_frames;
        uint32_t i;
        for (i = fs->capacity; i < new_capacity; i++) {
            fs->frames[i] = NULL;
        }
        fs->capacity = new_capacity;
    }
    
    fs->frames[fs->frame_count] = (uint8_t*)malloc(fs->frame_size);
    if (fs->frames[fs->frame_count] == NULL) return 0;
    
    memcpy(fs->frames[fs->frame_count], frame_data, fs->frame_size);
    fs->frame_count++;
    return 1;
}

static void framestorage_free(struct FrameStorage *fs) {
    if (fs == NULL) return;
    
    if (fs->frames != NULL) {
        uint32_t i;
        for (i = 0; i < fs->frame_count; i++) {
            if (fs->frames[i] != NULL) {
                free(fs->frames[i]);
            }
        }
        free(fs->frames);
    }
    
    fs->frames = NULL;
    fs->frame_count = 0;
    fs->capacity = 0;
}

static struct FrameStorage g_frame_storage = {0};

static int read_exact(FILE *f, void *dst, size_t n) {
    if (f == NULL || dst == NULL) return 0;
    size_t got = fread(dst, 1, n, f);
    if (got != n) return 0;
    return 1;
}

static int read_u16_le(FILE *f, uint16_t *out) {
    if (f == NULL || out == NULL) return 0;
    uint8_t b[2];
    if (read_exact(f, b, 2) == 0) return 0;
    *out = (uint16_t)((uint16_t)b[0] | ((uint16_t)b[1] << 8));
    return 1;
}

static int read_u32_le(FILE *f, uint32_t *out) {
    if (f == NULL || out == NULL) return 0;
    uint8_t b[4];
    if (read_exact(f, b, 4) == 0) return 0;
    *out = (uint32_t)((uint32_t)b[0] |
                      ((uint32_t)b[1] << 8) |
                      ((uint32_t)b[2] << 16) |
                      ((uint32_t)b[3] << 24));
    return 1;
}

static int read_u64_le(FILE *f, uint64_t *out) {
    if (f == NULL || out == NULL) return 0;
    uint8_t b[8];
    if (read_exact(f, b, 8) == 0) return 0;
    *out = ((uint64_t)b[0]) |
           ((uint64_t)b[1] << 8)  |
           ((uint64_t)b[2] << 16) |
           ((uint64_t)b[3] << 24) |
           ((uint64_t)b[4] << 32) |
           ((uint64_t)b[5] << 40) |
           ((uint64_t)b[6] << 48) |
           ((uint64_t)b[7] << 56);
    return 1;
}

// decompress rle frame back to raw ascii using zig implementation
// format: [count][char][count][char]... where count is uint8_t (1-255)
static int rle_decode_frame(const uint8_t *compressed, uint32_t comp_size,
                           uint8_t *output, size_t output_size) {
    // use zig-optimized implementation
    return zig_rle_decode(compressed, comp_size, output, output_size);
}

// decompress rle frame with color data using zig implementation
// format: [count][char][r][g][b]... where count is uint8_t (1-255)
static int rle_decode_frame_color(const uint8_t *compressed, uint32_t comp_size,
                                  uint8_t *output, size_t pixel_count) {
    return zig_rle_decode_color(compressed, comp_size, output, pixel_count);
}

static uint64_t now_ns(void) {
    struct timespec ts;
    int ok = clock_gettime(CLOCK_MONOTONIC, &ts);
    if (ok != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void sleep_ns(uint64_t ns) {
    struct timespec req;
    req.tv_sec  = (time_t)(ns / 1000000000ull);
    req.tv_nsec = (long)(ns % 1000000000ull);
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
        // retry if interrupted
    }
}

static void term_end(void);

static volatile sig_atomic_t g_interrupted = 0;

static void on_sigint(int sig) {
    (void)sig;
    g_interrupted = 1;
    // clean up frame storage
    framestorage_free(&g_frame_storage);
    // ensure terminal is restored on interrupt - use write for signal safety
    const char restore[] = "\x1b[1 q\x1b[?7h\x1b[?25h\x1b[?1049l";
    ssize_t result = write(STDOUT_FILENO, restore, sizeof(restore) - 1);
    (void)result; // silence unused warning
    _exit(0); // use _exit instead of exit for signal safety
}

static void term_begin(void) {
    fwrite("\x1b[?1049h", 1, 7, stdout);
    fwrite("\x1b[2J", 1, 4, stdout);
    fwrite("\x1b[4 q", 1, 4, stdout);
    fwrite("\x1b[?25l", 1, 6, stdout);
    fwrite("\x1b[H", 1, 3, stdout);
    fwrite("\x1b[?7l", 1, 5, stdout);
    fflush(stdout);
    setvbuf(stdout, NULL, _IONBF, 0);
}

static void term_end(void) {
    static int already_called = 0;
    if (already_called) return; // prevent double restoration
    already_called = 1;
    
    framestorage_free(&g_frame_storage);
    
    // restore terminal state
    fwrite("\x1b[1 q", 1, 4, stdout);
    fwrite("\x1b[?7h\x1b[?25h\x1b[?1049l", 1, 17, stdout);
    
    fflush(stdout);
}

struct AudioPipe {
    FILE *fp;
    int active;
};

static int write_wav_header(FILE *p, uint32_t sample_rate, uint16_t channels,
                            uint16_t bits_per_sample, uint32_t total_samples) {
    if (p == NULL) return 0;

    uint32_t byte_rate = sample_rate * channels * (uint32_t)(bits_per_sample / 8u);
    uint16_t block_align = (uint16_t)(channels * (bits_per_sample / 8u));
    uint32_t data_bytes = total_samples * channels * (uint32_t)(bits_per_sample / 8u);
    uint32_t riff_size = 36u + data_bytes;

    if (fwrite("RIFF", 1, 4, p) != 4) return 0;
    if (fwrite(&riff_size, 4, 1, p) != 1) return 0;
    if (fwrite("WAVE", 1, 4, p) != 4) return 0;

    if (fwrite("fmt ", 1, 4, p) != 4) return 0;
    uint32_t fmt_size = 16u;
    uint16_t audio_format = 1u; // pcm
    if (fwrite(&fmt_size, 4, 1, p) != 1) return 0;
    if (fwrite(&audio_format, 2, 1, p) != 1) return 0;
    if (fwrite(&channels, 2, 1, p) != 1) return 0;
    if (fwrite(&sample_rate, 4, 1, p) != 1) return 0;
    if (fwrite(&byte_rate, 4, 1, p) != 1) return 0;
    if (fwrite(&block_align, 2, 1, p) != 1) return 0;
    if (fwrite(&bits_per_sample, 2, 1, p) != 1) return 0;

    if (fwrite("data", 1, 4, p) != 4) return 0;
    if (fwrite(&data_bytes, 4, 1, p) != 1) return 0;
    return 1;
}

static int audiopipe_open(struct AudioPipe *ap, uint32_t sample_rate,
                          uint16_t channels, uint16_t bits_per_sample,
                          uint32_t total_samples) {
    if (ap == NULL) return 0;
    ap->fp = NULL;
    ap->active = 0;

#if AVASCII_POSIX
    // prefer aplay on linux, afplay on macos
    const char *cmd =
    #if defined(__APPLE__)
        "afplay -";
    #else
        "aplay -q -";
    #endif

    FILE *p = popen(cmd, "w");
    if (p == NULL) {
        return 0;
    }
    if (write_wav_header(p, sample_rate, channels, bits_per_sample, total_samples) == 0) {
        pclose(p);
        return 0;
    }
    ap->fp = p;
    ap->active = 1;
    return 1;
#else
    (void)sample_rate; (void)channels; (void)bits_per_sample; (void)total_samples;
    return 0;
#endif
}

static void audiopipe_close(struct AudioPipe *ap) {
    if (ap == NULL) return;
    if (ap->fp != NULL) {
#if AVASCII_POSIX
        pclose(ap->fp);
#endif
        ap->fp = NULL;
    }
    ap->active = 0;
}

static int read_header(FILE *f, struct AvasciiHeader *h) {
    if (f == NULL || h == NULL) return 0;

    if (read_exact(f, h->magic, 8) == 0) return 0;
    if (read_u16_le(f, &h->version) == 0) return 0;
    if (read_u16_le(f, &h->width) == 0) return 0;
    if (read_u16_le(f, &h->height) == 0) return 0;
    if (read_u16_le(f, &h->fps_num) == 0) return 0;
    if (read_u16_le(f, &h->fps_den) == 0) return 0;
    if (read_u32_le(f, &h->frame_count) == 0) return 0;

    if (read_u32_le(f, &h->sample_rate) == 0) return 0;
    if (read_u16_le(f, &h->channels) == 0) return 0;
    if (read_u16_le(f, &h->bits_per_sample) == 0) return 0;
    if (read_u64_le(f, &h->audio_samples) == 0) return 0;

    if (read_u64_le(f, &h->video_offset) == 0) return 0;
    if (read_u64_le(f, &h->audio_offset) == 0) return 0;

    if (read_exact(f, h->flags, sizeof(h->flags)) == 0) return 0;

    return 1;
}

static int header_valid(const struct AvasciiHeader *h) {
    if (h == NULL) return 0;

    if (memcmp(h->magic, "AVASCII", 7) != 0) return 0;
    if (h->version != AVASCII_VERSION_GRAYSCALE && 
        h->version != AVASCII_VERSION_COLOR &&
        h->version != AVASCII_VERSION_DELTA &&
        h->version != AVASCII_VERSION_OPTIMIZED &&
        h->version != AVASCII_VERSION_COMPRESSED) return 0;
    if (h->width == 0 || h->height == 0) return 0;
    if (h->fps_num == 0 || h->fps_den == 0) return 0;
    if (h->frame_count == 0) return 0;

    // if audio is present, these must be consistent
    if (h->audio_offset != 0 || h->sample_rate != 0 || h->channels != 0 || h->bits_per_sample != 0) {
        if (h->sample_rate == 0) return 0;
        if (h->channels != 1 && h->channels != 2) return 0;
        if (h->bits_per_sample != 8 && h->bits_per_sample != 16) return 0;
        if (h->audio_samples == 0) return 0;
        if (h->audio_offset == 0) return 0;
    }

    if (h->video_offset < sizeof(struct AvasciiHeader)) return 0;

    // validate flags field
    if (h->version == AVASCII_VERSION_GRAYSCALE) {
        // v1: all flags must be zero
        size_t k;
        for (k = 0; k < sizeof(h->flags); k++) {
            if (h->flags[k] != 0) return 0;
        }
    } else if (h->version == AVASCII_VERSION_COLOR) {
        // v2: first byte is color mode, rest must be zero
        uint8_t color_mode = h->flags[0];
        if (color_mode != AVASCII_COLOR_MODE_GRAYSCALE && color_mode != AVASCII_COLOR_MODE_TRUECOLOR) {
            return 0;
        }
        size_t k;
        for (k = 1; k < sizeof(h->flags); k++) {
            if (h->flags[k] != 0) return 0;
        }
    } else if (h->version == AVASCII_VERSION_DELTA || h->version == AVASCII_VERSION_OPTIMIZED) {
        // v3/v4: flags[0] = color mode, flags[1] = keyframe interval, rest must be zero
        uint8_t color_mode = h->flags[0];
        if (color_mode != AVASCII_COLOR_MODE_GRAYSCALE && color_mode != AVASCII_COLOR_MODE_TRUECOLOR) {
            return 0;
        }
        size_t k;
        for (k = 2; k < sizeof(h->flags); k++) {
            if (h->flags[k] != 0) return 0;
        }
    } else if (h->version == AVASCII_VERSION_COMPRESSED) {
        // v5: flags[0] = color mode, flags[1] = keyframe interval, flags[2] = zstd level
        uint8_t color_mode = h->flags[0];
        if (color_mode != AVASCII_COLOR_MODE_GRAYSCALE && color_mode != AVASCII_COLOR_MODE_TRUECOLOR) {
            return 0;
        }
        size_t k;
        for (k = 3; k < sizeof(h->flags); k++) {
            if (h->flags[k] != 0) return 0;
        }
    }

    return 1;
}

static int is_truecolor_mode(const struct AvasciiHeader *h) {
    if (h == NULL) return 0;
    if ((h->version == AVASCII_VERSION_COLOR || 
         h->version == AVASCII_VERSION_DELTA ||
         h->version == AVASCII_VERSION_OPTIMIZED ||
         h->version == AVASCII_VERSION_COMPRESSED) && 
        h->flags[0] == AVASCII_COLOR_MODE_TRUECOLOR) {
        return 1;
    }
    return 0;
}

static int is_delta_mode(const struct AvasciiHeader *h) {
    if (h == NULL) return 0;
    return h->version == AVASCII_VERSION_DELTA;
}

static int is_v4_mode(const struct AvasciiHeader *h) {
    if (h == NULL) return 0;
    return h->version == AVASCII_VERSION_OPTIMIZED;
}

static int is_v5_mode(const struct AvasciiHeader *h) {
    if (h == NULL) return 0;
    return h->version == AVASCII_VERSION_COMPRESSED;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s file.avascii [--no-audio] [--slow N]\n",
                (argv != NULL && argv[0] != NULL) ? argv[0] : "avascii_player");
        fprintf(stderr, "  --slow N: multiply frame time by N (e.g., --slow 2 for half speed)\n");
        return 1;
    }

    const char *path = argv[1];
    int disable_audio = 0;
    int speed_multiplier = 1;
    
    int arg_i;
    for (arg_i = 2; arg_i < argc; arg_i++) {
        if (argv[arg_i] != NULL && strcmp(argv[arg_i], "--no-audio") == 0) {
            disable_audio = 1;
        } else if (argv[arg_i] != NULL && strcmp(argv[arg_i], "--slow") == 0 && arg_i + 1 < argc) {
            speed_multiplier = atoi(argv[arg_i + 1]);
            if (speed_multiplier < 1) speed_multiplier = 1;
            arg_i++;
        }
    }

    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        fprintf(stderr, "error: cannot open file\n");
        return 1;
    }

    struct AvasciiHeader h;
    if (read_header(fp, &h) == 0 || header_valid(&h) == 0) {
        fprintf(stderr, "error: invalid avascii header\n");
        fclose(fp);
        return 1;
    }

    uint64_t frame_size = (uint64_t)h.width * (uint64_t)h.height;
    int color_mode = is_truecolor_mode(&h);
    int delta_mode = is_delta_mode(&h);
    int v4_mode = is_v4_mode(&h);
    int v5_mode = is_v5_mode(&h);
    int bytes_per_pixel = color_mode != 0 ? 4 : 1;

    // allocate render buffer
    // grayscale: width+1 per row (char + newline)
    // color: worst case ~20 bytes per pixel for escape sequence + char + newline per row
    size_t out_row = (size_t)h.width + 1u;
    size_t out_frame_bytes;
    if (color_mode != 0) {
        // color mode: "\x1b[38;2;RRR;GGG;BBBm" (max 19 chars) + char per pixel + newline + reset
        out_frame_bytes = (size_t)h.width * 20u * (size_t)h.height + (size_t)h.height * 10u;
    } else {
        out_frame_bytes = out_row * (size_t)h.height;
    }
    uint8_t *render = (uint8_t*)malloc(out_frame_bytes);
    if (render == NULL) {
        fprintf(stderr, "error: oom render buffer\n");
        fclose(fp);
        return 1;
    }
    
    // for delta/v4/v5 mode, we need a persistent frame buffer to accumulate changes
    uint8_t *prev_framebuf = NULL;
    if (delta_mode != 0 || v4_mode != 0 || v5_mode != 0) {
        size_t prev_size = (size_t)frame_size * (size_t)bytes_per_pixel;
        prev_framebuf = (uint8_t*)calloc(1, prev_size);
        if (prev_framebuf == NULL) {
            fprintf(stderr, "error: oom delta frame buffer\n");
            free(render);
            fclose(fp);
            return 1;
        }
    }
    
    // zstd decompression context for v5
    ZSTD_DCtx *zstd_ctx = NULL;
    uint8_t *zstd_buf = NULL;
    size_t zstd_buf_size = 0;
    if (v5_mode != 0) {
        zstd_ctx = ZSTD_createDCtx();
        zstd_buf_size = (size_t)frame_size * (size_t)bytes_per_pixel * 4 + (size_t)frame_size * 4;
        zstd_buf = (uint8_t*)malloc(zstd_buf_size);
        if (zstd_ctx == NULL || zstd_buf == NULL) {
            fprintf(stderr, "error: oom zstd buffers\n");
            if (zstd_ctx != NULL) ZSTD_freeDCtx(zstd_ctx);
            if (zstd_buf != NULL) free(zstd_buf);
            if (prev_framebuf != NULL) free(prev_framebuf);
            free(render);
            fclose(fp);
            return 1;
        }
    }

    // initialize frame storage for scrollback replay (only for grayscale - color frames too large)
    if (color_mode == 0) {
        if (framestorage_init(&g_frame_storage, out_frame_bytes, h.frame_count) == 0) {
            fprintf(stderr, "warning: cannot allocate frame storage, scrollback replay disabled\n");
        }
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sigint;
    sa.sa_flags = SA_RESTART; // restart interrupted system calls
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    term_begin();

    // audio setup: we only handle 44.1k mono 16-bit gracefully because that is what the converter emits
    struct AudioPipe ap = {0};
    int do_audio = 0;
    int compressed_format = 1; // assume compressed format for now
    
    if (disable_audio == 0 &&
        h.audio_offset != 0 &&
        h.sample_rate == 44100u &&
        h.channels == 1u &&
        h.bits_per_sample == 16u) {
        if (audiopipe_open(&ap, h.sample_rate, h.channels, h.bits_per_sample, (uint32_t)h.audio_samples) != 0) {
            do_audio = 1;
        } else {
            fprintf(stderr, "warning: failed to open system audio player, continuing without audio\n");
        }
    }

    if (fseeko(fp, (off_t)h.video_offset, SEEK_SET) != 0) {
        fprintf(stderr, "error: seek video_offset\n");
        term_end();
        free(render);
        fclose(fp);
        if (ap.active != 0) audiopipe_close(&ap);
        return 1;
    }

    uint64_t audio_cursor = 0;
    uint64_t audio_total  = h.audio_samples;
    uint64_t acc = 0;
    uint64_t num = (uint64_t)h.sample_rate * (uint64_t)h.fps_den;
    uint64_t den = (uint64_t)h.fps_num;

    // for compressed format, pre-load audio to avoid file seeking during playback
    uint8_t *preloaded_audio = NULL;
    size_t preloaded_audio_size = 0;
    
    if (do_audio != 0 && compressed_format != 0 && h.audio_offset != 0) {
        long video_pos = ftell(fp);
        
        if (fseeko(fp, (off_t)h.audio_offset, SEEK_SET) == 0) {
            preloaded_audio_size = (size_t)h.audio_samples * 2u;
            
            // warn for large audio buffers (>100MB)
            if (preloaded_audio_size > 100 * 1024 * 1024) {
                fprintf(stderr, "warning: loading large audio buffer (%.1f MB) into memory\n", 
                        preloaded_audio_size / (1024.0 * 1024.0));
            }
            
            preloaded_audio = (uint8_t*)malloc(preloaded_audio_size);
            if (preloaded_audio != NULL) {
                if (read_exact(fp, preloaded_audio, preloaded_audio_size) == 0) {
                    free(preloaded_audio);
                    preloaded_audio = NULL;
                    preloaded_audio_size = 0;
                }
            } else {
                fprintf(stderr, "warning: failed to allocate %.1f MB for audio buffer\n", 
                        preloaded_audio_size / (1024.0 * 1024.0));
                preloaded_audio_size = 0;
            }
        }
        
        if (video_pos >= 0) {
            fseeko(fp, video_pos, SEEK_SET);
        }
    } else {
        // disable audio for compressed format if we can't pre-load it
        if (compressed_format != 0) {
            audiopipe_close(&ap);
            do_audio = 0;
        }
    }

    uint64_t period_ns = (uint64_t)h.fps_den * 1000000000ull / (uint64_t)h.fps_num;
    uint64_t t0 = now_ns();

    // frame buffer: 1 byte per pixel for grayscale, 4 bytes per pixel for color
    size_t framebuf_size = (color_mode != 0) ? (size_t)frame_size * 4u : (size_t)frame_size;
    uint8_t *framebuf = (uint8_t*)malloc(framebuf_size);
    if (framebuf == NULL) {
        fprintf(stderr, "error: oom frame buffer\n");
        term_end();
        free(render);
        fclose(fp);
        if (ap.active != 0) audiopipe_close(&ap);
        return 1;
    }

    if (do_audio != 0 && compressed_format == 0) {
        // only for uncompressed format - compressed format handles audio separately
        if (fseeko(fp, (off_t)h.audio_offset, SEEK_SET) != 0) {
            fprintf(stderr, "warning: cannot seek audio; disabling audio\n");
            audiopipe_close(&ap);
            do_audio = 0;
            if (fseeko(fp, (off_t)h.video_offset, SEEK_SET) != 0) {
                fprintf(stderr, "error: seek video_offset\n");
                term_end();
                free(framebuf);
                free(render);
                fclose(fp);
                return 1;
            }
        } else {
            if (fseeko(fp, (off_t)h.video_offset, SEEK_SET) != 0) {
                fprintf(stderr, "error: seek video_offset\n");
                term_end();
                free(framebuf);
                free(render);
                fclose(fp);
                if (ap.active != 0) audiopipe_close(&ap);
                return 1;
            }
        }
    }

    uint32_t i;
    for (i = 0; i < h.frame_count; i++) {
        if (g_interrupted != 0) break;

        uint8_t frame_type = AVASCII_FRAME_TYPE_I;
        
        // v3/v4/v5: read frame type before size
        if (delta_mode != 0 || v4_mode != 0 || v5_mode != 0) {
            if (read_exact(fp, &frame_type, 1) == 0) {
                fprintf(stderr, "error: cannot read frame type at frame %u\n", (unsigned)i);
                break;
            }
        }

        uint32_t comp_size;
        if (read_u32_le(fp, &comp_size) == 0) {
            fprintf(stderr, "error: cannot read frame size at frame %u\n", (unsigned)i);
            break;
        }
        
        // sanity check compressed size - allow reasonable compression ratios
        size_t max_comp_size = (color_mode != 0) ? frame_size * 12 : frame_size * 3;
        if (delta_mode != 0 || v4_mode != 0 || v5_mode != 0) {
            max_comp_size = frame_size * (size_t)bytes_per_pixel * 4 + frame_size * 4;
        }
        if (comp_size == 0 || comp_size > max_comp_size) {
            fprintf(stderr, "error: invalid frame size %u at frame %u (expected 1-%zu), stopping\n", 
                    comp_size, (unsigned)i, max_comp_size);
            break;
        }
        
        uint8_t *comp_data = (uint8_t*)malloc(comp_size);
        if (comp_data == NULL) {
            fprintf(stderr, "warning: oom compressed frame at frame %u\n", (unsigned)i);
            break;
        }
        
        if (read_exact(fp, comp_data, comp_size) == 0) {
            fprintf(stderr, "error: truncated compressed frame at frame %u\n", (unsigned)i);
            free(comp_data);
            break;
        }
        
        int decode_ok = 0;
        
        if (v5_mode != 0) {
            // v5: decompress zstd first, then decode as v4
            size_t decompressed_size = ZSTD_decompressDCtx(zstd_ctx, zstd_buf, zstd_buf_size,
                                                           comp_data, comp_size);
            if (ZSTD_isError(decompressed_size)) {
                fprintf(stderr, "error: zstd decompress failed at frame %u: %s\n", 
                        (unsigned)i, ZSTD_getErrorName(decompressed_size));
                free(comp_data);
                break;
            }
            
            if (frame_type == AVASCII_FRAME_TYPE_I) {
                decode_ok = zig_decode_iframe_v4(zstd_buf, (uint32_t)decompressed_size, prev_framebuf, 
                                                 (size_t)frame_size, color_mode);
            } else {
                decode_ok = zig_decode_pframe_v4(zstd_buf, (uint32_t)decompressed_size, prev_framebuf, 
                                                 (size_t)frame_size, color_mode);
            }
            
            if (decode_ok != 0) {
                memcpy(framebuf, prev_framebuf, (size_t)frame_size * (size_t)bytes_per_pixel);
            }
        } else if (v4_mode != 0) {
            if (frame_type == AVASCII_FRAME_TYPE_I) {
                decode_ok = zig_decode_iframe_v4(comp_data, comp_size, prev_framebuf, 
                                                 (size_t)frame_size, color_mode);
            } else {
                decode_ok = zig_decode_pframe_v4(comp_data, comp_size, prev_framebuf, 
                                                 (size_t)frame_size, color_mode);
            }
            
            if (decode_ok != 0) {
                memcpy(framebuf, prev_framebuf, (size_t)frame_size * (size_t)bytes_per_pixel);
            }
        } else if (delta_mode != 0) {
            if (frame_type == AVASCII_FRAME_TYPE_I) {
                if (color_mode != 0) {
                    decode_ok = rle_decode_frame_color(comp_data, comp_size, prev_framebuf, (size_t)frame_size);
                } else {
                    decode_ok = rle_decode_frame(comp_data, comp_size, prev_framebuf, (size_t)frame_size);
                }
            } else {
                decode_ok = zig_delta_decode(comp_data, comp_size, prev_framebuf, 
                                             (size_t)frame_size, bytes_per_pixel);
            }
            
            if (decode_ok != 0) {
                memcpy(framebuf, prev_framebuf, (size_t)frame_size * (size_t)bytes_per_pixel);
            }
        } else {
            // v1/v2: simple RLE per frame
            if (color_mode != 0) {
                decode_ok = rle_decode_frame_color(comp_data, comp_size, framebuf, (size_t)frame_size);
            } else {
                decode_ok = rle_decode_frame(comp_data, comp_size, framebuf, (size_t)frame_size);
            }
        }
        
        if (decode_ok == 0) {
            fprintf(stderr, "error: decompression failed at frame %u (type=%u), stopping playback\n", 
                    (unsigned)i, (unsigned)frame_type);
            free(comp_data);
            break;
        }
        
        free(comp_data);

        size_t render_len = 0;
        
        if (color_mode != 0) {
            // render with true color escape sequences
            uint8_t last_r = 0, last_g = 0, last_b = 0;
            int color_set = 0;
            
            uint16_t y;
            for (y = 0; y < h.height; y++) {
                uint16_t x;
                for (x = 0; x < h.width; x++) {
                    size_t src_off = ((size_t)y * (size_t)h.width + (size_t)x) * 4;
                    uint8_t ch = framebuf[src_off];
                    uint8_t r = framebuf[src_off + 1];
                    uint8_t g = framebuf[src_off + 2];
                    uint8_t b = framebuf[src_off + 3];
                    
                    // only emit color change if color differs from last
                    if (color_set == 0 || r != last_r || g != last_g || b != last_b) {
                        int n = snprintf((char*)render + render_len, out_frame_bytes - render_len,
                                        "\x1b[38;2;%u;%u;%um", r, g, b);
                        if (n > 0) render_len += (size_t)n;
                        last_r = r;
                        last_g = g;
                        last_b = b;
                        color_set = 1;
                    }
                    
                    if (render_len < out_frame_bytes) {
                        render[render_len++] = ch;
                    }
                }
                // add newline after each row except the last one (to prevent scroll jitter)
                if (y < h.height - 1 && render_len < out_frame_bytes) {
                    render[render_len++] = '\n';
                }
            }
            // reset color and clear to end of screen (prevents artifacts)
            if (render_len + 8 <= out_frame_bytes) {
                memcpy(render + render_len, "\x1b[0m\x1b[J", 7);
                render_len += 7;
            }
        } else {
            // grayscale rendering
            uint16_t y;
            for (y = 0; y < h.height; y++) {
                size_t src_off = (size_t)y * (size_t)h.width;
                size_t dst_off = (size_t)y * out_row;
                memcpy(render + dst_off, framebuf + src_off, (size_t)h.width);
                render[dst_off + (size_t)h.width] = '\n';
            }
            render_len = out_row * (size_t)h.height - 1; // exclude final newline
        }

        // ensure cursor stays hidden and position at home
        fwrite("\x1b[?25l\x1b[H", 1, 9, stdout);
        fwrite(render, 1, render_len, stdout);
        fflush(stdout);
        
        // store frame for scrollback replay (grayscale only)
        if (color_mode == 0) {
            if (framestorage_add(&g_frame_storage, render) == 0) {
                fprintf(stderr, "warning: failed to store frame %u for replay\n", (unsigned)i);
            }
        }
        
        // add a small delay to let terminal process the frame
        struct timespec delay = {0, 1000000}; // 1ms
        nanosleep(&delay, NULL);

        if (do_audio != 0 && compressed_format == 0) {
            // complex audio sync only for uncompressed format
            // compute how many samples should have been played up to this frame (bresenham-style)
            // adjust for speed multiplier to keep audio in sync
            acc += num * (uint64_t)speed_multiplier;
            uint64_t should_total = acc / den;
            if (should_total > audio_cursor) {
                uint64_t delta = should_total - audio_cursor;
                if (delta > 0) {
                    if (delta > (audio_total - audio_cursor)) {
                        delta = (audio_total - audio_cursor);
                    }
                    uint64_t byte_off = h.audio_offset + audio_cursor * 2ull;
                    if (fseeko(fp, (off_t)byte_off, SEEK_SET) == 0) {
                        size_t bytes = (size_t)delta * 2u;
                        uint8_t *tmp = (uint8_t*)malloc(bytes);
                        if (tmp != NULL) {
                            if (read_exact(fp, tmp, bytes) != 0) {
                                size_t wrote = fwrite(tmp, 1, bytes, ap.fp);
                                (void)wrote;
                                fflush(ap.fp);
                            }
                            free(tmp);
                        }
                        // note: for compressed format, we read frames sequentially, so no seeking needed
                    }
                }
                audio_cursor = should_total;
            }
        } else if (do_audio != 0 && compressed_format != 0 && preloaded_audio != NULL) {
            // simple audio streaming for compressed format using pre-loaded data
            // adjust for speed multiplier to keep audio in sync
            acc += num * (uint64_t)speed_multiplier;
            uint64_t should_total = acc / den;
            
            if (should_total > audio_cursor && audio_cursor < audio_total) {
                uint64_t delta = should_total - audio_cursor;
                if (delta > (audio_total - audio_cursor)) {
                    delta = (audio_total - audio_cursor);
                }
                
                if (delta > 0) {
                    size_t byte_offset = (size_t)audio_cursor * 2u;
                    size_t bytes_to_write = (size_t)delta * 2u;
                    
                    if (byte_offset + bytes_to_write <= preloaded_audio_size) {
                        fwrite(preloaded_audio + byte_offset, 1, bytes_to_write, ap.fp);
                        fflush(ap.fp);
                    }
                }
                audio_cursor = should_total;
            }
        }

        uint64_t target = t0 + (uint64_t)i * period_ns * (uint64_t)speed_multiplier;
        uint64_t now = now_ns();
        if (now < target) {
            sleep_ns(target - now);
        }
    }

    term_end();

    if (ap.active != 0) {
        audiopipe_close(&ap);
    }

    if (preloaded_audio != NULL) {
        free(preloaded_audio);
    }

    if (prev_framebuf != NULL) {
        free(prev_framebuf);
    }
    
    if (zstd_ctx != NULL) {
        ZSTD_freeDCtx(zstd_ctx);
    }
    if (zstd_buf != NULL) {
        free(zstd_buf);
    }

    free(framebuf);
    free(render);
    fclose(fp);

    return 0;
}

