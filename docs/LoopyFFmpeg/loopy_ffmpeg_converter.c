#include "LoopyFFmpeg.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libavutil/time.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_error(char *buf, size_t buf_size, const char *msg, int averr) {
    if (!buf || buf_size == 0) return;
    if (averr != 0) {
        char err_str[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(averr, err_str, sizeof(err_str));
        snprintf(buf, buf_size, "%s (%s)", msg, err_str);
    } else {
        snprintf(buf, buf_size, "%s", msg);
    }
}

static int is_cancelled(const volatile int *cancel_flag) {
    return cancel_flag && (*cancel_flag != 0);
}

static int is_ios_native_video_codec(enum AVCodecID id) {
    return id == AV_CODEC_ID_H264 || id == AV_CODEC_ID_HEVC;
}

static int is_ios_native_audio_codec(enum AVCodecID id) {
    // Only remux AAC directly into MP4. AVI/MKV MP3 tracks often have irregular chunk
    // boundaries or fail in iOS AVPlayer when muxed inside MP4; transcoding to AAC is
    // very fast and guarantees 100% compatibility with AVPlayer and AVAssetReader.
    return id == AV_CODEC_ID_AAC;
}

static int is_text_subtitle_codec(enum AVCodecID id) {
    switch (id) {
        case AV_CODEC_ID_SUBRIP:
        case AV_CODEC_ID_SRT:
        case AV_CODEC_ID_ASS:
        case AV_CODEC_ID_SSA:
        case AV_CODEC_ID_WEBVTT:
        case AV_CODEC_ID_MOV_TEXT:
        case AV_CODEC_ID_TEXT:
            return 1;
        default:
            return 0;
    }
}

const char *loopy_ffmpeg_version(void) {
    return av_version_info();
}

