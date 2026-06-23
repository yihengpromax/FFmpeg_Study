#include "decodeworker.h"
#include <QDebug>
#include <QElapsedTimer>
#include <QThread>
#include <QImage>
#include <QByteArray>

DecodeWorker::DecodeWorker(QObject *parent) : QObject(parent)
{
    m_running = false;
    m_paused = false;
    m_seekTarget = -1;
    m_audioClock = 0;

    // 注册网络
    avformat_network_init();
}

DecodeWorker::~DecodeWorker()
{
    stop();
    avformat_network_deinit();
}

void DecodeWorker::setMediaFile(const QString &path)
{
    m_filePath = path;
}

void DecodeWorker::start()
{
    if (m_running) return;
    m_running = true;
    m_paused = false;

    playVideo(m_filePath);
}

void DecodeWorker::stop()
{
    if (!m_running) return;
    m_running = false;
    m_paused = false;
    m_cond.wakeAll();
}

void DecodeWorker::play()
{
    m_paused = false;
    m_cond.wakeAll();
}

void DecodeWorker::pause()
{
    m_paused = true;
}

void DecodeWorker::seekTo(qint64 timestampMs)
{
    m_seekTarget = timestampMs;
}

bool DecodeWorker::initDecoder(AVFormatContext *pFormatCtx, AVCodecContext **pCodecCtx, int *stmIdx, AVMediaType mediaType)
{
    int ret = av_find_best_stream(pFormatCtx, mediaType, -1, -1, nullptr, 0);
    if (ret < 0)
    {
        return false;
    }

    *stmIdx = ret;
    const AVCodec *pCodec = avcodec_find_decoder(pFormatCtx->streams[*stmIdx]->codecpar->codec_id);
    if (!pCodec)
    {
        qDebug() << "[ERROR]: "<< "avcodec_find_decoder failed.";
        return false;
    }

    *pCodecCtx = avcodec_alloc_context3(pCodec);
    if (!pCodecCtx)
    {
        qDebug() << "[ERROR]: "<< "avcodec_alloc_context3 failed.";
        return false;
    }

    if (avcodec_parameters_to_context(*pCodecCtx, pFormatCtx->streams[*stmIdx]->codecpar) < 0)
    {
        qDebug() << "[ERROR]: "<< "avcodec_parameters_to_context failed.";
        return false;
    }

    // Open decoder
    if (avcodec_open2(*pCodecCtx, pCodec, nullptr) < 0)
    {
        qDebug() << "[ERROR]: "<< "avcodec_open2 failed.";
        return false;
    }

    return true;
}

