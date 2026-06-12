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
    closeMedia();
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
    runDecoding();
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

bool DecodeWorker::openMedia()
{
    if (!openInput())
        return false;

    if (!findStreams())
        return false;

    if (m_videoStreamIdx >= 0 && !initVideo())
    {
        cleanup();
        return false;
    }

    if (m_audioStreamIdx >= 0 && !initAudio())
    {
        cleanup();
        return false;
    }

    qint64 durationMs = 0;
    if (m_formatCtx->duration != AV_NOPTS_VALUE)
    {
        durationMs = m_formatCtx->duration / (AV_TIME_BASE / 1000);
    }
    emit durationChanged(durationMs);

    return true;
}

bool DecodeWorker::openInput()
{
    m_formatCtx = avformat_alloc_context();
    if (!m_formatCtx)
    {
        qCritical() << "Cannot allocate format context";
        return false;
    }

    if (avformat_open_input(&m_formatCtx, m_filePath.toUtf8().constData(), nullptr, nullptr) < 0)
    {
        qCritical() << "Cannot open file:" << m_filePath;
        return false;
    }

    if (avformat_find_stream_info(m_formatCtx, nullptr) < 0)
    {
        qCritical() << "Cannot find stream info";
        return false;
    }

    return true;
}

bool DecodeWorker::findStreams()
{
    m_videoStreamIdx = -1;
    m_audioStreamIdx = -1;

    for (unsigned int i = 0; i < m_formatCtx->nb_streams; ++i)
    {
        AVCodecParameters *par = m_formatCtx->streams[i]->codecpar;
        if (par->codec_type == AVMEDIA_TYPE_VIDEO && m_videoStreamIdx < 0)
        {
            m_videoStreamIdx = i;
        }
        else if (par->codec_type == AVMEDIA_TYPE_AUDIO && m_audioStreamIdx < 0)
        {
            m_audioStreamIdx = i;
        }
    }

    if (m_videoStreamIdx < 0 && m_audioStreamIdx < 0)
    {
        qCritical() << "No video or audio stream found";
        return false;
    }

    return true;
}

bool DecodeWorker::initVideo()
{
    AVCodecParameters *par = m_formatCtx->streams[m_videoStreamIdx]->codecpar;
    const AVCodec *codec = avcodec_find_decoder(par->codec_id);
    if (!codec) {
        qCritical() << "Video codec not found";
        return false;
    }

    m_videoCodecCtx = avcodec_alloc_context3(codec);
    if (!m_videoCodecCtx)
    {
        qCritical() << "Cannot allocate video codec context";
        return false;
    }

    if (avcodec_parameters_to_context(m_videoCodecCtx, par) < 0)
    {
        qCritical() << "avcodec_parameters_to_context failed for video";
        return false;
    }

    if (avcodec_open2(m_videoCodecCtx, codec, nullptr) < 0)
    {
        qCritical() << "Cannot open video codec";
        return false;
    }

    m_videoFrame = av_frame_alloc();
    if (!m_videoFrame)
    {
        qCritical() << "Cannot allocate video frame";
        return false;
    }

    m_videoFrame->format = AV_PIX_FMT_YUV420P;
    m_videoFrame->width = m_videoCodecCtx->width;
    m_videoFrame->height = m_videoCodecCtx->height;
    if (av_frame_get_buffer(m_videoFrame, 1) < 0)
    {
        qCritical() << "Cannot allocate video frame buffer";
        return false;
    }

    av_log(nullptr, AV_LOG_INFO, "======================== File Information =================\n");
    av_dump_format(m_formatCtx, 0, m_filePath.toUtf8().constData(), 0);
    av_log(nullptr, AV_LOG_INFO, "======================== File Information END=================\n");

    m_swsCtx = sws_getContext(
        m_videoCodecCtx->width, m_videoCodecCtx->height, m_videoCodecCtx->pix_fmt,
        m_videoCodecCtx->width, m_videoCodecCtx->height, AV_PIX_FMT_RGB32,
        SWS_BICUBIC, nullptr, nullptr, nullptr);

    if (!m_swsCtx)
    {
        qCritical() << "Cannot create sws context";
        return false;
    }

    return true;
}

