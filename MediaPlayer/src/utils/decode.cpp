#include "decode.h"

#include <iostream>
#include <fstream>

namespace Decoder
{
void log_error(const std::string &message, int errnum)
{
    char buf[256];
    av_strerror(errnum, buf, sizeof(buf));
    std::cerr << message << ": " << buf << " (" << errnum << ")\n";
}

int64_t best_effort_pts(const AVFrame *frame, const AVPacket *pkt)
{
    int64_t pts = frame->best_effort_timestamp;
    if (pts == AV_NOPTS_VALUE) {
        pts = frame->pts;
    }
    if (pts == AV_NOPTS_VALUE && pkt) {
        pts = pkt->pts;
    }
    if (pts == AV_NOPTS_VALUE && pkt) {
        pts = pkt->dts;
    }
    return pts == AV_NOPTS_VALUE ? 0 : pts;
}

bool init_decoder(AVFormatContext *fmt_ctx, AVCodecContext **dec_ctx, int *stream_idx, AVMediaType media_type)
{
    int ret = av_find_best_stream(fmt_ctx, media_type, -1, -1, nullptr, 0);
    if (ret < 0) {
        return false;
    }

    *stream_idx = ret;
    AVStream *stream = fmt_ctx->streams[*stream_idx];
    const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec) {
        std::cerr << "Cannot find decoder for " << av_get_media_type_string(media_type) << "\n";
        return false;
    }

    *dec_ctx = avcodec_alloc_context3(codec);
    if (!*dec_ctx) {
        std::cerr << "Cannot allocate decoder context\n";
        return false;
    }

    ret = avcodec_parameters_to_context(*dec_ctx, stream->codecpar);
    if (ret < 0) {
        log_error("Failed to copy codec parameters", ret);
        return false;
    }

    ret = avcodec_open2(*dec_ctx, codec, nullptr);
    if (ret < 0) {
        log_error("Cannot open decoder", ret);
        return false;
    }

    return true;
}

bool init_video_scaler(AVCodecContext *dec_ctx, SwsContext **sws_ctx, int &dst_linesize, std::vector<uint8_t> &dst_buffer)
{
    const AVPixelFormat dst_pix_fmt = AV_PIX_FMT_BGRA;
    int width = dec_ctx->width;
    int height = dec_ctx->height;

    *sws_ctx = sws_getContext(width, height, dec_ctx->pix_fmt,
                              width, height, dst_pix_fmt,
                              SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!*sws_ctx) {
        std::cerr << "Failed to create SwsContext\n";
        return false;
    }

    dst_linesize = av_image_get_linesize(dst_pix_fmt, width, 0);
    int buf_size = av_image_get_buffer_size(dst_pix_fmt, width, height, 1);
    if (buf_size < 0) {
        std::cerr << "Failed to calculate image buffer size\n";
        return false;
    }

    dst_buffer.resize(buf_size);
    return true;
}

bool init_audio_resampler(AVCodecContext *dec_ctx, SwrContext **swr_ctx, AVSampleFormat out_sample_fmt,
                                 int out_sample_rate, AVChannelLayout &out_ch_layout)
{
    av_channel_layout_default(&out_ch_layout, 2);

    int ret = swr_alloc_set_opts2(swr_ctx,
                                  &out_ch_layout, out_sample_fmt, out_sample_rate,
                                  &dec_ctx->ch_layout, dec_ctx->sample_fmt, dec_ctx->sample_rate,
                                  0, nullptr);
    if (ret < 0) {
        log_error("Failed to allocate resampler", ret);
        return false;
    }

    if (swr_init(*swr_ctx) < 0) {
        std::cerr << "Failed to initialize resampler\n";
        return false;
    }
    return true;
}

bool decode_video_frame(AVFrame *frame, SwsContext *sws_ctx, std::vector<uint8_t> &dst_buffer,
                               int dst_linesize, std::ofstream &video_out)
{
    uint8_t *dst_data[4] = { dst_buffer.data(), nullptr, nullptr, nullptr };
    int out_height = frame->height;
    int ret = sws_scale(sws_ctx, frame->data, frame->linesize, 0, frame->height,
                        dst_data, &dst_linesize);
    if (ret <= 0) {
        std::cerr << "sws_scale returned " << ret << "\n";
        return false;
    }

    video_out.write(reinterpret_cast<char *>(dst_buffer.data()), static_cast<std::streamsize>(dst_buffer.size()));
    return true;
}

