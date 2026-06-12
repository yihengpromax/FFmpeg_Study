#ifndef DECODEWORKER_H
#define DECODEWORKER_H

#include <QObject>
#include <atomic>
#include <QMutex>
#include <QWaitCondition>

extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/imgutils.h>
}

struct AVFormatContext;
struct AVCodecContext;
struct SwsContext;
struct SwrContext;
struct AVFrame;

class DecodeWorker : public QObject
{
    Q_OBJECT
public:
    explicit DecodeWorker(QObject *parent = nullptr);
    ~DecodeWorker();

    void setMediaFile(const QString &path);

    Q_INVOKABLE void start();   // 开始解码（需在目标线程调用）
    Q_INVOKABLE void stop();
    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void seekTo(qint64 timestampMs);

    bool isRunning() const { return m_running.load(); }

signals:
    void videoFrameReady(const QImage &image);
    void audioBufferReady(const QByteArray &data);
    void playbackFinished();
    void durationChanged(qint64 ms);
    void positionChanged(qint64 ms);   // 当前播放位置（毫秒）

private:
    void runDecoding();      // 主解码循环
    bool openMedia();
    bool openInput();
    bool findStreams();
    bool initVideo();
    bool initAudio();
    void cleanup();

    void closeMedia();
    void decodeVideo(AVPacket *pkt);
    void decodeAudio(AVPacket *pkt);
    void convertYUVToRGB(const AVFrame *frame, QImage &outImage);
    void convertAudioToS16(const AVFrame *frame, QByteArray &outData);

    QString m_filePath;
    std::atomic<bool> m_running;
    std::atomic<bool> m_paused;
    std::atomic<qint64> m_seekTarget;  // 毫秒

    QMutex m_mutex;
    QWaitCondition m_cond;

    // FFmpeg 相关
    AVFormatContext *m_formatCtx = nullptr;
    int m_videoStreamIdx = -1;
    int m_audioStreamIdx = -1;
    AVCodecContext *m_videoCodecCtx = nullptr;
    AVCodecContext *m_audioCodecCtx = nullptr;
    SwsContext *m_swsCtx = nullptr;
    SwrContext *m_swrCtx = nullptr;
    AVFrame *m_videoFrame = nullptr;
    AVFrame *m_audioFrame = nullptr;

    // 音视频同步基准（由音频提供，单位毫秒）
    std::atomic<qint64> m_audioClock;
};

#endif // DECODEWORKER_H