bool DecodeWorker::initAudio()
{
    AVCodecParameters *par = m_formatCtx->streams[m_audioStreamIdx]->codecpar;
    const AVCodec *codec = avcodec_find_decoder(par->codec_id);
    if (!codec)
    {
        qCritical() << "Audio codec not found";
        return false;
    }

    m_audioCodecCtx = avcodec_alloc_context3(codec);
    if (!m_audioCodecCtx) {
        qCritical() << "Cannot allocate audio codec context";
        return false;
    }

    if (avcodec_parameters_to_context(m_audioCodecCtx, par) < 0)
    {
        qCritical() << "avcodec_parameters_to_context failed for audio";
        return false;
    }

    if (avcodec_open2(m_audioCodecCtx, codec, nullptr) < 0)
    {
        qCritical() << "Cannot open audio codec";
        return false;
    }

    m_audioFrame = av_frame_alloc();
    if (!m_audioFrame)
    {
        qCritical() << "Cannot allocate audio frame";
        return false;
    }

    AVChannelLayout out_ch_layout;
    av_channel_layout_default(&out_ch_layout, 2);

    if (swr_alloc_set_opts2(&m_swrCtx,
                            &out_ch_layout, AV_SAMPLE_FMT_S16, 44100,
                            &m_audioCodecCtx->ch_layout, m_audioCodecCtx->sample_fmt,
                            m_audioCodecCtx->sample_rate, 0, nullptr) < 0 ||
        swr_init(m_swrCtx) < 0)
    {
        qCritical() << "Cannot initialize resampler";
        return false;
    }

    return true;
}

void DecodeWorker::cleanup()
{
    if (m_swrCtx)
    {
        swr_free(&m_swrCtx);
    }
    if (m_audioFrame)
    {
        av_frame_free(&m_audioFrame);
    }
    if (m_audioCodecCtx)
    {
        avcodec_free_context(&m_audioCodecCtx);
    }
    if (m_swsCtx)
    {
        sws_freeContext(m_swsCtx);
    }
    if (m_videoFrame)
    {
        av_frame_free(&m_videoFrame);
    }
    if (m_videoCodecCtx)
    {
        avcodec_free_context(&m_videoCodecCtx);
    }
    if (m_formatCtx)
    {
        avformat_close_input(&m_formatCtx);
    }
}

// bool DecodeWorker::openMedia()
// {
//     // 1. 打开文件
//     m_formatCtx = avformat_alloc_context();
//     if (avformat_open_input(&m_formatCtx, m_filePath.toUtf8().constData(), nullptr, nullptr) != 0)
//     {
//         qCritical() << "Cannot open file:" << m_filePath;
//         return false;
//     }
//     if (avformat_find_stream_info(m_formatCtx, nullptr) < 0)
//     {
//         qCritical() << "Cannot find stream info";
//         avformat_close_input(&m_formatCtx);
//         return false;
//     }

//     // 2. 查找视频流和音频流
//     m_videoStreamIdx = -1;
//     m_audioStreamIdx = -1;
//     for (unsigned int i = 0; i < m_formatCtx->nb_streams; ++i)
//     {
//         AVCodecParameters *par = m_formatCtx->streams[i]->codecpar;
//         if (par->codec_type == AVMEDIA_TYPE_VIDEO && m_videoStreamIdx == -1)
//         {
//             m_videoStreamIdx = i;
//         }
//         else if (par->codec_type == AVMEDIA_TYPE_AUDIO && m_audioStreamIdx == -1)
//         {
//             m_audioStreamIdx = i;
//         }
//     }

//     if (m_videoStreamIdx == -1 && m_audioStreamIdx == -1)
//     {
//         qCritical() << "No video or audio stream found";
//         avformat_close_input(&m_formatCtx);
//         return false;
//     }

//     // 3. 初始化视频解码器
//     if (m_videoStreamIdx != -1)
//     {
//         const AVCodec *codec = nullptr;
//         AVCodecParameters *par = m_formatCtx->streams[m_videoStreamIdx]->codecpar;

//         m_videoCodecCtx = avcodec_alloc_context3(nullptr);
//         if (m_videoCodecCtx)
//         {
//             if (avcodec_parameters_to_context(m_videoCodecCtx, par) < 0)
//             {
//                 av_log(nullptr, AV_LOG_ERROR, "avcodec_parameters_to_context function exec failed.\n");
//                 avformat_close_input(&m_formatCtx);
//                 return false;
//             }

//             codec = avcodec_find_decoder(par->codec_id);
//             if (!codec)
//             {
//                 av_log(nullptr, AV_LOG_ERROR, "Video codec not found\n");
//                 avformat_close_input(&m_formatCtx);
//                 return false;
//             }
//         }
//         else
//         {
//             av_log(nullptr, AV_LOG_ERROR, "Input codec context is nullptr.\n");
//             return false;
//         }

//         // 打开解码器
//         if (avcodec_open2(m_videoCodecCtx, codec, nullptr) < 0)
//         {
//             av_log(nullptr, AV_LOG_ERROR, "Cannot open video codec\n");
//             return false;
//         }

//         // 分配视频帧
//         m_videoFrame = av_frame_alloc();
//         if (!m_videoFrame)
//         {
//             av_log(nullptr, AV_LOG_ERROR, "Cannot allocate video frame\n");
//             return false;
//         }

