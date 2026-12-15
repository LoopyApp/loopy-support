#ifndef LOOPY_FFMPEG_H
#define LOOPY_FFMPEG_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LOOPY_FFMPEG_OK = 0,
    LOOPY_FFMPEG_CANCELLED = 1,
    LOOPY_FFMPEG_ERR_OPEN_INPUT = -1,
    LOOPY_FFMPEG_ERR_STREAM_INFO = -2,
    LOOPY_FFMPEG_ERR_NO_STREAMS = -3,
    LOOPY_FFMPEG_ERR_OPEN_OUTPUT = -4,
    LOOPY_FFMPEG_ERR_CODEC = -5,
    LOOPY_FFMPEG_ERR_TRANSCODE = -6,
    LOOPY_FFMPEG_ERR_WRITE = -7
} LoopyFFmpegStatus;

typedef struct {
    int has_video;
    int has_audio;
    int video_needs_transcode;
    int audio_needs_transcode;
    int text_subtitle_count;
    double duration_seconds;
} LoopyFFmpegProbeInfo;

typedef void (*LoopyFFmpegProgressCallback)(double progress, void * _Nullable user_data);
typedef void (*LoopyFFmpegSubtitleCallback)(const char * _Nonnull srt_path, const char * _Nullable language_code, void * _Nullable user_data);

/// Probes an input media file to determine whether video/audio require transcoding and how many text subtitles exist.
int loopy_ffmpeg_probe(
    const char * _Nonnull input_path,
    LoopyFFmpegProbeInfo * _Nonnull out_info,
    char * _Nullable error_buf,
    size_t error_buf_size
);

/// Converts an input media file (MKV, AVI, WebM, FLV, WMV, OGG, WMA, etc.) into an iOS-compatible MP4 (or M4A for audio-only).
/// - Remuxes H.264/HEVC video and AAC/MP3 audio without re-encoding whenever possible.
/// - Transcodes incompatible video using VideoToolbox H.264 and incompatible audio using AudioToolbox/native AAC.
/// - Extracts embedded text subtitles (SRT/ASS/SSA/WebVTT/mov_text) into `.srt` files using `subtitle_base_path`.
/// - Checks `*cancel_flag != 0` frequently and aborts immediately returning `LOOPY_FFMPEG_CANCELLED`.
int loopy_ffmpeg_convert(
    const char * _Nonnull input_path,
    const char * _Nonnull output_path,
    const char * _Nullable subtitle_base_path,
    const volatile int * _Nullable cancel_flag,
    LoopyFFmpegProgressCallback _Nullable progress_cb,
    LoopyFFmpegSubtitleCallback _Nullable subtitle_cb,
    void * _Nullable user_data,
    char * _Nullable error_buf,
    size_t error_buf_size
);

/// Returns the FFmpeg version string compiled into LoopyFFmpeg.
const char * _Nonnull loopy_ffmpeg_version(void);

#ifdef __cplusplus
}
#endif

#endif /* LOOPY_FFMPEG_H */