// 成功案例
bool DecodeWorker::playVideo(const QString &sFile)
{
    bool bRst = true;
    AVFormatContext *pFormatCtx = nullptr;
    AVCodecContext *pVideoCodecCtx = nullptr, *pAudioCodecCtx = nullptr;
    AVPacket *pPkt = nullptr;
    AVFrame *pFrame = nullptr;
    SwsContext* swsCtx = nullptr;
    SwrContext* swrCtx = nullptr;
    int stmVedioIdx = -1, stmAudioIdx = -1;
    do
    {
        if (avformat_open_input(&pFormatCtx, sFile.toUtf8().data(), nullptr, nullptr) < 0)
        {
            qDebug() << "[ERROR]: "<< "avformat_open_input failed.";
            bRst = false;
            break;
        }

        if (avformat_find_stream_info(pFormatCtx, nullptr) < 0)
        {
            qDebug() << "[ERROR]: "<< "avformat_find_stream_info failed.";
            bRst = false;
            break;
        }

        for (unsigned int idx = 0; idx < pFormatCtx->nb_streams; idx++)
        {
            if (pFormatCtx->streams[idx]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && stmVedioIdx == -1)
            {
                stmVedioIdx = idx;
                continue;
            }
            if (pFormatCtx->streams[idx]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && stmAudioIdx == -1)
            {
                stmAudioIdx = idx;
                continue;
            }
        }
        if (-1 == stmVedioIdx || -1 == stmAudioIdx)
        {
            qDebug() << "[ERROR]: "<< "Find stream failed.";
            bRst = false;
            break;
        }

        if (!initDecoder(pFormatCtx, &pVideoCodecCtx, &stmVedioIdx, AVMEDIA_TYPE_VIDEO))
        {
            qDebug() << "[ERROR]: "<< "init video decoder failed.";
            bRst = false;
            break;
        }
        if (!initDecoder(pFormatCtx, &pAudioCodecCtx, &stmAudioIdx, AVMEDIA_TYPE_AUDIO))
        {
            qDebug() << "[ERROR]: "<< "init audio decoder failed.";
            bRst = false;
            break;
        }

        if (!pVideoCodecCtx && !pAudioCodecCtx)
        {
            avformat_close_input(&pFormatCtx);
            bRst = false;
            break;
        }


        // Vedio
        swsCtx = sws_getContext(
            pVideoCodecCtx->width, pVideoCodecCtx->height, pVideoCodecCtx->pix_fmt,
            OUTPUT_WIDTH, OUTPUT_HEIGHT, AV_PIX_FMT_RGB32,
            SWS_BICUBIC, nullptr, nullptr, nullptr);
        if (!swsCtx)
        {
            qDebug() << "[ERROR]: "<< "sws_getContext failed.";
            bRst = false;
            break;
        }

        // Audio
        AVChannelLayout outChLayout;
        AVSampleFormat outSampleFmt = AV_SAMPLE_FMT_S16;
        int outSampleRate = 44100;
        int out_channels = 2;
        av_channel_layout_default(&outChLayout, out_channels);
        int ret = swr_alloc_set_opts2(&swrCtx,
                                      &outChLayout, outSampleFmt, outSampleRate,
                                      &pAudioCodecCtx->ch_layout, pAudioCodecCtx->sample_fmt, pAudioCodecCtx->sample_rate,
                                      0, nullptr);
        if (ret < 0 || swr_init(swrCtx) < 0)
        {
            qDebug() << "[ERROR]: "<<"swr_alloc_set_opts2 Failed: " << ret;
            bRst = false;
            break;
        }

        // 打印文件信息（可选）
        av_log(nullptr, AV_LOG_INFO, "======================== File Information BEGIN =======================\n");
        av_dump_format(pFormatCtx, 0, sFile.toUtf8().constData(), 0);
        av_log(nullptr, AV_LOG_INFO, "======================== File Information END =========================\n");

        qint64 durationMs = 0;
        if (pFormatCtx->duration != AV_NOPTS_VALUE)
        {
            durationMs = pFormatCtx->duration / (AV_TIME_BASE / 1000);
        }
        emit durationChanged(durationMs);

        // NOTE: Read Frame
        pPkt = av_packet_alloc();
        pFrame = av_frame_alloc();
        AVStream* videoStream = pFormatCtx->streams[stmVedioIdx];
        double timeBase = av_q2d(videoStream->time_base);
        double startTime = av_gettime_relative() / 1000000.0;   // 开始播放的时钟
        while (av_read_frame(pFormatCtx, pPkt) >= 0)
        {
            if (pPkt->stream_index == stmVedioIdx)
            {
                if (!decodeVideoFrame(pVideoCodecCtx, swsCtx, pPkt, pFrame, timeBase, startTime)) continue;
            }
            else if (pPkt->stream_index == stmAudioIdx)
            {
                if (!decodeAudioFrame(pAudioCodecCtx, swrCtx, pPkt, pFrame, outSampleFmt, outSampleRate, out_channels)) continue;
            }
            av_packet_unref(pPkt);   // 必须释放，避免内存泄漏
        }
    } while(0);

    // Clear
    av_packet_free(&pPkt);
    sws_freeContext(swsCtx);
    swr_free(&swrCtx);
    av_frame_free(&pFrame);
    avcodec_free_context(&pAudioCodecCtx);
    avcodec_free_context(&pVideoCodecCtx);
    avformat_close_input(&pFormatCtx);

    return bRst;
}