//         unsigned char* out_buffer = (unsigned char *)av_malloc(av_image_get_buffer_size(AV_PIX_FMT_YUV420P,
//                                                                           m_videoCodecCtx->width, m_videoCodecCtx->height, 1));

//         // 将frame与buffer绑定
//         av_image_fill_arrays(m_videoFrame->data, m_videoFrame->linesize, out_buffer,
//                              AV_PIX_FMT_YUV420P, m_videoCodecCtx->width, m_videoCodecCtx->height, 1);

//         // 打印视频文件的信息
//         av_log(nullptr, AV_LOG_INFO, "======================== File Information =================\n");
//         av_dump_format(m_formatCtx, 0, m_filePath.toUtf8().data(), 0);
//         av_log(nullptr, AV_LOG_INFO, "======================== File Information END=================\n");

//         // 初始化色彩转换上下文 (YUV -> RGB32)
//         m_swsCtx = sws_getContext(m_videoCodecCtx->width, m_videoCodecCtx->height,
//                                   m_videoCodecCtx->pix_fmt,
//                                   m_videoCodecCtx->width, m_videoCodecCtx->height,
//                                   AV_PIX_FMT_YUV420P, SWS_BICUBIC, nullptr, nullptr, nullptr);
//         if (!m_swsCtx)
//         {
//             av_log(nullptr, AV_LOG_ERROR, "Cannot create sws context\n");
//             return false;
//         }
//     }

//     // 4. 初始化音频解码器
//     if (m_audioStreamIdx != -1)
//     {
//         AVCodecParameters *par = m_formatCtx->streams[m_audioStreamIdx]->codecpar;
//         const AVCodec *codec = avcodec_find_decoder(par->codec_id);
//         if (!codec)
//         {
//             qCritical() << "Audio codec not found";
//             return false;
//         }
//         m_audioCodecCtx = avcodec_alloc_context3(codec);
//         avcodec_parameters_to_context(m_audioCodecCtx, par);
//         if (avcodec_open2(m_audioCodecCtx, codec, nullptr) < 0)
//         {
//             qCritical() << "Cannot open audio codec";
//             return false;
//         }
//         m_audioFrame = av_frame_alloc();
//         if (!m_audioFrame)
//         {
//             qCritical() << "Cannot allocate audio frame";
//             return false;
//         }

//         // 初始化音频重采样上下文 (转换为 44100Hz, 2通道, S16)
//         AVChannelLayout out_ch_layout = AV_CHANNEL_LAYOUT_STEREO;
//         const AVChannelLayout *in_ch_layout = &m_audioCodecCtx->ch_layout;
//         int out_sample_rate = 44100;
//         enum AVSampleFormat out_sample_fmt = AV_SAMPLE_FMT_S16;
//         int ret = swr_alloc_set_opts2(&m_swrCtx, &out_ch_layout, out_sample_fmt, out_sample_rate,
//                                       in_ch_layout, m_audioCodecCtx->sample_fmt,
//                                       m_audioCodecCtx->sample_rate, 0, nullptr);
//         if (!ret || swr_init(m_swrCtx) < 0)
//         {
//             qCritical() << "Cannot create swr context";
//             return false;
//         }
//     }

//     // 5. 发送总时长信号
//     qint64 durationMs = m_formatCtx->duration / (AV_TIME_BASE / 1000);
//     emit durationChanged(durationMs);
//     return true;
// }

void DecodeWorker::closeMedia()
{
    if (m_swsCtx) {
        sws_freeContext(m_swsCtx);
        m_swsCtx = nullptr;
    }
    if (m_swrCtx) {
        swr_free(&m_swrCtx);
    }
    if (m_videoFrame) {
        av_frame_free(&m_videoFrame);
    }
    if (m_audioFrame) {
        av_frame_free(&m_audioFrame);
    }
    if (m_videoCodecCtx) {
        avcodec_free_context(&m_videoCodecCtx);
    }
    if (m_audioCodecCtx) {
        avcodec_free_context(&m_audioCodecCtx);
    }
    if (m_formatCtx) {
        avformat_close_input(&m_formatCtx);
    }
    m_videoStreamIdx = -1;
    m_audioStreamIdx = -1;
}