bool decode_audio_frame(AVFrame *frame, SwrContext *swr_ctx, AVSampleFormat out_sample_fmt,
                               int out_sample_rate, int out_channels, std::ofstream &audio_out)
{
    int max_dst_samples = av_rescale_rnd(swr_get_delay(swr_ctx, frame->sample_rate) + frame->nb_samples,
                                         out_sample_rate, frame->sample_rate, AV_ROUND_UP);

    uint8_t **dst_data = nullptr;
    int dst_linesize = 0;
    int ret = av_samples_alloc_array_and_samples(&dst_data, &dst_linesize,
                                                 out_channels, max_dst_samples,
                                                 out_sample_fmt, 0);
    if (ret < 0) {
        log_error("Failed to allocate audio buffer", ret);
        return false;
    }

    ret = swr_convert(swr_ctx, dst_data, max_dst_samples,
                      const_cast<const uint8_t **>(frame->extended_data), frame->nb_samples);
    if (ret < 0) {
        log_error("Failed to convert audio", ret);
        av_freep(&dst_data[0]);
        av_freep(&dst_data);
        return false;
    }

    int dst_bufsize = av_samples_get_buffer_size(&dst_linesize, out_channels, ret, out_sample_fmt, 1);
    if (dst_bufsize < 0) {
        std::cerr << "Failed to get converted audio buffer size\n";
        av_freep(&dst_data[0]);
        av_freep(&dst_data);
        return false;
    }

    audio_out.write(reinterpret_cast<char *>(dst_data[0]), dst_bufsize);
    av_freep(&dst_data[0]);
    av_freep(&dst_data);
    return true;
}

bool flush_decoder(AVCodecContext *dec_ctx, AVFrame *frame, SwsContext *sws_ctx,
                          std::vector<uint8_t> &video_buffer, int video_linesize,
                          std::ofstream &video_out, SwrContext *swr_ctx,
                          AVSampleFormat audio_fmt, int audio_rate, int audio_channels,
                          std::ofstream &audio_out)
{
    int ret = avcodec_send_packet(dec_ctx, nullptr);
    if (ret < 0) {
        log_error("Error sending flush packet", ret);
        return false;
    }

    while (ret >= 0) {
        ret = avcodec_receive_frame(dec_ctx, frame);
        if (ret == AVERROR_EOF || ret == AVERROR(EAGAIN)) {
            break;
        }
        if (ret < 0) {
            log_error("Error receiving frame during flush", ret);
            return false;
        }

        if (dec_ctx->codec->type == AVMEDIA_TYPE_VIDEO) {
            if (!decode_video_frame(frame, sws_ctx, video_buffer, video_linesize, video_out)) {
                return false;
            }
        } else if (dec_ctx->codec->type == AVMEDIA_TYPE_AUDIO) {
            if (!decode_audio_frame(frame, swr_ctx, audio_fmt, audio_rate, audio_channels, audio_out)) {
                return false;
            }
        }
        av_frame_unref(frame);
    }
    return true;
}