int loopy_ffmpeg_probe(
    const char *input_path,
    LoopyFFmpegProbeInfo *out_info,
    char *error_buf,
    size_t error_buf_size
) {
    if (!input_path || !out_info) return LOOPY_FFMPEG_ERR_OPEN_INPUT;
    memset(out_info, 0, sizeof(*out_info));

    AVFormatContext *in_ctx = NULL;
    int ret = avformat_open_input(&in_ctx, input_path, NULL, NULL);
    if (ret < 0) {
        set_error(error_buf, error_buf_size, "Failed to open input", ret);
        return LOOPY_FFMPEG_ERR_OPEN_INPUT;
    }

    ret = avformat_find_stream_info(in_ctx, NULL);
    if (ret < 0) {
        set_error(error_buf, error_buf_size, "Failed to read stream info", ret);
        avformat_close_input(&in_ctx);
        return LOOPY_FFMPEG_ERR_STREAM_INFO;
    }

    if (in_ctx->duration > 0 && in_ctx->duration != AV_NOPTS_VALUE) {
        out_info->duration_seconds = (double)in_ctx->duration / (double)AV_TIME_BASE;
    }

    int v_idx = av_find_best_stream(in_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (v_idx >= 0) {
        AVStream *vs = in_ctx->streams[v_idx];
        // Skip attached pictures (album art)
        if (!(vs->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            out_info->has_video = 1;
            out_info->video_needs_transcode = is_ios_native_video_codec(vs->codecpar->codec_id) ? 0 : 1;
        }
    }

    int a_idx = av_find_best_stream(in_ctx, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (a_idx >= 0) {
        AVStream *as = in_ctx->streams[a_idx];
        out_info->has_audio = 1;
        out_info->audio_needs_transcode = is_ios_native_audio_codec(as->codecpar->codec_id) ? 0 : 1;
    }

    for (unsigned int i = 0; i < in_ctx->nb_streams; i++) {
        AVStream *st = in_ctx->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE &&
            is_text_subtitle_codec(st->codecpar->codec_id)) {
            out_info->text_subtitle_count++;
        }
    }

    avformat_close_input(&in_ctx);
    return LOOPY_FFMPEG_OK;
}

// MARK: - Subtitle Extraction Helper

typedef struct {
    int in_stream_index;
    AVCodecContext *dec_ctx;
    FILE *fp;
    char path[2048];
    char lang[32];
    int cue_index;
} SubtitleExtractor;

static void format_srt_timestamp(int64_t ms, char *out, size_t out_size) {
    if (ms < 0) ms = 0;
    int64_t hours = ms / 3600000;
    int64_t mins = (ms % 3600000) / 60000;
    int64_t secs = (ms % 60000) / 1000;
    int64_t millis = ms % 1000;
    snprintf(out, out_size, "%02lld:%02lld:%02lld,%03lld",
             (long long)hours, (long long)mins, (long long)secs, (long long)millis);
}

/// Extracts clean text from an ASS/SSA dialogue line or plain text, stripping `{...}` override tags
/// and converting `\N` / `\n` to actual newlines.
static void write_cleaned_subtitle_text(FILE *fp, const char *raw, int is_ass) {
    if (!fp || !raw) return;
    const char *p = raw;
    if (is_ass) {
        // FFmpeg ASS rect text format: "ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text" (8 commas)
        int commas = 0;
        const char *scan = raw;
        while (*scan && commas < 8) {
            if (*scan == ',') commas++;
            scan++;
        }
        if (commas == 8) {
            p = scan;
        }
    }

    int in_brace = 0;
    while (*p) {
        if (*p == '{') {
            in_brace = 1;
            p++;
            continue;
        }
        if (in_brace) {
            if (*p == '}') in_brace = 0;
            p++;
            continue;
        }
        if (*p == '\\' && (p[1] == 'N' || p[1] == 'n')) {
            fputc('\n', fp);
            p += 2;
            continue;
        }
        if (*p == '\\' && p[1] == 'h') {
            fputc(' ', fp);
            p += 2;
            continue;
        }
        if (*p == '\r') {
            p++;
            continue;
        }
        fputc(*p, fp);
        p++;
    }
}

static void process_subtitle_packet(SubtitleExtractor *sub, AVStream *in_stream, AVPacket *pkt) {
    if (!sub || !sub->dec_ctx || !sub->fp) return;
    AVSubtitle subtitle;
    memset(&subtitle, 0, sizeof(subtitle));
    int got_sub = 0;
    int ret = avcodec_decode_subtitle2(sub->dec_ctx, &subtitle, &got_sub, pkt);
    if (ret < 0 || !got_sub) {
        avsubtitle_free(&subtitle);
        return;
    }

    int64_t pts_ms = 0;
    if (pkt->pts != AV_NOPTS_VALUE) {
        pts_ms = av_rescale_q(pkt->pts, in_stream->time_base, (AVRational){1, 1000});
    } else if (subtitle.pts != AV_NOPTS_VALUE) {
        pts_ms = subtitle.pts / 1000;
    }

    int64_t start_ms = pts_ms + (int64_t)subtitle.start_display_time;
    int64_t duration_ms = 0;
    if (subtitle.end_display_time > subtitle.start_display_time) {
        duration_ms = (int64_t)(subtitle.end_display_time - subtitle.start_display_time);
    } else if (pkt->duration > 0) {
        duration_ms = av_rescale_q(pkt->duration, in_stream->time_base, (AVRational){1, 1000});
    }
    if (duration_ms <= 0) duration_ms = 2000;
    int64_t end_ms = start_ms + duration_ms;

    int wrote_any_rect = 0;
    for (unsigned int i = 0; i < subtitle.num_rects; i++) {
        AVSubtitleRect *rect = subtitle.rects[i];
        if (!rect) continue;
        const char *text = NULL;
        int is_ass = 0;
        if (rect->type == SUBTITLE_ASS && rect->ass && rect->ass[0] != '\0') {
            text = rect->ass;
            is_ass = 1;
        } else if (rect->type == SUBTITLE_TEXT && rect->text && rect->text[0] != '\0') {
            text = rect->text;
            is_ass = 0;
        }
        if (!text) continue;

        if (!wrote_any_rect) {
            sub->cue_index++;
            char start_str[32], end_str[32];
            format_srt_timestamp(start_ms, start_str, sizeof(start_str));
            format_srt_timestamp(end_ms, end_str, sizeof(end_str));
            fprintf(sub->fp, "%d\n%s --> %s\n", sub->cue_index, start_str, end_str);
            wrote_any_rect = 1;
        } else {
            fputc('\n', sub->fp);
        }
        write_cleaned_subtitle_text(sub->fp, text, is_ass);
    }

    if (wrote_any_rect) {
        fprintf(sub->fp, "\n\n");
    }

    avsubtitle_free(&subtitle);
}

// MARK: - Monotonic Timestamp Guard

typedef struct {
    int64_t last_dts;
    int has_last_dts;
} TimestampGuard;

static void normalize_packet_timestamps(AVPacket *pkt, TimestampGuard *guard, int preserve_bframe_pts) {
    if (preserve_bframe_pts) {
        if (pkt->dts == AV_NOPTS_VALUE) {
            if (guard->has_last_dts) {
                pkt->dts = guard->last_dts + 1;
            } else if (pkt->pts != AV_NOPTS_VALUE) {
                pkt->dts = pkt->pts;
            } else {
                pkt->dts = 0;
            }
        }
        int64_t cto = 0;
        if (pkt->pts != AV_NOPTS_VALUE) {
            cto = pkt->pts - pkt->dts;
            if (cto < 0) cto = 0;
        }
        if (guard->has_last_dts && pkt->dts <= guard->last_dts) {
            pkt->dts = guard->last_dts + 1;
            if (pkt->pts != AV_NOPTS_VALUE) {
                pkt->pts = pkt->dts + cto;
            }
        }
        if (pkt->pts == AV_NOPTS_VALUE) {
            pkt->pts = pkt->dts;
        } else if (pkt->pts < pkt->dts) {
            pkt->pts = pkt->dts;
        }
        guard->last_dts = pkt->dts;
        guard->has_last_dts = 1;
        return;
    }

    if (pkt->dts == AV_NOPTS_VALUE && pkt->pts != AV_NOPTS_VALUE) {
        pkt->dts = pkt->pts;
    } else if (pkt->pts == AV_NOPTS_VALUE && pkt->dts != AV_NOPTS_VALUE) {
        pkt->pts = pkt->dts;
    } else if (pkt->pts == AV_NOPTS_VALUE && pkt->dts == AV_NOPTS_VALUE) {
        pkt->dts = guard->has_last_dts ? (guard->last_dts + 1) : 0;
        pkt->pts = pkt->dts;
    }

    if (guard->has_last_dts && pkt->dts <= guard->last_dts) {
        int64_t shift = (guard->last_dts + 1) - pkt->dts;
        pkt->dts += shift;
        if (pkt->pts < pkt->dts) {
            pkt->pts = pkt->dts;
        }
    }
    if (pkt->pts < pkt->dts) {
        pkt->pts = pkt->dts;
    }
    guard->last_dts = pkt->dts;
    guard->has_last_dts = 1;
}

// MARK: - Video & Audio Transcode Helpers

static int flush_encoder_packets(
    AVCodecContext *enc_ctx,
    AVFormatContext *out_ctx,
    AVStream *out_stream,
    AVPacket *enc_pkt,
    TimestampGuard *guard
) {
    int ret = 0;
    while (1) {
        ret = avcodec_receive_packet(enc_ctx, enc_pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
            return 0;
        }
        if (ret < 0) return ret;

        enc_pkt->stream_index = out_stream->index;
        av_packet_rescale_ts(enc_pkt, enc_ctx->time_base, out_stream->time_base);
        normalize_packet_timestamps(enc_pkt, guard, 0);
        ret = av_interleaved_write_frame(out_ctx, enc_pkt);
        av_packet_unref(enc_pkt);
        if (ret < 0) return ret;
    }
}

static int encode_audio_fifo(
    AVAudioFifo *fifo,
    AVCodecContext *enc_ctx,
    AVFormatContext *out_ctx,
    AVStream *out_stream,
    AVFrame *enc_frame,
    AVPacket *enc_pkt,
    int64_t *next_audio_pts,
    TimestampGuard *guard,
    int flush_remainder
) {
    int frame_size = enc_ctx->frame_size > 0 ? enc_ctx->frame_size : 1024;
    while (av_audio_fifo_size(fifo) >= frame_size || (flush_remainder && av_audio_fifo_size(fifo) > 0)) {
        int samples_to_read = av_audio_fifo_size(fifo);
        if (samples_to_read > frame_size) samples_to_read = frame_size;

        enc_frame->nb_samples = samples_to_read;
        enc_frame->format = enc_ctx->sample_fmt;
        enc_frame->sample_rate = enc_ctx->sample_rate;
        av_channel_layout_copy(&enc_frame->ch_layout, &enc_ctx->ch_layout);

        int ret = av_frame_get_buffer(enc_frame, 0);
        if (ret < 0) return ret;

        if (av_audio_fifo_read(fifo, (void **)enc_frame->data, samples_to_read) < samples_to_read) {
            av_frame_unref(enc_frame);
            return AVERROR_EXTERNAL;
        }

        enc_frame->pts = *next_audio_pts;
        *next_audio_pts += samples_to_read;

        ret = avcodec_send_frame(enc_ctx, enc_frame);
        av_frame_unref(enc_frame);
        if (ret < 0) return ret;

        ret = flush_encoder_packets(enc_ctx, out_ctx, out_stream, enc_pkt, guard);
        if (ret < 0) return ret;
    }
    return 0;
}

// MARK: - Main Conversion Entry Point

int loopy_ffmpeg_convert(
    const char *input_path,
    const char *output_path,
    const char *subtitle_base_path,
    const volatile int *cancel_flag,
    LoopyFFmpegProgressCallback progress_cb,
    LoopyFFmpegSubtitleCallback subtitle_cb,
    void *user_data,
    char *error_buf,
    size_t error_buf_size
) {
    av_log_set_level(AV_LOG_ERROR);

    int status = LOOPY_FFMPEG_OK;
    int ret = 0;

    AVFormatContext *in_ctx = NULL;
    AVFormatContext *out_ctx = NULL;

    int in_video_idx = -1;
    int in_audio_idx = -1;
    AVStream *out_video_stream = NULL;
    AVStream *out_audio_stream = NULL;

    int transcode_video = 0;
    int transcode_audio = 0;

    AVCodecContext *v_dec_ctx = NULL;
    AVCodecContext *v_enc_ctx = NULL;
    struct SwsContext *sws_ctx = NULL;
    AVFrame *v_dec_frame = NULL;
    AVFrame *v_enc_frame = NULL;
    int64_t next_video_pts = 0;
    int64_t video_frame_duration = 3000;
    int has_video_pts = 0;

    AVCodecContext *a_dec_ctx = NULL;
    AVCodecContext *a_enc_ctx = NULL;
    SwrContext *swr_ctx = NULL;
    AVAudioFifo *audio_fifo = NULL;
    AVFrame *a_dec_frame = NULL;
    AVFrame *a_enc_frame = NULL;
    int64_t next_audio_pts = 0;
    int has_audio_pts = 0;
    int64_t media_start_us = 0;

    AVPacket *in_pkt = NULL;
    AVPacket *enc_pkt = NULL;

    TimestampGuard video_ts_guard = {0, 0};
    TimestampGuard audio_ts_guard = {0, 0};

    SubtitleExtractor *sub_extractors = NULL;
    int sub_count = 0;

    if (!input_path || !output_path) {
        set_error(error_buf, error_buf_size, "Invalid input or output path", 0);
        return LOOPY_FFMPEG_ERR_OPEN_INPUT;
    }

    ret = avformat_open_input(&in_ctx, input_path, NULL, NULL);
    if (ret < 0) {
        set_error(error_buf, error_buf_size, "Failed to open input file", ret);
        status = LOOPY_FFMPEG_ERR_OPEN_INPUT;
        goto cleanup;
    }

    ret = avformat_find_stream_info(in_ctx, NULL);
    if (ret < 0) {
        set_error(error_buf, error_buf_size, "Failed to find stream info", ret);
        status = LOOPY_FFMPEG_ERR_STREAM_INFO;
        goto cleanup;
    }

    int best_v = av_find_best_stream(in_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (best_v >= 0 && !(in_ctx->streams[best_v]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
        in_video_idx = best_v;
    }
    int best_a = av_find_best_stream(in_ctx, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (best_a >= 0) {
        in_audio_idx = best_a;
    }

    if (in_video_idx < 0 && in_audio_idx < 0) {
        set_error(error_buf, error_buf_size, "No playable video or audio streams found", 0);
        status = LOOPY_FFMPEG_ERR_NO_STREAMS;
        goto cleanup;
    }

    // Compute a common start time (in AV_TIME_BASE) so video and audio stay aligned at t=0.
    int64_t min_start_us = AV_NOPTS_VALUE;
    if (in_ctx->start_time != AV_NOPTS_VALUE) {
        min_start_us = in_ctx->start_time;
    }
    if (in_video_idx >= 0 && in_ctx->streams[in_video_idx]->start_time != AV_NOPTS_VALUE) {
        int64_t v_us = av_rescale_q(in_ctx->streams[in_video_idx]->start_time, in_ctx->streams[in_video_idx]->time_base, AV_TIME_BASE_Q);
        if (min_start_us == AV_NOPTS_VALUE || v_us < min_start_us) min_start_us = v_us;
    }
    if (in_audio_idx >= 0 && in_ctx->streams[in_audio_idx]->start_time != AV_NOPTS_VALUE) {
        int64_t a_us = av_rescale_q(in_ctx->streams[in_audio_idx]->start_time, in_ctx->streams[in_audio_idx]->time_base, AV_TIME_BASE_Q);
        if (min_start_us == AV_NOPTS_VALUE || a_us < min_start_us) min_start_us = a_us;
    }
    media_start_us = (min_start_us != AV_NOPTS_VALUE) ? min_start_us : 0;

    ret = avformat_alloc_output_context2(&out_ctx, NULL, "mp4", output_path);
    if (ret < 0 || !out_ctx) {
        set_error(error_buf, error_buf_size, "Failed to allocate MP4 output context", ret);
        status = LOOPY_FFMPEG_ERR_OPEN_OUTPUT;
        goto cleanup;
    }

    // 1. Setup Video Stream
    if (in_video_idx >= 0) {
        AVStream *in_v = in_ctx->streams[in_video_idx];
        out_video_stream = avformat_new_stream(out_ctx, NULL);
        if (!out_video_stream) {
            set_error(error_buf, error_buf_size, "Failed to create output video stream", 0);
            status = LOOPY_FFMPEG_ERR_OPEN_OUTPUT;
            goto cleanup;
        }

        if (is_ios_native_video_codec(in_v->codecpar->codec_id)) {
            transcode_video = 0;
            ret = avcodec_parameters_copy(out_video_stream->codecpar, in_v->codecpar);
            if (ret < 0) {
                set_error(error_buf, error_buf_size, "Failed to copy video codec params", ret);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }
            if (in_v->codecpar->codec_id == AV_CODEC_ID_HEVC) {
                out_video_stream->codecpar->codec_tag = MKTAG('h', 'v', 'c', '1');
            } else {
                out_video_stream->codecpar->codec_tag = 0;
            }
            out_video_stream->time_base = in_v->time_base;
        } else {
            transcode_video = 1;
            const AVCodec *v_dec = avcodec_find_decoder(in_v->codecpar->codec_id);
            if (!v_dec) {
                set_error(error_buf, error_buf_size, "Unsupported video codec", 0);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }
            v_dec_ctx = avcodec_alloc_context3(v_dec);
            if (!v_dec_ctx || avcodec_parameters_to_context(v_dec_ctx, in_v->codecpar) < 0) {
                set_error(error_buf, error_buf_size, "Failed to configure video decoder", 0);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }
            v_dec_ctx->pkt_timebase = in_v->time_base;
            v_dec_ctx->thread_count = 0;
            ret = avcodec_open2(v_dec_ctx, v_dec, NULL);
            if (ret < 0) {
                set_error(error_buf, error_buf_size, "Failed to open video decoder", ret);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }

            const AVCodec *v_enc = avcodec_find_encoder_by_name("h264_videotoolbox");
            if (!v_enc) {
                v_enc = avcodec_find_encoder(AV_CODEC_ID_H264);
            }
            if (!v_enc) {
                set_error(error_buf, error_buf_size, "H.264 encoder unavailable", 0);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }

            v_enc_ctx = avcodec_alloc_context3(v_enc);
            if (!v_enc_ctx) {
                set_error(error_buf, error_buf_size, "Failed to allocate video encoder", 0);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }

            int width = v_dec_ctx->width > 0 ? v_dec_ctx->width : 1280;
            int height = v_dec_ctx->height > 0 ? v_dec_ctx->height : 720;
            // Ensure even dimensions for YUV420P/NV12 H.264
            width = (width / 2) * 2;
            height = (height / 2) * 2;
            if (width < 2) width = 2;
            if (height < 2) height = 2;

            v_enc_ctx->width = width;
            v_enc_ctx->height = height;
            v_enc_ctx->pix_fmt = AV_PIX_FMT_NV12;

            AVRational fps = av_guess_frame_rate(in_ctx, in_v, NULL);
            if (fps.num <= 0 || fps.den <= 0 || av_q2d(fps) > 120.0) {
                fps = (AVRational){30, 1};
            }
            v_enc_ctx->framerate = fps;
            v_enc_ctx->time_base = (AVRational){1, 90000};
            v_enc_ctx->gop_size = (int)(av_q2d(fps) * 2.0);
            if (v_enc_ctx->gop_size < 15) v_enc_ctx->gop_size = 30;
            v_enc_ctx->max_b_frames = 0; // Keep seeking ultra-fast & timestamp-clean on iOS

            int64_t pixels = (int64_t)width * (int64_t)height;
            int64_t fallback_bitrate = (pixels >= 1920 * 1080) ? 5000000 : ((pixels >= 1280 * 720) ? 3000000 : 1800000);
            int64_t source_v_bitrate = in_v->codecpar->bit_rate;
            if (source_v_bitrate <= 0 && in_ctx->bit_rate > 0) {
                int64_t a_br = (in_audio_idx >= 0 && in_ctx->streams[in_audio_idx]->codecpar->bit_rate > 0)
                    ? in_ctx->streams[in_audio_idx]->codecpar->bit_rate
                    : 192000;
                if (in_ctx->bit_rate > a_br) {
                    source_v_bitrate = in_ctx->bit_rate - a_br;
                }
            }
            if (source_v_bitrate > 0) {
                // Keep output size close to original (~1.1x to preserve quality across re-encode),
                // clamped between 800 kbps and the resolution cap.
                int64_t target = (int64_t)((double)source_v_bitrate * 1.1);
                if (target < 800000) target = 800000;
                if (target > fallback_bitrate) target = fallback_bitrate;
                v_enc_ctx->bit_rate = target;
            } else {
                v_enc_ctx->bit_rate = fallback_bitrate;
            }

            if (out_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
                v_enc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            }

            av_opt_set(v_enc_ctx->priv_data, "allow_sw", "1", 0);
            av_opt_set(v_enc_ctx->priv_data, "realtime", "0", 0);
            av_opt_set(v_enc_ctx->priv_data, "profile", "high", 0);
            av_opt_set(v_enc_ctx->priv_data, "allow_frame_reordering", "0", 0);

            video_frame_duration = av_rescale_q(1, av_inv_q(v_enc_ctx->framerate), v_enc_ctx->time_base);
            if (video_frame_duration <= 0) video_frame_duration = 3000;

            ret = avcodec_open2(v_enc_ctx, v_enc, NULL);
            if (ret < 0) {
                // Retry with YUV420P if NV12 fails on simulator
                v_enc_ctx->pix_fmt = AV_PIX_FMT_YUV420P;
                ret = avcodec_open2(v_enc_ctx, v_enc, NULL);
            }
            if (ret < 0) {
                set_error(error_buf, error_buf_size, "Failed to open video encoder", ret);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }

            ret = avcodec_parameters_from_context(out_video_stream->codecpar, v_enc_ctx);
            if (ret < 0) {
                set_error(error_buf, error_buf_size, "Failed to copy video encoder params", ret);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }
            out_video_stream->time_base = v_enc_ctx->time_base;

            v_dec_frame = av_frame_alloc();
            v_enc_frame = av_frame_alloc();
            if (!v_dec_frame || !v_enc_frame) {
                set_error(error_buf, error_buf_size, "Failed to allocate video frames", 0);
                status = LOOPY_FFMPEG_ERR_TRANSCODE;
                goto cleanup;
            }
            v_enc_frame->format = v_enc_ctx->pix_fmt;
            v_enc_frame->width = v_enc_ctx->width;
            v_enc_frame->height = v_enc_ctx->height;
            if (av_frame_get_buffer(v_enc_frame, 32) < 0) {
                set_error(error_buf, error_buf_size, "Failed to allocate video frame buffer", 0);
                status = LOOPY_FFMPEG_ERR_TRANSCODE;
                goto cleanup;
            }
        }
    }

    // 2. Setup Audio Stream
    if (in_audio_idx >= 0) {
        AVStream *in_a = in_ctx->streams[in_audio_idx];
        out_audio_stream = avformat_new_stream(out_ctx, NULL);
        if (!out_audio_stream) {
            set_error(error_buf, error_buf_size, "Failed to create output audio stream", 0);
            status = LOOPY_FFMPEG_ERR_OPEN_OUTPUT;
            goto cleanup;
        }

        if (is_ios_native_audio_codec(in_a->codecpar->codec_id)) {
            transcode_audio = 0;
            ret = avcodec_parameters_copy(out_audio_stream->codecpar, in_a->codecpar);
            if (ret < 0) {
                set_error(error_buf, error_buf_size, "Failed to copy audio codec params", ret);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }
            out_audio_stream->codecpar->codec_tag = 0;
            out_audio_stream->time_base = in_a->time_base;
        } else {
            transcode_audio = 1;
            const AVCodec *a_dec = avcodec_find_decoder(in_a->codecpar->codec_id);
            if (!a_dec) {
                set_error(error_buf, error_buf_size, "Unsupported audio codec", 0);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }
            a_dec_ctx = avcodec_alloc_context3(a_dec);
            if (!a_dec_ctx || avcodec_parameters_to_context(a_dec_ctx, in_a->codecpar) < 0) {
                set_error(error_buf, error_buf_size, "Failed to configure audio decoder", 0);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }
            a_dec_ctx->pkt_timebase = in_a->time_base;
            ret = avcodec_open2(a_dec_ctx, a_dec, NULL);
            if (ret < 0) {
                set_error(error_buf, error_buf_size, "Failed to open audio decoder", ret);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }

            // Prefer Apple AudioToolbox AAC encoder, fallback to native LGPL AAC
            const AVCodec *a_enc = avcodec_find_encoder_by_name("aac_at");
            if (!a_enc) a_enc = avcodec_find_encoder(AV_CODEC_ID_AAC);
            if (!a_enc) {
                set_error(error_buf, error_buf_size, "AAC encoder unavailable", 0);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }

            a_enc_ctx = avcodec_alloc_context3(a_enc);
            if (!a_enc_ctx) {
                set_error(error_buf, error_buf_size, "Failed to allocate audio encoder", 0);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }

            int out_channels = a_dec_ctx->ch_layout.nb_channels == 1 ? 1 : 2;
            if (out_channels == 1) {
                av_channel_layout_default(&a_enc_ctx->ch_layout, 1);
            } else {
                av_channel_layout_default(&a_enc_ctx->ch_layout, 2);
            }
            a_enc_ctx->sample_rate = (a_dec_ctx->sample_rate == 44100 || a_dec_ctx->sample_rate == 48000)
                ? a_dec_ctx->sample_rate
                : 48000;
            a_enc_ctx->bit_rate = out_channels == 1 ? 128000 : 192000;
            a_enc_ctx->sample_fmt = a_enc->sample_fmts ? a_enc->sample_fmts[0] : AV_SAMPLE_FMT_FLTP;
            a_enc_ctx->time_base = (AVRational){1, a_enc_ctx->sample_rate};
            if (out_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
                a_enc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            }

            ret = avcodec_open2(a_enc_ctx, a_enc, NULL);
            if (ret < 0 && strcmp(a_enc->name, "aac_at") == 0) {
                // Fallback to native AAC if aac_at fails
                avcodec_free_context(&a_enc_ctx);
                a_enc = avcodec_find_encoder(AV_CODEC_ID_AAC);
                if (a_enc) {
                    a_enc_ctx = avcodec_alloc_context3(a_enc);
                    if (a_enc_ctx) {
                        av_channel_layout_default(&a_enc_ctx->ch_layout, out_channels);
                        a_enc_ctx->sample_rate = 48000;
                        a_enc_ctx->bit_rate = out_channels == 1 ? 128000 : 192000;
                        a_enc_ctx->sample_fmt = a_enc->sample_fmts ? a_enc->sample_fmts[0] : AV_SAMPLE_FMT_FLTP;
                        a_enc_ctx->time_base = (AVRational){1, a_enc_ctx->sample_rate};
                        if (out_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
                            a_enc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
                        }
                        ret = avcodec_open2(a_enc_ctx, a_enc, NULL);
                    }
                }
            }
            if (ret < 0) {
                set_error(error_buf, error_buf_size, "Failed to open audio encoder", ret);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }

            ret = avcodec_parameters_from_context(out_audio_stream->codecpar, a_enc_ctx);
            if (ret < 0) {
                set_error(error_buf, error_buf_size, "Failed to copy audio encoder params", ret);
                status = LOOPY_FFMPEG_ERR_CODEC;
                goto cleanup;
            }
            out_audio_stream->time_base = a_enc_ctx->time_base;

            AVChannelLayout in_layout;
            if (a_dec_ctx->ch_layout.nb_channels > 0) {
                av_channel_layout_copy(&in_layout, &a_dec_ctx->ch_layout);
            } else {
                av_channel_layout_default(&in_layout, 2);
            }

            ret = swr_alloc_set_opts2(
                &swr_ctx,
                &a_enc_ctx->ch_layout,
                a_enc_ctx->sample_fmt,
                a_enc_ctx->sample_rate,
                &in_layout,
                a_dec_ctx->sample_fmt,
                a_dec_ctx->sample_rate,
                0,
                NULL
            );
            av_channel_layout_uninit(&in_layout);
            if (ret < 0 || !swr_ctx || swr_init(swr_ctx) < 0) {
                set_error(error_buf, error_buf_size, "Failed to initialize audio resampler", ret);
                status = LOOPY_FFMPEG_ERR_TRANSCODE;
                goto cleanup;
            }

            audio_fifo = av_audio_fifo_alloc(a_enc_ctx->sample_fmt, a_enc_ctx->ch_layout.nb_channels, 4096);
            a_dec_frame = av_frame_alloc();
            a_enc_frame = av_frame_alloc();
            if (!audio_fifo || !a_dec_frame || !a_enc_frame) {
                set_error(error_buf, error_buf_size, "Failed to allocate audio buffers", 0);
                status = LOOPY_FFMPEG_ERR_TRANSCODE;
                goto cleanup;
            }
        }
    }

    // 3. Setup Text Subtitle Extractors (if subtitle_base_path provided)
    if (subtitle_base_path && subtitle_base_path[0] != '\0') {
        int total_text_subs = 0;
        for (unsigned int i = 0; i < in_ctx->nb_streams; i++) {
            AVStream *st = in_ctx->streams[i];
            if (st->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE &&
                is_text_subtitle_codec(st->codecpar->codec_id)) {
                total_text_subs++;
            }
        }
        if (total_text_subs > 0) {
            sub_extractors = (SubtitleExtractor *)calloc((size_t)total_text_subs, sizeof(SubtitleExtractor));
            if (sub_extractors) {
                int idx = 0;
                for (unsigned int i = 0; i < in_ctx->nb_streams && idx < total_text_subs; i++) {
                    AVStream *st = in_ctx->streams[i];
                    if (st->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE ||
                        !is_text_subtitle_codec(st->codecpar->codec_id)) {
                        continue;
                    }
                    const AVCodec *s_dec = avcodec_find_decoder(st->codecpar->codec_id);
                    if (!s_dec) continue;
                    AVCodecContext *s_ctx = avcodec_alloc_context3(s_dec);
                    if (!s_ctx) continue;
                    if (avcodec_parameters_to_context(s_ctx, st->codecpar) < 0 ||
                        avcodec_open2(s_ctx, s_dec, NULL) < 0) {
                        avcodec_free_context(&s_ctx);
                        continue;
                    }

                    SubtitleExtractor *ex = &sub_extractors[idx];
                    ex->in_stream_index = (int)i;
                    ex->dec_ctx = s_ctx;

                    AVDictionaryEntry *lang_tag = av_dict_get(st->metadata, "language", NULL, 0);
                    if (lang_tag && lang_tag->value && lang_tag->value[0] != '\0' &&
                        strcmp(lang_tag->value, "und") != 0) {
                        snprintf(ex->lang, sizeof(ex->lang), "%s", lang_tag->value);
                    }

                    if (total_text_subs == 1) {
                        snprintf(ex->path, sizeof(ex->path), "%s.srt", subtitle_base_path);
                    } else if (ex->lang[0] != '\0') {
                        snprintf(ex->path, sizeof(ex->path), "%s.%s.%d.srt", subtitle_base_path, ex->lang, idx + 1);
                    } else {
                        snprintf(ex->path, sizeof(ex->path), "%s.sub%d.srt", subtitle_base_path, idx + 1);
                    }

                    ex->fp = fopen(ex->path, "wb");
                    if (!ex->fp) {
                        avcodec_free_context(&s_ctx);
                        ex->dec_ctx = NULL;
                        continue;
                    }
                    idx++;
                }
                sub_count = idx;
            }
        }
    }

    // 4. Open Output MP4 File & Write Header
    if (!(out_ctx->oformat->flags & AVFMT_NOFILE)) {
        ret = avio_open(&out_ctx->pb, output_path, AVIO_FLAG_WRITE);
        if (ret < 0) {
            set_error(error_buf, error_buf_size, "Failed to open output MP4", ret);
            status = LOOPY_FFMPEG_ERR_OPEN_OUTPUT;
            goto cleanup;
        }
    }

    AVDictionary *mux_opts = NULL;
    av_dict_set(&mux_opts, "movflags", "+faststart", 0);
    ret = avformat_write_header(out_ctx, &mux_opts);
    av_dict_free(&mux_opts);
    if (ret < 0) {
        set_error(error_buf, error_buf_size, "Failed to write MP4 header", ret);
        status = LOOPY_FFMPEG_ERR_WRITE;
        goto cleanup;
    }

    in_pkt = av_packet_alloc();
    enc_pkt = av_packet_alloc();
    if (!in_pkt || !enc_pkt) {
        set_error(error_buf, error_buf_size, "Failed to allocate packet buffers", 0);
        status = LOOPY_FFMPEG_ERR_TRANSCODE;
        goto cleanup;
    }

    double total_duration = (in_ctx->duration > 0 && in_ctx->duration != AV_NOPTS_VALUE)
        ? (double)in_ctx->duration / (double)AV_TIME_BASE
        : 0.0;
    int64_t last_progress_us = 0;

    // 5. Main Demux / Remux / Transcode Loop
    while (1) {
        if (is_cancelled(cancel_flag)) {
            status = LOOPY_FFMPEG_CANCELLED;
            goto cleanup;
        }

        ret = av_read_frame(in_ctx, in_pkt);
        if (ret == AVERROR_EOF) {
            break;
        }
        if (ret < 0) {
            set_error(error_buf, error_buf_size, "Failed while reading input file", ret);
            status = LOOPY_FFMPEG_ERR_TRANSCODE;
            goto cleanup;
        }

        // Report progress throttled to ~10Hz
        if (progress_cb && total_duration > 0.0 && in_pkt->pts != AV_NOPTS_VALUE) {
            int64_t now_us = av_gettime_relative();
            if (now_us - last_progress_us >= 100000) {
                AVStream *st = in_ctx->streams[in_pkt->stream_index];
                double sec = (double)in_pkt->pts * av_q2d(st->time_base);
                double p = sec / total_duration;
                if (p < 0.0) p = 0.0;
                if (p > 0.98) p = 0.98;
                progress_cb(p, user_data);
                last_progress_us = now_us;
            }
        }

        // Video Packet
        if (in_pkt->stream_index == in_video_idx && out_video_stream) {
            AVStream *in_v = in_ctx->streams[in_video_idx];
            if (!transcode_video) {
                if (media_start_us != 0) {
                    int64_t offset_in = av_rescale_q(media_start_us, AV_TIME_BASE_Q, in_v->time_base);
                    if (in_pkt->pts != AV_NOPTS_VALUE) in_pkt->pts -= offset_in;
                    if (in_pkt->dts != AV_NOPTS_VALUE) in_pkt->dts -= offset_in;
                }
                av_packet_rescale_ts(in_pkt, in_v->time_base, out_video_stream->time_base);
                in_pkt->stream_index = out_video_stream->index;
                in_pkt->pos = -1;
                normalize_packet_timestamps(in_pkt, &video_ts_guard, 1);
                ret = av_interleaved_write_frame(out_ctx, in_pkt);
                if (ret < 0) {
                    set_error(error_buf, error_buf_size, "Failed to write video packet", ret);
                    status = LOOPY_FFMPEG_ERR_WRITE;
                    av_packet_unref(in_pkt);
                    goto cleanup;
                }
            } else {
                ret = avcodec_send_packet(v_dec_ctx, in_pkt);
                if (ret >= 0) {
                    while ((ret = avcodec_receive_frame(v_dec_ctx, v_dec_frame)) >= 0) {
                        if (is_cancelled(cancel_flag)) {
                            av_frame_unref(v_dec_frame);
                            av_packet_unref(in_pkt);
                            status = LOOPY_FFMPEG_CANCELLED;
                            goto cleanup;
                        }
                        if (!sws_ctx) {
                            sws_ctx = sws_getContext(
                                v_dec_frame->width, v_dec_frame->height, (enum AVPixelFormat)v_dec_frame->format,
                                v_enc_ctx->width, v_enc_ctx->height, v_enc_ctx->pix_fmt,
                                SWS_BILINEAR, NULL, NULL, NULL
                            );
                        }
                        if (!sws_ctx) {
                            av_frame_unref(v_dec_frame);
                            av_packet_unref(in_pkt);
                            set_error(error_buf, error_buf_size, "Failed to create video scaler", 0);
                            status = LOOPY_FFMPEG_ERR_TRANSCODE;
                            goto cleanup;
                        }
                        av_frame_make_writable(v_enc_frame);
                        sws_scale(
                            sws_ctx,
                            (const uint8_t * const *)v_dec_frame->data,
                            v_dec_frame->linesize,
                            0,
                            v_dec_frame->height,
                            v_enc_frame->data,
                            v_enc_frame->linesize
                        );
                        int64_t pts = v_dec_frame->best_effort_timestamp;
                        if (pts != AV_NOPTS_VALUE) {
                            int64_t offset_in = av_rescale_q(media_start_us, AV_TIME_BASE_Q, in_v->time_base);
                            int64_t rescaled = av_rescale_q(pts - offset_in, in_v->time_base, v_enc_ctx->time_base);
                            if (rescaled < 0) rescaled = 0;
                            if (!has_video_pts) {
                                next_video_pts = rescaled;
                                has_video_pts = 1;
                            } else if (rescaled <= next_video_pts) {
                                next_video_pts += video_frame_duration;
                            } else {
                                next_video_pts = rescaled;
                            }
                            v_enc_frame->pts = next_video_pts;
                        } else {
                            if (!has_video_pts) {
                                next_video_pts = 0;
                                has_video_pts = 1;
                            } else {
                                next_video_pts += video_frame_duration;
                            }
                            v_enc_frame->pts = next_video_pts;
                        }
                        v_enc_frame->duration = video_frame_duration;

                        av_frame_unref(v_dec_frame);
                        ret = avcodec_send_frame(v_enc_ctx, v_enc_frame);
                        if (ret < 0) {
                            set_error(error_buf, error_buf_size, "Failed to encode video frame", ret);
                            status = LOOPY_FFMPEG_ERR_TRANSCODE;
                            av_packet_unref(in_pkt);
                            goto cleanup;
                        }
                        ret = flush_encoder_packets(v_enc_ctx, out_ctx, out_video_stream, enc_pkt, &video_ts_guard);
                        if (ret < 0) {
                            set_error(error_buf, error_buf_size, "Failed to write encoded video", ret);
                            status = LOOPY_FFMPEG_ERR_WRITE;
                            av_packet_unref(in_pkt);
                            goto cleanup;
                        }
                    }
                }
            }
        }
        // Audio Packet
        else if (in_pkt->stream_index == in_audio_idx && out_audio_stream) {
            AVStream *in_a = in_ctx->streams[in_audio_idx];
            if (!transcode_audio) {
                if (media_start_us != 0) {
                    int64_t offset_in = av_rescale_q(media_start_us, AV_TIME_BASE_Q, in_a->time_base);
                    if (in_pkt->pts != AV_NOPTS_VALUE) in_pkt->pts -= offset_in;
                    if (in_pkt->dts != AV_NOPTS_VALUE) in_pkt->dts -= offset_in;
                }
                av_packet_rescale_ts(in_pkt, in_a->time_base, out_audio_stream->time_base);
                in_pkt->stream_index = out_audio_stream->index;
                in_pkt->pos = -1;
                normalize_packet_timestamps(in_pkt, &audio_ts_guard, 0);
                ret = av_interleaved_write_frame(out_ctx, in_pkt);
                if (ret < 0) {
                    set_error(error_buf, error_buf_size, "Failed to write audio packet", ret);
                    status = LOOPY_FFMPEG_ERR_WRITE;
                    av_packet_unref(in_pkt);
                    goto cleanup;
                }
            } else {
                ret = avcodec_send_packet(a_dec_ctx, in_pkt);
                if (ret >= 0) {
                    while ((ret = avcodec_receive_frame(a_dec_ctx, a_dec_frame)) >= 0) {
                        int64_t raw_a_pts = a_dec_frame->best_effort_timestamp;
                        if (raw_a_pts != AV_NOPTS_VALUE) {
                            int64_t offset_in = av_rescale_q(media_start_us, AV_TIME_BASE_Q, in_a->time_base);
                            int64_t expected_pts = av_rescale_q(raw_a_pts - offset_in, in_a->time_base, a_enc_ctx->time_base);
                            if (expected_pts < 0) expected_pts = 0;
                            if (!has_audio_pts) {
                                next_audio_pts = expected_pts;
                                has_audio_pts = 1;
                            } else {
                                int64_t projected_pts = next_audio_pts + (int64_t)av_audio_fifo_size(audio_fifo);
                                int64_t gap_threshold = (int64_t)(a_enc_ctx->sample_rate / 20); // 50ms
                                if (expected_pts > projected_pts + gap_threshold) {
                                    // Flush buffered samples before jumping across an audio packet gap
                                    ret = encode_audio_fifo(
                                        audio_fifo, a_enc_ctx, out_ctx, out_audio_stream,
                                        a_enc_frame, enc_pkt, &next_audio_pts, &audio_ts_guard, 1
                                    );
                                    if (ret < 0) {
                                        av_frame_unref(a_dec_frame);
                                        set_error(error_buf, error_buf_size, "Failed to flush audio before gap", ret);
                                        status = LOOPY_FFMPEG_ERR_TRANSCODE;
                                        av_packet_unref(in_pkt);
                                        goto cleanup;
                                    }
                                    next_audio_pts = expected_pts;
                                }
                            }
                        } else if (!has_audio_pts) {
                            next_audio_pts = 0;
                            has_audio_pts = 1;
                        }
                        int out_samples = (int)av_rescale_rnd(
                            swr_get_delay(swr_ctx, a_dec_ctx->sample_rate) + a_dec_frame->nb_samples,
                            a_enc_ctx->sample_rate,
                            a_dec_ctx->sample_rate,
                            AV_ROUND_UP
                        );
                        uint8_t **converted_data = NULL;
                        int linesize = 0;
                        if (av_samples_alloc_array_and_samples(
                                &converted_data, &linesize,
                                a_enc_ctx->ch_layout.nb_channels, out_samples,
                                a_enc_ctx->sample_fmt, 0) >= 0) {
                            int nb_converted = swr_convert(
                                swr_ctx,
                                converted_data, out_samples,
                                (const uint8_t **)a_dec_frame->extended_data, a_dec_frame->nb_samples
                            );
                            if (nb_converted > 0) {
                                av_audio_fifo_realloc(audio_fifo, av_audio_fifo_size(audio_fifo) + nb_converted);
                                av_audio_fifo_write(audio_fifo, (void **)converted_data, nb_converted);
                            }
                            av_freep(&converted_data[0]);
                            av_freep(&converted_data);
                        }
                        av_frame_unref(a_dec_frame);

                        ret = encode_audio_fifo(
                            audio_fifo, a_enc_ctx, out_ctx, out_audio_stream,
                            a_enc_frame, enc_pkt, &next_audio_pts, &audio_ts_guard, 0
                        );
                        if (ret < 0) {
                            set_error(error_buf, error_buf_size, "Failed to encode audio", ret);
                            status = LOOPY_FFMPEG_ERR_TRANSCODE;
                            av_packet_unref(in_pkt);
                            goto cleanup;
                        }
                    }
                }
            }
        }
        // Subtitle Packet
        else if (sub_count > 0) {
            for (int s = 0; s < sub_count; s++) {
                if (sub_extractors[s].in_stream_index == in_pkt->stream_index) {
                    process_subtitle_packet(&sub_extractors[s], in_ctx->streams[in_pkt->stream_index], in_pkt);
                    break;
                }
            }
        }

        av_packet_unref(in_pkt);
    }

    if (is_cancelled(cancel_flag)) {
        status = LOOPY_FFMPEG_CANCELLED;
        goto cleanup;
    }

    // 6. Flush Decoders & Encoders
    if (transcode_video && v_dec_ctx && v_enc_ctx && out_video_stream) {
        AVStream *in_v = in_ctx->streams[in_video_idx];
        avcodec_send_packet(v_dec_ctx, NULL);
        while (avcodec_receive_frame(v_dec_ctx, v_dec_frame) >= 0) {
            if (sws_ctx) {
                av_frame_make_writable(v_enc_frame);
                sws_scale(
                    sws_ctx,
                    (const uint8_t * const *)v_dec_frame->data,
                    v_dec_frame->linesize,
                    0,
                    v_dec_frame->height,
                    v_enc_frame->data,
                    v_enc_frame->linesize
                );
                int64_t pts = v_dec_frame->best_effort_timestamp;
                if (pts != AV_NOPTS_VALUE) {
                    int64_t offset_in = av_rescale_q(media_start_us, AV_TIME_BASE_Q, in_v->time_base);
                    int64_t rescaled = av_rescale_q(pts - offset_in, in_v->time_base, v_enc_ctx->time_base);
                    next_video_pts = (!has_video_pts || rescaled > next_video_pts) ? rescaled : (next_video_pts + video_frame_duration);
                } else {
                    next_video_pts = has_video_pts ? (next_video_pts + video_frame_duration) : 0;
                }
                has_video_pts = 1;
                v_enc_frame->pts = next_video_pts;
                v_enc_frame->duration = video_frame_duration;
                avcodec_send_frame(v_enc_ctx, v_enc_frame);
                flush_encoder_packets(v_enc_ctx, out_ctx, out_video_stream, enc_pkt, &video_ts_guard);
            }
            av_frame_unref(v_dec_frame);
        }
        avcodec_send_frame(v_enc_ctx, NULL);
        ret = flush_encoder_packets(v_enc_ctx, out_ctx, out_video_stream, enc_pkt, &video_ts_guard);
        if (ret < 0) {
            set_error(error_buf, error_buf_size, "Failed to flush video encoder", ret);
            status = LOOPY_FFMPEG_ERR_WRITE;
            goto cleanup;
        }
    }

    if (transcode_audio && a_enc_ctx && out_audio_stream && audio_fifo) {
        ret = encode_audio_fifo(
            audio_fifo, a_enc_ctx, out_ctx, out_audio_stream,
            a_enc_frame, enc_pkt, &next_audio_pts, &audio_ts_guard, 1
        );
        if (ret < 0) {
            set_error(error_buf, error_buf_size, "Failed to flush audio FIFO", ret);
            status = LOOPY_FFMPEG_ERR_WRITE;
            goto cleanup;
        }
        avcodec_send_frame(a_enc_ctx, NULL);
        ret = flush_encoder_packets(a_enc_ctx, out_ctx, out_audio_stream, enc_pkt, &audio_ts_guard);
        if (ret < 0) {
            set_error(error_buf, error_buf_size, "Failed to flush audio encoder", ret);
            status = LOOPY_FFMPEG_ERR_WRITE;
            goto cleanup;
        }
    }

    // 7. Write Trailer (also moves moov atom to front via +faststart)
    ret = av_write_trailer(out_ctx);
    if (ret < 0) {
        set_error(error_buf, error_buf_size, "Failed to write MP4 trailer", ret);
        status = LOOPY_FFMPEG_ERR_WRITE;
        goto cleanup;
    }

    if (progress_cb) {
        progress_cb(1.0, user_data);
    }

cleanup:
    if (sub_extractors) {
        for (int s = 0; s < sub_count; s++) {
            if (sub_extractors[s].fp) {
                fclose(sub_extractors[s].fp);
                sub_extractors[s].fp = NULL;
            }
            if (sub_extractors[s].dec_ctx) {
                avcodec_free_context(&sub_extractors[s].dec_ctx);
            }
            if (status == LOOPY_FFMPEG_OK && sub_extractors[s].cue_index > 0) {
                if (subtitle_cb) {
                    subtitle_cb(
                        sub_extractors[s].path,
                        sub_extractors[s].lang[0] ? sub_extractors[s].lang : NULL,
                        user_data
                    );
                }
            } else if (sub_extractors[s].path[0] != '\0') {
                // Remove empty or cancelled subtitle files
                remove(sub_extractors[s].path);
            }
        }
        free(sub_extractors);
    }

    if (in_pkt) av_packet_free(&in_pkt);
    if (enc_pkt) av_packet_free(&enc_pkt);

    if (v_dec_frame) av_frame_free(&v_dec_frame);
    if (v_enc_frame) av_frame_free(&v_enc_frame);
    if (sws_ctx) sws_freeContext(sws_ctx);
    if (v_dec_ctx) avcodec_free_context(&v_dec_ctx);
    if (v_enc_ctx) avcodec_free_context(&v_enc_ctx);

    if (a_dec_frame) av_frame_free(&a_dec_frame);
    if (a_enc_frame) av_frame_free(&a_enc_frame);
    if (audio_fifo) av_audio_fifo_free(audio_fifo);
    if (swr_ctx) swr_free(&swr_ctx);
    if (a_dec_ctx) avcodec_free_context(&a_dec_ctx);
    if (a_enc_ctx) avcodec_free_context(&a_enc_ctx);

    if (out_ctx) {
        if (!(out_ctx->oformat->flags & AVFMT_NOFILE) && out_ctx->pb) {
            avio_closep(&out_ctx->pb);
        }
        avformat_free_context(out_ctx);
    }
    if (status != LOOPY_FFMPEG_OK && output_path && output_path[0] != '\0') {
        remove(output_path);
    }
    if (in_ctx) {
        avformat_close_input(&in_ctx);
    }

    return status;
}
