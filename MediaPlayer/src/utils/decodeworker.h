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
#include <libavutil/time.h>
}

#define OUTPUT_WIDTH 800
#define OUTPUT_HEIGHT 600

class DecodeWorker : public QObject
{
    Q_OBJECT
public:
    explicit DecodeWorker(QObject *parent = nullptr);
    ~DecodeWorker();

    void setMediaFile(const QString &path);

    Q_INVOKABLE void start();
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
    bool initDecoder(AVFormatContext *pFormatCtx, AVCodecContext **pCodecCtx, int *stmIdx, AVMediaType mediaType);
    bool decodeVideoFrame(AVCodecContext *pCodecCtx, SwsContext* swsCtx, AVPacket *pPkt, AVFrame *pFrame,
                          double timeBase, double startTime);
    bool decodeAudioFrame(AVCodecContext *pCodecCtx, SwrContext* pSwrCtx, AVPacket *pPkt, AVFrame* pFrame, AVSampleFormat out_sample_fmt,
                          int out_sample_rate, int out_channels);
    bool playVideo(const QString& sFile);


    void convertYUVToRGB(const AVFrame *frame, QImage &outImage);
    void convertAudioToS16(const AVFrame *frame, QByteArray &outData);

    QString m_filePath;
    std::atomic<bool> m_running;
    std::atomic<bool> m_paused;
    std::atomic<qint64> m_seekTarget;  // 毫秒

    QMutex m_mutex;
    QWaitCondition m_cond;

    // 音视频同步基准（由音频提供，单位毫秒）
    std::atomic<qint64> m_audioClock;
};

#endif // DECODEWORKER_H