void DecodeWorker::runDecoding()
{
    if (!openMedia())
    {
        emit playbackFinished();
        return;
    }

    AVPacket *pkt = av_packet_alloc();
    if (!pkt)
    {
        emit playbackFinished();
        closeMedia();
        return;
    }

    qint64 lastPosEmit = 0;
    while (m_running)
    {
        // 处理暂停
        if (m_paused)
        {
            QMutexLocker locker(&m_mutex);
            m_cond.wait(&m_mutex);
            continue;
        }

        // 处理跳转
        if (m_seekTarget >= 0)
        {
            qint64 seekTarget = m_seekTarget * 1000; // ms -> AV_TIME_BASE
            int stmIdx = (m_videoStreamIdx != -1) ? m_videoStreamIdx : m_audioStreamIdx;
            int64_t seekPos = av_rescale_q(seekTarget, av_make_q(1, AV_TIME_BASE), m_formatCtx->streams[stmIdx]->time_base);
            if (av_seek_frame(m_formatCtx, -1, seekPos, AVSEEK_FLAG_BACKWARD) < 0)
            {
                qWarning() << "Seek failed";
            }
            else
            {
                if (m_videoCodecCtx) avcodec_flush_buffers(m_videoCodecCtx);
                if (m_audioCodecCtx) avcodec_flush_buffers(m_audioCodecCtx);
                m_audioClock = (qint64)m_seekTarget;
            }
            m_seekTarget = -1;
        }

        // 读取包
        int ret = av_read_frame(m_formatCtx, pkt);
        if (ret < 0)
        {
            if (ret == AVERROR_EOF)
            {
                qDebug() << "==============";
                break; // 播放结束
            }
            continue; // 其他错误忽略
        }

        if (pkt->stream_index == m_videoStreamIdx)
        {
            decodeVideo(pkt);
        }
        else if (pkt->stream_index == m_audioStreamIdx)
        {
            decodeAudio(pkt);
        }
        av_packet_unref(pkt);

        // 发送当前播放位置（每秒最多10次）
        qint64 now = m_audioClock.load();
        if (now - lastPosEmit > 100)
        {
            emit positionChanged(now);
            lastPosEmit = now;
        }
    }

    av_packet_free(&pkt);
    closeMedia();
    emit playbackFinished();
}

void DecodeWorker::decodeVideo(AVPacket *pkt)
{
    if (!m_videoCodecCtx) return;

    avcodec_send_packet(m_videoCodecCtx, pkt);
    while (avcodec_receive_frame(m_videoCodecCtx, m_videoFrame) == 0)
    {
        qDebug() << "=-====================";
        // 计算 PTS (毫秒)
        int64_t pts = m_videoFrame->best_effort_timestamp;
        if (pts == AV_NOPTS_VALUE)
        {
            pts = m_videoFrame->pts;
        }
        AVRational tb = m_formatCtx->streams[m_videoStreamIdx]->time_base;
        int64_t ptsMs = av_rescale_q(pts, tb, AVRational{1, 1000});

        // 简单的音视频同步：如果视频帧超前于音频时钟，则等待
        while (ptsMs > m_audioClock.load() && !m_paused && m_running)
        {
            QThread::msleep(1);
        }

        // 转换为 RGB 图像
        QImage rgbImage(m_videoCodecCtx->width, m_videoCodecCtx->height, QImage::Format_RGB32);
        uint8_t *dst_data[1] = { rgbImage.bits() };
        int dst_linesize[1] = { (int)rgbImage.bytesPerLine() };
        sws_scale(m_swsCtx, m_videoFrame->data, m_videoFrame->linesize,
                  0, m_videoCodecCtx->height, dst_data, dst_linesize);
        emit videoFrameReady(rgbImage);
    }
}

void DecodeWorker::decodeAudio(AVPacket *pkt)
{
    if (!m_audioCodecCtx) return;

    avcodec_send_packet(m_audioCodecCtx, pkt);
    while (avcodec_receive_frame(m_audioCodecCtx, m_audioFrame) == 0)
    {
        // 计算 PTS 作为音频时钟
        int64_t pts = m_audioFrame->pts;
        if (pts == AV_NOPTS_VALUE)
        {
            pts = m_audioFrame->best_effort_timestamp;
        }
        AVRational tb = m_formatCtx->streams[m_audioStreamIdx]->time_base;
        int64_t ptsMs = av_rescale_q(pts, tb, AVRational{1, 1000});
        m_audioClock = ptsMs;

        // 重采样到 44100Hz, 立体声, S16
        int out_nb_samples = swr_get_out_samples(m_swrCtx, m_audioFrame->nb_samples);
        int max_out_size = out_nb_samples * 2 * 2; // 2ch * 2 bytes/sample
        QByteArray pcmData(max_out_size, Qt::Uninitialized);
        uint8_t *out_buffer = reinterpret_cast<uint8_t*>(pcmData.data());
        int out_samples = swr_convert(m_swrCtx, &out_buffer, out_nb_samples,
                                      (const uint8_t**)m_audioFrame->data, m_audioFrame->nb_samples);
        if (out_samples > 0)
        {
            int data_size = out_samples * 2 * 2; // 2 channels * 2 bytes
            pcmData.resize(data_size);
            emit audioBufferReady(pcmData);
        }
    }
}