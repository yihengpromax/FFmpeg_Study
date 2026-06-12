#ifndef AUDIOOUTPUT_H
#define AUDIOOUTPUT_H

#include <QObject>
#include <QMutex>

QT_BEGIN_NAMESPACE
class QBuffer;
class QAudioSink;
QT_END_NAMESPACE

class AudioOutput : public QObject
{
    Q_OBJECT
public:
    explicit AudioOutput(QObject *parent = nullptr);
    ~AudioOutput();

    void writeData(const QByteArray &data);
    void reset();

    // 获取当前音频播放时钟 (微秒)
    qint64 getPlaybackClock() const;

private:
    QAudioSink *m_audioOutput = nullptr;
    QBuffer *m_audioBuffer = nullptr;
    mutable QMutex m_mutex;
};

#endif // AUDIOOUTPUT_H