bool DecodeWorker::decodeVideoFrame(AVCodecContext *pCodecCtx, SwsContext* swsCtx, AVPacket *pPkt, AVFrame *pFrame, double timeBase, double startTime)
{
    int ret = avcodec_send_packet(pCodecCtx, pPkt);
    if (ret < 0 && ret != AVERROR_EOF)
    {
        char errbuf[AV_ERROR_MAX_STRING_SIZE];
        av_strerror(ret, errbuf, sizeof(errbuf));
        qDebug() << "[ERROR]: avcodec_send_packet error:" << errbuf;
        av_packet_unref(pPkt);
        return false;
    }

    while (avcodec_receive_frame(pCodecCtx, pFrame) == 0)
    {
        // 获取当前帧的 PTS
        int64_t pts = pFrame->pts;
        if (pts == AV_NOPTS_VALUE)
            pts = pFrame->pkt_dts;  // 回退使用 DTS
        double framePts = pts * timeBase;

        // 计算该帧应该从起点后多少秒播放
        double targetTime = startTime + framePts;
        double now = av_gettime_relative() / 1000000.0;
        double wait = targetTime - now;
        if (wait > 0)
        {
            QThread::usleep(wait * 1000000);
        }
        else if (wait < -0.1)
        {
            // 如果当前帧已经落后太多，可选择跳过（直接 av_frame_unref 不发送）
            qDebug() << "Frame too late, skip";
            av_frame_unref(pFrame);
            continue;
        }

        QImage rgbImage(OUTPUT_WIDTH, OUTPUT_HEIGHT, QImage::Format_RGB32);
        uint8_t *dst[] = { rgbImage.bits() };
        int dstLinesize[] = { (int)rgbImage.bytesPerLine() };
        sws_scale(swsCtx, pFrame->data, pFrame->linesize,
                  0, pFrame->height, dst, dstLinesize);
        emit videoFrameReady(rgbImage.copy());
        av_frame_unref(pFrame);
    }

    return true;
}

bool DecodeWorker::decodeAudioFrame(AVCodecContext *pCodecCtx, SwrContext *pSwrCtx, AVPacket *pPkt, AVFrame *pFrame, AVSampleFormat out_sample_fmt, int out_sample_rate, int out_channels)
{
    int ret = avcodec_send_packet(pCodecCtx, pPkt);
    if (ret < 0)
    {
        qDebug() << "[ERROR]: Error sending audio packet";
        return false;
    }

    while (ret >= 0)
    {
        ret = avcodec_receive_frame(pCodecCtx, pFrame);
        if (ret == AVERROR(EAGAIN) ||  ret == AVERROR_EOF) break;
        else if (ret < 0)
        {
            qDebug() << "[ERROR]: Error receiving audio frame";
            break;
        }

        int max_dst_samples = av_rescale_rnd(swr_get_delay(pSwrCtx, pFrame->sample_rate) + pFrame->nb_samples,
                                             out_sample_rate, pFrame->sample_rate, AV_ROUND_UP);

        uint8_t **dst_data = nullptr;
        int dst_linesize = 0;
        int ret = av_samples_alloc_array_and_samples(&dst_data, &dst_linesize,
                                                     out_channels, max_dst_samples,
                                                     out_sample_fmt, 0);
        if (ret < 0)
        {
            qDebug() << "[ERROR]: Failed to allocate audio buffer" << ret;
            return false;
        }

        ret = swr_convert(pSwrCtx, dst_data, max_dst_samples,
                          const_cast<const uint8_t **>(pFrame->extended_data), pFrame->nb_samples);
        if (ret < 0)
        {
            qDebug() << "[ERROR]: Failed to convert audio" << ret;
            av_freep(&dst_data[0]);
            av_freep(&dst_data);
            return false;
        }

        int dst_bufsize = av_samples_get_buffer_size(&dst_linesize, out_channels, ret, out_sample_fmt, 1);
        if (dst_bufsize < 0)
        {
            qDebug() << "[ERROR]: Failed to get converted audio buffer size" << ret;
            av_freep(&dst_data[0]);
            av_freep(&dst_data);
            return false;
        }

        QByteArray audioData(reinterpret_cast<char *>(dst_data[0]), dst_bufsize);
        emit audioBufferReady(audioData);
        av_freep(&dst_data[0]);
        av_freep(&dst_data);
    }

    return true;
}

void DecodeWorker::convertYUVToRGB(const AVFrame *frame, QImage &outImage)
{

}

void DecodeWorker::convertAudioToS16(const AVFrame *frame, QByteArray &outData)
{

}