int egMain(int argc, char *argv[])
{
    if (argc != 2) {
        std::cerr << "Usage: " << argv[0] << " <input media file>\n";
        return 1;
    }

    const std::string input_filename = argv[1];
    av_log_set_level(AV_LOG_INFO);
    // av_register_all();

    AVFormatContext *fmt_ctx = nullptr;
    if (avformat_open_input(&fmt_ctx, input_filename.c_str(), nullptr, nullptr) < 0) {
        std::cerr << "Failed to open input file\n";
        return 1;
    }

    if (avformat_find_stream_info(fmt_ctx, nullptr) < 0) {
        std::cerr << "Failed to retrieve stream info\n";
        avformat_close_input(&fmt_ctx);
        return 1;
    }

    av_dump_format(fmt_ctx, 0, input_filename.c_str(), 0);

    AVCodecContext *video_dec_ctx = nullptr;
    AVCodecContext *audio_dec_ctx = nullptr;
    int video_stream_idx = -1;
    int audio_stream_idx = -1;

    if (!init_decoder(fmt_ctx, &video_dec_ctx, &video_stream_idx, AVMEDIA_TYPE_VIDEO)) {
        std::cerr << "No video stream found or failed to initialize video decoder\n";
    }
    if (!init_decoder(fmt_ctx, &audio_dec_ctx, &audio_stream_idx, AVMEDIA_TYPE_AUDIO)) {
        std::cerr << "No audio stream found or failed to initialize audio decoder\n";
    }

    if (!video_dec_ctx && !audio_dec_ctx) {
        avformat_close_input(&fmt_ctx);
        return 1;
    }

    SwsContext *sws_ctx = nullptr;
    std::vector<uint8_t> video_buffer;
    int video_linesize = 0;
    if (video_dec_ctx) {
        if (!init_video_scaler(video_dec_ctx, &sws_ctx, video_linesize, video_buffer)) {
            avcodec_free_context(&video_dec_ctx);
            avcodec_free_context(&audio_dec_ctx);
            avformat_close_input(&fmt_ctx);
            return 1;
        }
    }

    SwrContext *swr_ctx = nullptr;
    AVSampleFormat out_sample_fmt = AV_SAMPLE_FMT_S16;
    int out_sample_rate = 44100;
    int out_channels = 2;
    AVChannelLayout out_ch_layout;
    if (audio_dec_ctx) {
        if (!init_audio_resampler(audio_dec_ctx, &swr_ctx, out_sample_fmt, out_sample_rate, out_ch_layout)) {
            avcodec_free_context(&video_dec_ctx);
            avcodec_free_context(&audio_dec_ctx);
            sws_freeContext(sws_ctx);
            avformat_close_input(&fmt_ctx);
            return 1;
        }
    }

    std::ofstream video_out("output_video.bgra", std::ios::binary);
    std::ofstream audio_out("output_audio.pcm", std::ios::binary);
    if (video_dec_ctx && !video_out) {
        std::cerr << "Cannot open output_video.bgra for writing\n";
        return 1;
    }
    if (audio_dec_ctx && !audio_out) {
        std::cerr << "Cannot open output_audio.pcm for writing\n";
        return 1;
    }

    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    if (!pkt || !frame) {
        std::cerr << "Failed to allocate packet/frame\n";
        return 1;
    }

    while (av_read_frame(fmt_ctx, pkt) >= 0) {
        if (pkt->stream_index == video_stream_idx && video_dec_ctx) {
            int ret = avcodec_send_packet(video_dec_ctx, pkt);
            if (ret < 0) {
                log_error("Error sending video packet", ret);
                break;
            }

            while (ret >= 0) {
                ret = avcodec_receive_frame(video_dec_ctx, frame);
                if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                    break;
                } else if (ret < 0) {
                    log_error("Error receiving video frame", ret);
                    break;
                }
                if (!decode_video_frame(frame, sws_ctx, video_buffer, video_linesize, video_out)) {
                    break;
                }
                av_frame_unref(frame);
            }
        } else if (pkt->stream_index == audio_stream_idx && audio_dec_ctx) {
            int ret = avcodec_send_packet(audio_dec_ctx, pkt);
            if (ret < 0) {
                log_error("Error sending audio packet", ret);
                break;
            }

            while (ret >= 0) {
                ret = avcodec_receive_frame(audio_dec_ctx, frame);
                if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                    break;
                } else if (ret < 0) {
                    log_error("Error receiving audio frame", ret);
                    break;
                }
                if (!decode_audio_frame(frame, swr_ctx, out_sample_fmt, out_sample_rate, out_channels, audio_out)) {
                    break;
                }
                av_frame_unref(frame);
            }
        }
        av_packet_unref(pkt);
    }

    if (video_dec_ctx) {
        flush_decoder(video_dec_ctx, frame, sws_ctx, video_buffer, video_linesize,
                      video_out, swr_ctx, out_sample_fmt, out_sample_rate, out_channels, audio_out);
    }
    if (audio_dec_ctx) {
        flush_decoder(audio_dec_ctx, frame, sws_ctx, video_buffer, video_linesize,
                      video_out, swr_ctx, out_sample_fmt, out_sample_rate, out_channels, audio_out);
    }

    av_packet_free(&pkt);
    av_frame_free(&frame);
    if (sws_ctx) sws_freeContext(sws_ctx);
    if (swr_ctx) swr_free(&swr_ctx);
    if (video_dec_ctx) avcodec_free_context(&video_dec_ctx);
    if (audio_dec_ctx) avcodec_free_context(&audio_dec_ctx);
    avformat_close_input(&fmt_ctx);

    std::cout << "Decoding finished.\n";
    std::cout << "Video output: output_video.bgra\n";
    std::cout << "Audio output: output_audio.pcm\n";
    return 0;
}

} // namespace decoder
