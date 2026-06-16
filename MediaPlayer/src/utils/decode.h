#ifndef DECODE_H
#define DECODE_H

#include <string>
#include <vector>

extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
}


namespace Decoder
{
static void log_error(const std::string &message, int errnum);

static int64_t best_effort_pts(const AVFrame *frame, const AVPacket *pkt);

static bool init_decoder(AVFormatContext *fmt_ctx, AVCodecContext **dec_ctx, int *stream_idx, AVMediaType media_type);

static bool init_video_scaler(AVCodecContext *dec_ctx, SwsContext **sws_ctx, int &dst_linesize, std::vector<uint8_t> &dst_buffer);

static bool init_audio_resampler(AVCodecContext *dec_ctx, SwrContext **swr_ctx, AVSampleFormat out_sample_fmt,
                                 int out_sample_rate, AVChannelLayout &out_ch_layout);

static bool decode_video_frame(AVFrame *frame, SwsContext *sws_ctx, std::vector<uint8_t> &dst_buffer,
                               int dst_linesize, std::ofstream &video_out);

static bool decode_audio_frame(AVFrame *frame, SwrContext *swr_ctx, AVSampleFormat out_sample_fmt,
                               int out_sample_rate, int out_channels, std::ofstream &audio_out);

static bool flush_decoder(AVCodecContext *dec_ctx, AVFrame *frame, SwsContext *sws_ctx,
                          std::vector<uint8_t> &video_buffer, int video_linesize,
                          std::ofstream &video_out, SwrContext *swr_ctx,
                          AVSampleFormat audio_fmt, int audio_rate, int audio_channels,
                          std::ofstream &audio_out);

int egMain(int argc, char *argv[]);
} // namespace decoder


#endif // DECODE_H
