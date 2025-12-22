/* all comments are lowercase */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/samplefmt.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/mem.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <getopt.h>
#include <libgen.h>

#include "avascii.h"
#include "zig_rle.h"
#include <zstd.h>

static void print_usage(const char *p) {
    if (p == NULL) return;
    char *p_copy = strdup(p);
    if (p_copy == NULL) return;
    const char *p_base = basename(p_copy);

    fprintf(stderr, "usage: %s [options] -i <input.mp4> -o <output.avascii>\n", p_base);
    fprintf(stderr, "\noptions:\n");
    fprintf(stderr, "  -i, --input <path>      input video file\n");
    fprintf(stderr, "  -o, --output <path>     output avascii file\n");
    fprintf(stderr, "  -w, --width <cols>      output width in characters (default: 120)\n");
    fprintf(stderr, "  -h, --height <rows>     output height in characters (default: auto)\n");
    fprintf(stderr, "      --char-aspect <n>   aspect ratio of characters (w/h, default: 0.5)\n");
    fprintf(stderr, "  -f, --fps <n>           output framerate (default: from video)\n");
    fprintf(stderr, "  -r, --ramp <str>        custom character ramp (darkest to brightest)\n");
    fprintf(stderr, "  -p, --preset <name>     use a built-in character ramp preset\n");
    fprintf(stderr, "  -c, --color             enable true color mode (24-bit rgb foreground)\n");
    fprintf(stderr, "  -d, --delta             enable delta compression (v3)\n");
    fprintf(stderr, "      --v4                enable optimized compression (v4)\n");
    fprintf(stderr, "      --v5                enable zstd compression (v5, best compression)\n");
    fprintf(stderr, "      --zstd-level <n>    zstd compression level 1-22 (default: 3)\n");
    fprintf(stderr, "      --keyframe <n>      keyframe interval for delta mode (default: 30)\n");
    fprintf(stderr, "      --no-audio          disable audio processing\n");
    fprintf(stderr, "      --help              show this help\n");
    fprintf(stderr, "\nramp presets:\n");
    fprintf(stderr, "  classic, hq, ultra, smooth, unicode\n");

    free(p_copy);
}

struct Preset {
    const char *name;
    const char *ramp;
};

static const struct Preset presets[] = {
    {"classic", "@&%%qwnm0gqpdbkhao*+l;:,.' "},
    {"hq",      "@#$$%%&wnm0oagqpdbkhao*+=~-:;,^.'_ "},
    {"ultra",   "@#$$%%&wnm0oagqpdbkhao*+=~-:;,^.'_ "},
    {"smooth",  "@@##$$%%&&wmao*+-:. "},
    {"unicode", "█▉▊▋▌▍▎▏▖▗▘▙▚▛▜▝▞▟■□▪▫▬▭"},
    {NULL, NULL}
};

static const char *get_preset_ramp(const char *name) {
    if (name == NULL) return NULL;
    for (int i = 0; presets[i].name != NULL; i++) {
        if (strcmp(name, presets[i].name) == 0) {
            return presets[i].ramp;
        }
    }
    return NULL;
}

static int write_u16_le(FILE *f, uint16_t v) {
    if (f == NULL) return 0;
    uint8_t b[2];
    b[0] = (uint8_t)(v & 0xffu);
    b[1] = (uint8_t)((v >> 8) & 0xffu);
    size_t n = fwrite(b, 1, 2, f);
    if (n != 2) return 0;
    return 1;
}

static int write_u32_le(FILE *f, uint32_t v) {
    if (f == NULL) return 0;
    uint8_t b[4];
    b[0] = (uint8_t)(v & 0xffu);
    b[1] = (uint8_t)((v >> 8) & 0xffu);
    b[2] = (uint8_t)((v >> 16) & 0xffu);
    b[3] = (uint8_t)((v >> 24) & 0xffu);
    size_t n = fwrite(b, 1, 4, f);
    if (n != 4) return 0;
    return 1;
}

static int write_u64_le(FILE *f, uint64_t v) {
    if (f == NULL) return 0;
    uint8_t b[8];
    b[0] = (uint8_t)(v & 0xffu);
    b[1] = (uint8_t)((v >> 8) & 0xffu);
    b[2] = (uint8_t)((v >> 16) & 0xffu);
    b[3] = (uint8_t)((v >> 24) & 0xffu);
    b[4] = (uint8_t)((v >> 32) & 0xffu);
    b[5] = (uint8_t)((v >> 40) & 0xffu);
    b[6] = (uint8_t)((v >> 48) & 0xffu);
    b[7] = (uint8_t)((v >> 56) & 0xffu);
    size_t n = fwrite(b, 1, 8, f);
    if (n != 8) return 0;
    return 1;
}

static int write_header_le(FILE *f, const struct AvasciiHeader *h) {
    if (f == NULL || h == NULL) return 0;

    uint8_t magic[8];
    memset(magic, 0, sizeof(magic));
    size_t mlen = strlen(h->magic);
    if (mlen > 7) mlen = 7;
    memcpy(magic, h->magic, mlen);
    if (fwrite(magic, 1, 8, f) != 8) return 0;

    if (!write_u16_le(f, h->version)) return 0;
    if (!write_u16_le(f, h->width)) return 0;
    if (!write_u16_le(f, h->height)) return 0;
    if (!write_u16_le(f, h->fps_num)) return 0;
    if (!write_u16_le(f, h->fps_den)) return 0;
    if (!write_u32_le(f, h->frame_count)) return 0;

    if (!write_u32_le(f, h->sample_rate)) return 0;
    if (!write_u16_le(f, h->channels)) return 0;
    if (!write_u16_le(f, h->bits_per_sample)) return 0;
    if (!write_u64_le(f, h->audio_samples)) return 0;

    if (!write_u64_le(f, h->video_offset)) return 0;
    if (!write_u64_le(f, h->audio_offset)) return 0;

    if (fwrite(h->flags, 1, sizeof(h->flags), f) != sizeof(h->flags)) return 0;

    return 1;
}

struct RLEFrame {
    uint8_t *data;
    uint32_t size;
};

static int rle_encode_frame(const uint8_t *ascii_frame, size_t frame_size, 
                           struct RLEFrame *out) {
    if (ascii_frame == NULL || out == NULL || frame_size == 0) return 0;
    
    uint8_t *compressed = (uint8_t*)malloc(frame_size * 2);
    if (compressed == NULL) return 0;
    
    uint32_t actual_size = 0;
    int result = zig_rle_encode(ascii_frame, frame_size, compressed, &actual_size);
    
    if (result == 0 || actual_size == 0) {
        free(compressed);
        return 0;
    }
    
    uint8_t *final = (uint8_t*)realloc(compressed, actual_size);
    if (final == NULL) {
        out->data = compressed;
    } else {
        out->data = final;
    }
    out->size = actual_size;
    return 1;
}

static void rle_free_frame(struct RLEFrame *frame) {
    if (frame == NULL) return;
    if (frame->data != NULL) free(frame->data);
    frame->data = NULL;
    frame->size = 0;
}

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

struct AudioBuf {
    int16_t *data;
    size_t len;
    size_t cap;
};

static void abuf_free(struct AudioBuf *b) {
    if (b == NULL) return;
    if (b->data != NULL) free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static int abuf_reserve(struct AudioBuf *b, size_t need) {
    if (b == NULL) return 0;
    if (need <= b->cap) return 1;
    size_t ncap = b->cap == 0 ? 65536u : b->cap;
    while (ncap < need) {
        if (ncap > (SIZE_MAX / 2)) return 0;
        ncap *= 2;
    }
    int16_t *p = (int16_t*)realloc(b->data, ncap * sizeof(int16_t));
    if (p == NULL) return 0;
    b->data = p;
    b->cap = ncap;
    return 1;
}

__attribute__((unused))
static int abuf_append(struct AudioBuf *b, const int16_t *src, size_t nsamples) {
    if (b == NULL || src == NULL) return 0;
    if (!abuf_reserve(b, b->len + nsamples)) return 0;
    memcpy(b->data + b->len, src, nsamples * sizeof(int16_t));
    b->len += nsamples;
    return 1;
}

static void gray_to_ascii(const uint8_t *gray, int gw, int gh, int gstride,
                          const char *ramp, int ramp_len,
                          uint8_t *out_ascii)
{
    // use zig-optimized implementation
    zig_gray_to_ascii(gray, gw, gh, gstride, (const uint8_t*)ramp, ramp_len, out_ascii);
}

int main(int argc, char **argv) {
    struct Options {
        const char *in_path;
        const char *out_path;
        int out_w;
        int out_h;
        double char_aspect;
        int fps;
        const char *ramp;
        const char *preset;
        int no_audio;
        int color_mode;
        int delta_mode;
        int v4_mode;
        int v5_mode;
        int zstd_level;
        int keyframe_interval;
    };

    struct Options opts = {
        .in_path = NULL,
        .out_path = NULL,
        .out_w = 120,
        .out_h = 0,
        .char_aspect = 0.5,
        .fps = 0,
        .ramp = NULL,
        .preset = NULL,
        .no_audio = 0,
        .color_mode = 0,
        .delta_mode = 0,
        .v4_mode = 0,
        .v5_mode = 0,
        .zstd_level = 3,
        .keyframe_interval = AVASCII_DEFAULT_KEYFRAME_INTERVAL
    };

    static struct option long_options[] = {
        {"input",       required_argument, 0, 'i'},
        {"output",      required_argument, 0, 'o'},
        {"width",       required_argument, 0, 'w'},
        {"height",      required_argument, 0, 'h'},
        {"char-aspect", required_argument, 0, 1000},
        {"fps",         required_argument, 0, 'f'},
        {"ramp",        required_argument, 0, 'r'},
        {"preset",      required_argument, 0, 'p'},
        {"color",       no_argument,       0, 'c'},
        {"delta",       no_argument,       0, 'd'},
        {"v4",          no_argument,       0, 1004},
        {"v5",          no_argument,       0, 1005},
        {"zstd-level",  required_argument, 0, 1006},
        {"keyframe",    required_argument, 0, 1003},
        {"no-audio",    no_argument,       0, 1001},
        {"help",        no_argument,       0, 1002},
        {0, 0, 0, 0}
    };

    int opt_idx = 0;
    int c;
    while ((c = getopt_long(argc, argv, "i:o:w:h:f:r:p:cd", long_options, &opt_idx)) != -1) {
        switch (c) {
            case 'i': opts.in_path = optarg; break;
            case 'o': opts.out_path = optarg; break;
            case 'w': opts.out_w = atoi(optarg); break;
            case 'h': opts.out_h = atoi(optarg); break;
            case 'f': opts.fps = atoi(optarg); break;
            case 'r': opts.ramp = optarg; break;
            case 'p': opts.preset = optarg; break;
            case 'c': opts.color_mode = 1; break;
            case 'd': opts.delta_mode = 1; break;
            case 1000: opts.char_aspect = atof(optarg); break;
            case 1001: opts.no_audio = 1; break;
            case 1002: print_usage(argv[0]); return 0;
            case 1003: opts.keyframe_interval = atoi(optarg); break;
            case 1004: opts.v4_mode = 1; break;
            case 1005: opts.v5_mode = 1; break;
            case 1006: opts.zstd_level = atoi(optarg); break;
            default: return 1;
        }
    }

    if (opts.in_path == NULL || opts.out_path == NULL) {
        print_usage(argv[0]);
        return 1;
    }

    if (opts.out_w <= 0) {
        fprintf(stderr, "error: width must be > 0\n");
        return 1;
    }

    const char *final_ramp = NULL;
    if (opts.ramp != NULL) {
        final_ramp = opts.ramp;
    } else if (opts.preset != NULL) {
        final_ramp = get_preset_ramp(opts.preset);
        if (final_ramp == NULL) {
            fprintf(stderr, "error: unknown preset '%s'\n", opts.preset);
            return 1;
        }
    } else {
        final_ramp = get_preset_ramp("hq");
    }

    int ramp_len = (int)strlen(final_ramp);
    if (ramp_len < 2) {
        fprintf(stderr, "error: ascii ramp must have at least 2 characters\n");
        return 1;
    }

    AVFormatContext *fmt = NULL;
    if (avformat_open_input(&fmt, opts.in_path, NULL, NULL) != 0) {
        fprintf(stderr, "error: cannot open input\n");
        return 1;
    }

    if (avformat_find_stream_info(fmt, NULL) < 0) {
        fprintf(stderr, "error: cannot read stream info\n");
        avformat_close_input(&fmt);
        return 1;
    }

    int vindex = -1;
    int aindex = -1;
    for (int i = 0; i < (int)fmt->nb_streams; i++) {
        AVStream *st = fmt->streams[i];
        if (st == NULL || st->codecpar == NULL) continue;
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && vindex < 0) vindex = i;
        if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && aindex < 0) aindex = i;
    }

    if (vindex < 0) {
        fprintf(stderr, "error: no video stream found\n");
        avformat_close_input(&fmt);
        return 1;
    }

    const AVCodec *vdec = NULL;
    AVCodecContext *vctx = NULL;
    if (vindex >= 0) {
        AVStream *vs = fmt->streams[vindex];
        if (vs == NULL || vs->codecpar == NULL) { avformat_close_input(&fmt); return 1; }
        vdec = avcodec_find_decoder(vs->codecpar->codec_id);
        if (vdec == NULL) { fprintf(stderr, "error: video decoder not found\n"); avformat_close_input(&fmt); return 1; }
        vctx = avcodec_alloc_context3(vdec);
        if (vctx == NULL) { fprintf(stderr, "error: oom video ctx\n"); avformat_close_input(&fmt); return 1; }
        if (avcodec_parameters_to_context(vctx, vs->codecpar) < 0) { fprintf(stderr, "error: video params\n"); avcodec_free_context(&vctx); avformat_close_input(&fmt); return 1; }
        if (avcodec_open2(vctx, vdec, NULL) < 0) { fprintf(stderr, "error: open video decoder\n"); avcodec_free_context(&vctx); avformat_close_input(&fmt); return 1; }
    }

    int final_out_h = opts.out_h;
    if (final_out_h <= 0) {
        double aspect = (double)vctx->width / vctx->height;
        if (aspect > 0 && opts.char_aspect > 0) {
            final_out_h = (int)((opts.out_w / aspect) * opts.char_aspect);
        }
    }
    if (final_out_h <= 0) final_out_h = 1;

    const AVCodec *adec = NULL;
    AVCodecContext *actx = NULL;
    SwrContext *swr = NULL;
    int have_audio = 0;
    if (aindex >= 0 && !opts.no_audio) {
        AVStream *as = fmt->streams[aindex];
        if (as != NULL && as->codecpar != NULL) {
            adec = avcodec_find_decoder(as->codecpar->codec_id);
            if (adec != NULL) {
                actx = avcodec_alloc_context3(adec);
                if (actx != NULL) {
                    if (avcodec_parameters_to_context(actx, as->codecpar) == 0 &&
                        avcodec_open2(actx, adec, NULL) == 0) {
                        have_audio = 1;

                        swr = swr_alloc();
                        if (swr == NULL) {
                            fprintf(stderr, "warning: swr alloc failed, disabling audio\n");
                            avcodec_free_context(&actx);
                            have_audio = 0;
                        } else {
                            AVChannelLayout in_chl;
                            int in_has_layout = (actx->ch_layout.nb_channels > 0);
                            if (in_has_layout != 0) {
                                if (av_channel_layout_copy(&in_chl, &actx->ch_layout) != 0) {
                                    av_channel_layout_default(&in_chl, 2);
                                }
                            } else {
                                av_channel_layout_default(&in_chl, 2);
                            }

                            if (av_opt_set_chlayout(swr, "in_chlayout", &in_chl, 0) < 0) {
                                fprintf(stderr, "warning: set in_chlayout failed\n");
                            }
                            av_channel_layout_uninit(&in_chl);

                            if (av_opt_set_int(swr, "in_sample_rate", actx->sample_rate, 0) < 0) {
                                fprintf(stderr, "warning: set in_sample_rate failed\n");
                            }
                            if (av_opt_set_sample_fmt(swr, "in_sample_fmt", actx->sample_fmt, 0) < 0) {
                                fprintf(stderr, "warning: set in_sample_fmt failed\n");
                            }

                            AVChannelLayout out_chl;
                            av_channel_layout_default(&out_chl, 1);
                            if (av_opt_set_chlayout(swr, "out_chlayout", &out_chl, 0) < 0) {
                                fprintf(stderr, "warning: set out_chlayout failed\n");
                            }
                            av_channel_layout_uninit(&out_chl);

                            if (av_opt_set_int(swr, "out_sample_rate", 44100, 0) < 0) {
                                fprintf(stderr, "warning: set out_sample_rate failed\n");
                            }
                            if (av_opt_set_sample_fmt(swr, "out_sample_fmt", AV_SAMPLE_FMT_S16, 0) < 0) {
                                fprintf(stderr, "warning: set out_sample_fmt failed\n");
                            }

                            if (swr_init(swr) < 0) {
                                fprintf(stderr, "warning: swr init failed, disabling audio\n");
                                swr_free(&swr);
                                avcodec_free_context(&actx);
                                have_audio = 0;
                            }
                        }
                    } else {
                        avcodec_free_context(&actx);
                        have_audio = 0;
                    }
                }
            }
        }
    }

    int fps_num = 0, fps_den = 0;
    double frame_skip_ratio = 1.0;
    
    if (opts.fps > 0) {
        fps_num = opts.fps;
        fps_den = 1;
        
        AVRational g = av_guess_frame_rate(fmt, fmt->streams[vindex], NULL);
        if (g.num > 0 && g.den > 0) {
            double source_fps_val = (double)g.num / g.den;
            double target_fps_val = (double)fps_num / fps_den;
            
            if (fabs(source_fps_val - target_fps_val) > 0.1) {
                frame_skip_ratio = source_fps_val / target_fps_val;
                fprintf(stderr, "info: resampling from %.1f to %.1f fps (ratio: %.2f) - duration preserved\n",
                        source_fps_val, target_fps_val, frame_skip_ratio);
                if (frame_skip_ratio > 1.0) {
                    fprintf(stderr, "info: skipping frames to reduce fps\n");
                } else {
                    fprintf(stderr, "info: duplicating frames to increase fps\n");
                }
            }
        }
    } else {
        AVRational g = av_guess_frame_rate(fmt, fmt->streams[vindex], NULL);
        if (g.num > 0 && g.den > 0) {
            fps_num = g.num;
            fps_den = g.den;
        }
    }
    if (fps_num <= 0 || fps_den <= 0) { fps_num = 30; fps_den = 1; }

    // use rgb24 for color mode, gray8 for grayscale
    enum AVPixelFormat out_pix_fmt = opts.color_mode != 0 ? AV_PIX_FMT_RGB24 : AV_PIX_FMT_GRAY8;
    
    struct SwsContext *sws = sws_getContext(
        vctx->width, vctx->height, vctx->pix_fmt,
        opts.out_w, final_out_h, out_pix_fmt,
        SWS_BILINEAR, NULL, NULL, NULL
    );
    if (sws == NULL) {
        fprintf(stderr, "error: sws context\n");
        if (swr != NULL) swr_free(&swr);
        if (actx != NULL) avcodec_free_context(&actx);
        avcodec_free_context(&vctx);
        avformat_close_input(&fmt);
        return 1;
    }

    AVFrame *vf = av_frame_alloc();
    AVFrame *scaled = av_frame_alloc();
    if (vf == NULL || scaled == NULL) {
        fprintf(stderr, "error: oom frames\n");
        if (scaled != NULL) av_frame_free(&scaled);
        if (vf != NULL) av_frame_free(&vf);
        sws_freeContext(sws);
        if (swr != NULL) swr_free(&swr);
        if (actx != NULL) avcodec_free_context(&actx);
        avcodec_free_context(&vctx);
        avformat_close_input(&fmt);
        return 1;
    }
    scaled->format = out_pix_fmt;
    scaled->width = opts.out_w;
    scaled->height = final_out_h;
    if (av_frame_get_buffer(scaled, 32) < 0) {
        fprintf(stderr, "error: scaled frame buffer\n");
        av_frame_free(&scaled);
        av_frame_free(&vf);
        sws_freeContext(sws);
        if (swr != NULL) swr_free(&swr);
        if (actx != NULL) avcodec_free_context(&actx);
        avcodec_free_context(&vctx);
        avformat_close_input(&fmt);
        return 1;
    }
    
    // output buffer: 1 byte per pixel for grayscale, 4 bytes per pixel for color
    size_t pixel_count = (size_t)opts.out_w * (size_t)final_out_h;
    int bytes_per_pixel = opts.color_mode != 0 ? 4 : 1;
    size_t output_buf_size = pixel_count * (size_t)bytes_per_pixel;
    uint8_t *output_buf = (uint8_t*)malloc(output_buf_size);
    if (output_buf == NULL) {
        fprintf(stderr, "error: oom output buffer\n");
        av_frame_free(&scaled);
        av_frame_free(&vf);
        sws_freeContext(sws);
        if (swr != NULL) swr_free(&swr);
        if (actx != NULL) avcodec_free_context(&actx);
        avcodec_free_context(&vctx);
        avformat_close_input(&fmt);
        return 1;
    }
    
    // previous frame buffer for delta encoding (v3/v4/v5)
    uint8_t *prev_frame = NULL;
    uint8_t *delta_buf = NULL;
    if (opts.delta_mode != 0 || opts.v4_mode != 0 || opts.v5_mode != 0) {
        prev_frame = (uint8_t*)calloc(1, output_buf_size);
        delta_buf = (uint8_t*)malloc(output_buf_size * 4 + pixel_count * 4);
        if (prev_frame == NULL || delta_buf == NULL) {
            fprintf(stderr, "error: oom delta buffers\n");
            if (prev_frame != NULL) free(prev_frame);
            if (delta_buf != NULL) free(delta_buf);
            free(output_buf);
            av_frame_free(&scaled);
            av_frame_free(&vf);
            sws_freeContext(sws);
            if (swr != NULL) swr_free(&swr);
            if (actx != NULL) avcodec_free_context(&actx);
            avcodec_free_context(&vctx);
            avformat_close_input(&fmt);
            return 1;
        }
    }
    
    // zstd compression context and buffer (v5)
    ZSTD_CCtx *zstd_ctx = NULL;
    uint8_t *zstd_buf = NULL;
    size_t zstd_buf_size = 0;
    if (opts.v5_mode != 0) {
        zstd_ctx = ZSTD_createCCtx();
        zstd_buf_size = ZSTD_compressBound(output_buf_size * 4);
        zstd_buf = (uint8_t*)malloc(zstd_buf_size);
        if (zstd_ctx == NULL || zstd_buf == NULL) {
            fprintf(stderr, "error: oom zstd buffers\n");
            if (zstd_ctx != NULL) ZSTD_freeCCtx(zstd_ctx);
            if (zstd_buf != NULL) free(zstd_buf);
            if (prev_frame != NULL) free(prev_frame);
            if (delta_buf != NULL) free(delta_buf);
            free(output_buf);
            av_frame_free(&scaled);
            av_frame_free(&vf);
            sws_freeContext(sws);
            if (swr != NULL) swr_free(&swr);
            if (actx != NULL) avcodec_free_context(&actx);
            avcodec_free_context(&vctx);
            avformat_close_input(&fmt);
            return 1;
        }
        ZSTD_CCtx_setParameter(zstd_ctx, ZSTD_c_compressionLevel, opts.zstd_level);
    }

    FILE *out = fopen(opts.out_path, "wb");
    if (out == NULL) {
        fprintf(stderr, "error: cannot open output\n");
        free(output_buf);
        av_frame_free(&scaled);
        av_frame_free(&vf);
        sws_freeContext(sws);
        if (swr != NULL) swr_free(&swr);
        if (actx != NULL) avcodec_free_context(&actx);
        avcodec_free_context(&vctx);
        avformat_close_input(&fmt);
        return 1;
    }

    {
        size_t header_size = sizeof(struct AvasciiHeader);
        uint8_t *zero_header = (uint8_t*)calloc(1, header_size);
        if (zero_header == NULL) {
            fprintf(stderr, "error: oom header buffer\n");
            fclose(out);
            free(output_buf);
            av_frame_free(&scaled);
            av_frame_free(&vf);
            sws_freeContext(sws);
            if (swr != NULL) swr_free(&swr);
            if (actx != NULL) avcodec_free_context(&actx);
            avcodec_free_context(&vctx);
            avformat_close_input(&fmt);
            return 1;
        }
        if (fwrite(zero_header, 1, header_size, out) != header_size) {
            fprintf(stderr, "error: prewrite header\n");
            free(zero_header);
            fclose(out);
            free(output_buf);
            av_frame_free(&scaled);
            av_frame_free(&vf);
            sws_freeContext(sws);
            if (swr != NULL) swr_free(&swr);
            if (actx != NULL) avcodec_free_context(&actx);
            avcodec_free_context(&vctx);
            avformat_close_input(&fmt);
            return 1;
        }
        free(zero_header);
    }

    const uint64_t video_offset = sizeof(struct AvasciiHeader);
    if (fseeko(out, (off_t)video_offset, SEEK_SET) != 0) {
        fprintf(stderr, "error: seek to video_offset\n");
        fclose(out);
        free(output_buf);
        av_frame_free(&scaled);
        av_frame_free(&vf);
        sws_freeContext(sws);
        if (swr != NULL) swr_free(&swr);
        if (actx != NULL) avcodec_free_context(&actx);
        avcodec_free_context(&vctx);
        avformat_close_input(&fmt);
        return 1;
    }

    uint64_t frame_count = 0;
    double frame_accumulator = 0.0;
    struct AudioBuf audio = {0};

    AVPacket *pkt = av_packet_alloc();
    if (pkt == NULL) {
        fprintf(stderr, "error: oom packet\n");
        fclose(out);
        free(output_buf);
        av_frame_free(&scaled);
        av_frame_free(&vf);
        sws_freeContext(sws);
        if (swr != NULL) swr_free(&swr);
        if (actx != NULL) avcodec_free_context(&actx);
        avcodec_free_context(&vctx);
        avformat_close_input(&fmt);
        return 1;
    }

    int eof = 0;
    while (eof == 0) {
        int rr = av_read_frame(fmt, pkt);
        if (rr == AVERROR_EOF) {
            eof = 1;
            av_packet_unref(pkt);
        } else if (rr < 0) {
            fprintf(stderr, "warning: read_frame error, stopping\n");
            av_packet_unref(pkt);
            break;
        } else {
            if (pkt->stream_index == vindex) {
                if (avcodec_send_packet(vctx, pkt) < 0) {
                    fprintf(stderr, "warning: send video pkt\n");
                }
                av_packet_unref(pkt);
                while (1) {
                    int ret = avcodec_receive_frame(vctx, vf);
                    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
                    if (ret < 0) { fprintf(stderr, "warning: recv video frame\n"); break; }
                    
                    // frame rate resampling: decide whether to include this frame
                    frame_accumulator += 1.0;
                    if (frame_accumulator < frame_skip_ratio) {
                        continue; // skip this frame
                    }
                    frame_accumulator -= frame_skip_ratio;
                    
                    uint8_t *src_slices[4] = { vf->data[0], vf->data[1], vf->data[2], vf->data[3] };
                    int src_strides[4]     = { vf->linesize[0], vf->linesize[1], vf->linesize[2], vf->linesize[3] };
                    int sh = sws_scale(sws, (const uint8_t* const*)src_slices, src_strides,
                                       0, vctx->height, scaled->data, scaled->linesize);
                    if (sh <= 0) { fprintf(stderr, "warning: sws_scale\n"); continue; }

                    // convert frame to output format
                    if (opts.color_mode != 0) {
                        zig_rgb_to_ascii_color(scaled->data[0], opts.out_w, final_out_h, 
                                               scaled->linesize[0], (const uint8_t*)final_ramp, 
                                               ramp_len, output_buf);
                    } else {
                        gray_to_ascii(scaled->data[0], opts.out_w, final_out_h, 
                                     scaled->linesize[0], final_ramp, ramp_len, output_buf);
                    }
                    
                    struct RLEFrame rle_frame;
                    rle_frame.data = NULL;
                    rle_frame.size = 0;
                    
                    if (opts.v5_mode != 0) {
                        // v5: v4 encoding + zstd compression
                        int is_keyframe = (frame_count == 0) || 
                                          ((frame_count % (uint64_t)opts.keyframe_interval) == 0);
                        
                        uint8_t frame_type = is_keyframe ? AVASCII_FRAME_TYPE_I : AVASCII_FRAME_TYPE_P;
                        
                        uint8_t *v4_data = (uint8_t*)malloc(output_buf_size * 4);
                        if (v4_data == NULL) {
                            fprintf(stderr, "error: oom v5 compress buffer\n");
                            eof = 1;
                            break;
                        }
                        
                        uint32_t v4_size = 0;
                        int enc_ok;
                        
                        if (is_keyframe) {
                            enc_ok = zig_encode_iframe_v4(output_buf, pixel_count, opts.color_mode, 
                                                          v4_data, &v4_size);
                        } else {
                            enc_ok = zig_encode_pframe_v4(prev_frame, output_buf, pixel_count, 
                                                          opts.color_mode, v4_data, &v4_size);
                        }
                        
                        if (enc_ok == 0 || v4_size == 0) {
                            fprintf(stderr, "error: v5 encode frame %llu\n", (unsigned long long)frame_count);
                            free(v4_data);
                            eof = 1;
                            break;
                        }
                        
                        // compress with zstd
                        size_t zstd_size = ZSTD_compressCCtx(zstd_ctx, zstd_buf, zstd_buf_size,
                                                             v4_data, v4_size, opts.zstd_level);
                        free(v4_data);
                        
                        if (ZSTD_isError(zstd_size)) {
                            fprintf(stderr, "error: zstd compress frame %llu: %s\n", 
                                    (unsigned long long)frame_count, ZSTD_getErrorName(zstd_size));
                            eof = 1;
                            break;
                        }
                        
                        // write frame: [type(1)][compressed_size(4)][zstd_data...]
                        uint32_t out_size = (uint32_t)zstd_size;
                        if (fwrite(&frame_type, 1, 1, out) != 1 ||
                            write_u32_le(out, out_size) == 0 ||
                            fwrite(zstd_buf, 1, zstd_size, out) != zstd_size) {
                            fprintf(stderr, "error: write frame %llu\n", (unsigned long long)frame_count);
                            eof = 1;
                            break;
                        }
                        
                        memcpy(prev_frame, output_buf, output_buf_size);
                        
                    } else if (opts.v4_mode != 0) {
                        // v4: optimized compression with separate streams + diff masks
                        int is_keyframe = (frame_count == 0) || 
                                          ((frame_count % (uint64_t)opts.keyframe_interval) == 0);
                        
                        uint8_t frame_type = is_keyframe ? AVASCII_FRAME_TYPE_I : AVASCII_FRAME_TYPE_P;
                        
                        uint8_t *compressed = (uint8_t*)malloc(output_buf_size * 4);
                        if (compressed == NULL) {
                            fprintf(stderr, "error: oom v4 compress buffer\n");
                            eof = 1;
                            break;
                        }
                        
                        uint32_t actual_size = 0;
                        int enc_ok;
                        
                        if (is_keyframe) {
                            enc_ok = zig_encode_iframe_v4(output_buf, pixel_count, opts.color_mode, 
                                                          compressed, &actual_size);
                        } else {
                            enc_ok = zig_encode_pframe_v4(prev_frame, output_buf, pixel_count, 
                                                          opts.color_mode, compressed, &actual_size);
                        }
                        
                        if (enc_ok == 0 || actual_size == 0) {
                            fprintf(stderr, "error: v4 encode frame %llu\n", (unsigned long long)frame_count);
                            free(compressed);
                            eof = 1;
                            break;
                        }
                        
                        rle_frame.data = compressed;
                        rle_frame.size = actual_size;
                        
                        // write frame: [type(1)][size(4)][data...]
                        if (fwrite(&frame_type, 1, 1, out) != 1 ||
                            write_u32_le(out, rle_frame.size) == 0 ||
                            fwrite(rle_frame.data, 1, rle_frame.size, out) != rle_frame.size) {
                            fprintf(stderr, "error: write frame %llu\n", (unsigned long long)frame_count);
                            rle_free_frame(&rle_frame);
                            eof = 1;
                            break;
                        }
                        
                        memcpy(prev_frame, output_buf, output_buf_size);
                        
                    } else if (opts.delta_mode != 0) {
                        // v3: delta compression with I-frames and P-frames
                        int is_keyframe = (frame_count == 0) || 
                                          ((frame_count % (uint64_t)opts.keyframe_interval) == 0);
                        
                        uint8_t frame_type = is_keyframe ? AVASCII_FRAME_TYPE_I : AVASCII_FRAME_TYPE_P;
                        
                        if (is_keyframe) {
                            uint8_t *compressed = (uint8_t*)malloc(output_buf_size * 2);
                            if (compressed == NULL) {
                                fprintf(stderr, "error: oom compress buffer\n");
                                eof = 1;
                                break;
                            }
                            
                            uint32_t actual_size = 0;
                            int enc_ok;
                            if (opts.color_mode != 0) {
                                enc_ok = zig_rle_encode_color(output_buf, pixel_count, compressed, &actual_size);
                            } else {
                                enc_ok = zig_rle_encode(output_buf, pixel_count, compressed, &actual_size);
                            }
                            
                            if (enc_ok == 0 || actual_size == 0) {
                                fprintf(stderr, "error: compress I-frame %llu\n", (unsigned long long)frame_count);
                                free(compressed);
                                eof = 1;
                                break;
                            }
                            
                            rle_frame.data = compressed;
                            rle_frame.size = actual_size;
                        } else {
                            uint32_t delta_size = 0;
                            int enc_ok = zig_delta_encode(prev_frame, output_buf, pixel_count, 
                                                          bytes_per_pixel, delta_buf, &delta_size);
                            
                            if (enc_ok == 0 || delta_size == 0) {
                                fprintf(stderr, "error: delta encode frame %llu\n", (unsigned long long)frame_count);
                                eof = 1;
                                break;
                            }
                            
                            uint8_t *delta_copy = (uint8_t*)malloc(delta_size);
                            if (delta_copy == NULL) {
                                fprintf(stderr, "error: oom delta copy\n");
                                eof = 1;
                                break;
                            }
                            memcpy(delta_copy, delta_buf, delta_size);
                            
                            rle_frame.data = delta_copy;
                            rle_frame.size = delta_size;
                        }
                        
                        if (fwrite(&frame_type, 1, 1, out) != 1 ||
                            write_u32_le(out, rle_frame.size) == 0 ||
                            fwrite(rle_frame.data, 1, rle_frame.size, out) != rle_frame.size) {
                            fprintf(stderr, "error: write frame %llu\n", (unsigned long long)frame_count);
                            rle_free_frame(&rle_frame);
                            eof = 1;
                            break;
                        }
                        
                        memcpy(prev_frame, output_buf, output_buf_size);
                        
                    } else {
                        // v1/v2: simple RLE per frame
                        if (opts.color_mode != 0) {
                            uint8_t *compressed = (uint8_t*)malloc(pixel_count * 8);
                            if (compressed == NULL) {
                                fprintf(stderr, "error: oom color compress buffer\n");
                                eof = 1;
                                break;
                            }
                            
                            uint32_t actual_size = 0;
                            int enc_ok = zig_rle_encode_color(output_buf, pixel_count, compressed, &actual_size);
                            if (enc_ok == 0 || actual_size == 0) {
                                fprintf(stderr, "error: color compress frame %llu\n", (unsigned long long)frame_count);
                                free(compressed);
                                eof = 1;
                                break;
                            }
                            
                            rle_frame.data = compressed;
                            rle_frame.size = actual_size;
                        } else {
                            if (rle_encode_frame(output_buf, pixel_count, &rle_frame) == 0) {
                                fprintf(stderr, "error: compress frame %llu\n", (unsigned long long)frame_count);
                                eof = 1;
                                break;
                            }
                        }
                        
                        if (write_u32_le(out, rle_frame.size) == 0 ||
                            fwrite(rle_frame.data, 1, rle_frame.size, out) != rle_frame.size) {
                            fprintf(stderr, "error: write compressed frame %llu\n", (unsigned long long)frame_count);
                            rle_free_frame(&rle_frame);
                            eof = 1;
                            break;
                        }
                    }
                    
                    rle_free_frame(&rle_frame);
                    frame_count++;
                }
            } else if (have_audio != 0 && pkt->stream_index == aindex) {
                if (avcodec_send_packet(actx, pkt) < 0) {
                }
                av_packet_unref(pkt);
                while (1) {
                    AVFrame *af = av_frame_alloc();
                    if (af == NULL) break;
                    int ret = avcodec_receive_frame(actx, af);
                    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) { av_frame_free(&af); break; }
                    if (ret < 0) { av_frame_free(&af); break; }

                    int in_nb = af->nb_samples;
                    if (in_nb <= 0) { av_frame_free(&af); continue; }

                    int out_nb = av_rescale_rnd(swr_get_delay(swr, actx->sample_rate) + in_nb,
                                                44100, actx->sample_rate, AV_ROUND_NEAR_INF);
                    uint8_t *out_data = NULL;
                    int out_linesize = 0;
                    if (av_samples_alloc(&out_data, &out_linesize, 1, out_nb, AV_SAMPLE_FMT_S16, 0) < 0) {
                        av_frame_free(&af);
                        continue;
                    }

                    int converted = swr_convert(swr, &out_data, out_nb,
                                                (const uint8_t**)af->data, in_nb);
                    if (converted > 0) {
                        size_t nsamp = (size_t)converted;
                        if (!abuf_reserve(&audio, audio.len + nsamp)) {
                            av_freep(&out_data);
                            av_frame_free(&af);
                            eof = 1;
                            break;
                        }
                        memcpy(audio.data + audio.len, out_data, nsamp * sizeof(int16_t));
                        audio.len += nsamp;
                    }

                    av_freep(&out_data);
                    av_frame_free(&af);
                }
            } else {
                av_packet_unref(pkt);
            }
        }
    }

    avcodec_send_packet(vctx, NULL);
    while (1) {
        int ret = avcodec_receive_frame(vctx, vf);
        if (ret == AVERROR_EOF || ret == AVERROR(EAGAIN)) break;
        if (ret < 0) break;
        
        // frame rate resampling for remaining frames
        frame_accumulator += 1.0;
        if (frame_accumulator < frame_skip_ratio) {
            continue; // skip this frame
        }
        frame_accumulator -= frame_skip_ratio;
        
        int sh = sws_scale(sws, (const uint8_t* const*)vf->data, vf->linesize,
                           0, vctx->height, scaled->data, scaled->linesize);
        if (sh > 0) {
            // convert frame to output format
            if (opts.color_mode != 0) {
                zig_rgb_to_ascii_color(scaled->data[0], opts.out_w, final_out_h, 
                                       scaled->linesize[0], (const uint8_t*)final_ramp, 
                                       ramp_len, output_buf);
            } else {
                gray_to_ascii(scaled->data[0], opts.out_w, final_out_h, 
                             scaled->linesize[0], final_ramp, ramp_len, output_buf);
            }
            
            struct RLEFrame rle_frame;
            rle_frame.data = NULL;
            rle_frame.size = 0;
            
            if (opts.v5_mode != 0) {
                int is_keyframe = (frame_count == 0) || 
                                  ((frame_count % (uint64_t)opts.keyframe_interval) == 0);
                uint8_t frame_type = is_keyframe ? AVASCII_FRAME_TYPE_I : AVASCII_FRAME_TYPE_P;
                
                uint8_t *v4_data = (uint8_t*)malloc(output_buf_size * 4);
                if (v4_data == NULL) break;
                
                uint32_t v4_size = 0;
                int enc_ok;
                if (is_keyframe) {
                    enc_ok = zig_encode_iframe_v4(output_buf, pixel_count, opts.color_mode, 
                                                  v4_data, &v4_size);
                } else {
                    enc_ok = zig_encode_pframe_v4(prev_frame, output_buf, pixel_count, 
                                                  opts.color_mode, v4_data, &v4_size);
                }
                
                if (enc_ok == 0 || v4_size == 0) {
                    free(v4_data);
                    break;
                }
                
                size_t zstd_size = ZSTD_compressCCtx(zstd_ctx, zstd_buf, zstd_buf_size,
                                                     v4_data, v4_size, opts.zstd_level);
                free(v4_data);
                
                if (ZSTD_isError(zstd_size)) break;
                
                uint32_t out_size = (uint32_t)zstd_size;
                if (fwrite(&frame_type, 1, 1, out) != 1 ||
                    write_u32_le(out, out_size) == 0 ||
                    fwrite(zstd_buf, 1, zstd_size, out) != zstd_size) {
                    break;
                }
                
                memcpy(prev_frame, output_buf, output_buf_size);
            } else if (opts.v4_mode != 0) {
                int is_keyframe = (frame_count == 0) || 
                                  ((frame_count % (uint64_t)opts.keyframe_interval) == 0);
                uint8_t frame_type = is_keyframe ? AVASCII_FRAME_TYPE_I : AVASCII_FRAME_TYPE_P;
                
                uint8_t *compressed = (uint8_t*)malloc(output_buf_size * 4);
                if (compressed == NULL) break;
                
                uint32_t actual_size = 0;
                int enc_ok;
                if (is_keyframe) {
                    enc_ok = zig_encode_iframe_v4(output_buf, pixel_count, opts.color_mode, 
                                                  compressed, &actual_size);
                } else {
                    enc_ok = zig_encode_pframe_v4(prev_frame, output_buf, pixel_count, 
                                                  opts.color_mode, compressed, &actual_size);
                }
                
                if (enc_ok == 0 || actual_size == 0) {
                    free(compressed);
                    break;
                }
                
                rle_frame.data = compressed;
                rle_frame.size = actual_size;
                
                if (fwrite(&frame_type, 1, 1, out) != 1 ||
                    write_u32_le(out, rle_frame.size) == 0 ||
                    fwrite(rle_frame.data, 1, rle_frame.size, out) != rle_frame.size) {
                    rle_free_frame(&rle_frame);
                    break;
                }
                
                memcpy(prev_frame, output_buf, output_buf_size);
            } else if (opts.delta_mode != 0) {
                int is_keyframe = (frame_count == 0) || 
                                  ((frame_count % (uint64_t)opts.keyframe_interval) == 0);
                uint8_t frame_type = is_keyframe ? AVASCII_FRAME_TYPE_I : AVASCII_FRAME_TYPE_P;
                
                if (is_keyframe) {
                    uint8_t *compressed = (uint8_t*)malloc(output_buf_size * 2);
                    if (compressed == NULL) break;
                    
                    uint32_t actual_size = 0;
                    int enc_ok;
                    if (opts.color_mode != 0) {
                        enc_ok = zig_rle_encode_color(output_buf, pixel_count, compressed, &actual_size);
                    } else {
                        enc_ok = zig_rle_encode(output_buf, pixel_count, compressed, &actual_size);
                    }
                    
                    if (enc_ok == 0 || actual_size == 0) {
                        free(compressed);
                        break;
                    }
                    
                    rle_frame.data = compressed;
                    rle_frame.size = actual_size;
                } else {
                    uint32_t delta_size = 0;
                    int enc_ok = zig_delta_encode(prev_frame, output_buf, pixel_count, 
                                                  bytes_per_pixel, delta_buf, &delta_size);
                    if (enc_ok == 0 || delta_size == 0) break;
                    
                    uint8_t *delta_copy = (uint8_t*)malloc(delta_size);
                    if (delta_copy == NULL) break;
                    memcpy(delta_copy, delta_buf, delta_size);
                    
                    rle_frame.data = delta_copy;
                    rle_frame.size = delta_size;
                }
                
                if (fwrite(&frame_type, 1, 1, out) != 1 ||
                    write_u32_le(out, rle_frame.size) == 0 ||
                    fwrite(rle_frame.data, 1, rle_frame.size, out) != rle_frame.size) {
                    rle_free_frame(&rle_frame);
                    break;
                }
                
                memcpy(prev_frame, output_buf, output_buf_size);
            } else {
                if (opts.color_mode != 0) {
                    uint8_t *compressed = (uint8_t*)malloc(pixel_count * 8);
                    if (compressed == NULL) break;
                    
                    uint32_t actual_size = 0;
                    int enc_ok = zig_rle_encode_color(output_buf, pixel_count, compressed, &actual_size);
                    if (enc_ok == 0 || actual_size == 0) {
                        free(compressed);
                        break;
                    }
                    
                    rle_frame.data = compressed;
                    rle_frame.size = actual_size;
                } else {
                    if (rle_encode_frame(output_buf, pixel_count, &rle_frame) == 0) break;
                }
                
                if (write_u32_le(out, rle_frame.size) == 0 ||
                    fwrite(rle_frame.data, 1, rle_frame.size, out) != rle_frame.size) {
                    rle_free_frame(&rle_frame);
                    break;
                }
            }
            
            rle_free_frame(&rle_frame);
            frame_count++;
        }
    }

    if (have_audio != 0) {
        avcodec_send_packet(actx, NULL);
        while (1) {
            AVFrame *af = av_frame_alloc();
            if (af == NULL) break;
            int ret = avcodec_receive_frame(actx, af);
            if (ret == AVERROR_EOF || ret == AVERROR(EAGAIN)) { av_frame_free(&af); break; }
            if (ret < 0) { av_frame_free(&af); break; }

            int in_nb = af->nb_samples;
            if (in_nb > 0) {
                int out_nb = av_rescale_rnd(swr_get_delay(swr, actx->sample_rate) + in_nb,
                                            44100, actx->sample_rate, AV_ROUND_NEAR_INF);
                uint8_t *out_data = NULL;
                int out_linesize = 0;
                if (av_samples_alloc(&out_data, &out_linesize, 1, out_nb, AV_SAMPLE_FMT_S16, 0) >= 0) {
                    int converted = swr_convert(swr, &out_data, out_nb,
                                                (const uint8_t**)af->data, in_nb);
                    if (converted > 0) {
                        size_t nsamp = (size_t)converted;
                        if (!abuf_reserve(&audio, audio.len + nsamp)) {
                            av_freep(&out_data);
                            av_frame_free(&af);
                            break;
                        }
                        memcpy(audio.data + audio.len, out_data, nsamp * sizeof(int16_t));
                        audio.len += nsamp;
                    }
                    av_freep(&out_data);
                }
            }
            av_frame_free(&af);
        }
    }

    long current_pos = ftell(out);
    uint64_t audio_offset = (current_pos >= 0) ? (uint64_t)current_pos : 64ull;

    if (fseeko(out, (off_t)audio_offset, SEEK_SET) != 0) {
        fprintf(stderr, "error: seek audio_offset\n");
    } else {
        if (audio.len > 0) {
            size_t nbytes = audio.len * sizeof(int16_t);
            if (fwrite(audio.data, 1, nbytes, out) != nbytes) {
                fprintf(stderr, "warning: failed writing audio\n");
            }
        }
    }

    if (fseeko(out, 0, SEEK_SET) != 0) {
        fprintf(stderr, "error: seek header\n");
    } else {
        struct AvasciiHeader H;
        memset(&H, 0, sizeof(H));
        memcpy(H.magic, "AVASCII", 7);
        
        // set version and flags
        if (opts.v5_mode != 0) {
            H.version = AVASCII_VERSION_COMPRESSED;
            H.flags[0] = opts.color_mode != 0 ? AVASCII_COLOR_MODE_TRUECOLOR : AVASCII_COLOR_MODE_GRAYSCALE;
            H.flags[1] = (uint8_t)clamp_int(opts.keyframe_interval, 1, 255);
            H.flags[2] = (uint8_t)clamp_int(opts.zstd_level, 1, 22);
        } else if (opts.v4_mode != 0) {
            H.version = AVASCII_VERSION_OPTIMIZED;
            H.flags[0] = opts.color_mode != 0 ? AVASCII_COLOR_MODE_TRUECOLOR : AVASCII_COLOR_MODE_GRAYSCALE;
            H.flags[1] = (uint8_t)clamp_int(opts.keyframe_interval, 1, 255);
        } else if (opts.delta_mode != 0) {
            H.version = AVASCII_VERSION_DELTA;
            H.flags[0] = opts.color_mode != 0 ? AVASCII_COLOR_MODE_TRUECOLOR : AVASCII_COLOR_MODE_GRAYSCALE;
            H.flags[1] = (uint8_t)clamp_int(opts.keyframe_interval, 1, 255);
        } else if (opts.color_mode != 0) {
            H.version = AVASCII_VERSION_COLOR;
            H.flags[0] = AVASCII_COLOR_MODE_TRUECOLOR;
        } else {
            H.version = AVASCII_VERSION_GRAYSCALE;
        }
        
        H.width = (uint16_t)clamp_int(opts.out_w, 1, 65535);
        H.height = (uint16_t)clamp_int(final_out_h, 1, 65535);
        H.fps_num = (uint16_t)clamp_int(fps_num, 1, 1000);
        H.fps_den = (uint16_t)clamp_int(fps_den, 1, 1000);
        if (frame_count > UINT32_MAX) {
            fprintf(stderr, "warning: video too long (%llu frames), capping at %u frames\n", 
                    (unsigned long long)frame_count, UINT32_MAX);
            H.frame_count = UINT32_MAX;
        } else {
            H.frame_count = (uint32_t)frame_count;
        }

        if (audio.len > 0) {
            H.sample_rate = 44100u;
            H.channels = 1u;
            H.bits_per_sample = 16u;
            H.audio_samples = (uint64_t)audio.len;
        } else {
            H.sample_rate = 0u;
            H.channels = 0u;
            H.bits_per_sample = 0u;
            H.audio_samples = 0u;
        }

        H.video_offset = (uint64_t)sizeof(struct AvasciiHeader);
        H.audio_offset = (audio.len > 0) ? audio_offset : 0ull;

        if (!write_header_le(out, &H)) {
            fprintf(stderr, "error: write header\n");
        }
    }

    fclose(out);
    free(output_buf);
    if (prev_frame != NULL) free(prev_frame);
    if (delta_buf != NULL) free(delta_buf);
    if (zstd_ctx != NULL) ZSTD_freeCCtx(zstd_ctx);
    if (zstd_buf != NULL) free(zstd_buf);
    abuf_free(&audio);
    av_frame_free(&scaled);
    av_frame_free(&vf);
    sws_freeContext(sws);
    if (swr != NULL) swr_free(&swr);
    if (actx != NULL) avcodec_free_context(&actx);
    avcodec_free_context(&vctx);
    avformat_close_input(&fmt);

    const char *mode_str = "";
    if (opts.v5_mode != 0 && opts.color_mode != 0) {
        mode_str = " (v5 zstd + true color)";
    } else if (opts.v5_mode != 0) {
        mode_str = " (v5 zstd)";
    } else if (opts.v4_mode != 0 && opts.color_mode != 0) {
        mode_str = " (v4 optimized + true color)";
    } else if (opts.v4_mode != 0) {
        mode_str = " (v4 optimized)";
    } else if (opts.delta_mode != 0 && opts.color_mode != 0) {
        mode_str = " (v3 delta + true color)";
    } else if (opts.delta_mode != 0) {
        mode_str = " (v3 delta)";
    } else if (opts.color_mode != 0) {
        mode_str = " (true color)";
    }
    
    fprintf(stderr, "ok: wrote avascii with %llu frames%s%s\n",
            (unsigned long long)frame_count,
            (have_audio != 0 && (audio.len > 0)) ? " + audio" : "",
            mode_str);
    return 0;
}

