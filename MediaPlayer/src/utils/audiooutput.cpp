#include "audiooutput.h"

#include <QAudioFormat>
#include <QDebug>
#include <QThread>
#include <QAudioOutput>
#include <QBuffer>
#include <QMediaDevices>
#include <QAudioDevice>
#include <QAudioSink>

AudioOutput::AudioOutput(QObject *parent) : QObject(parent)
{
    QAudioFormat format;
    format.setSampleRate(44100);
    format.setChannelCount(2);
    format.setSampleFormat(QAudioFormat::Int16);

    // QAudioDeviceInfo info = QAudioDevice::defaultOutputDevice();
    QAudioDevice dev = QMediaDevices::defaultAudioOutput();

    if (!dev.isFormatSupported(format))
    {
        qWarning() << "Raw PCM format not supported, using nearest";
        format = dev.preferredFormat();
    }
    QAudioSink* audiosink = new QAudioSink(dev, format, this);
    QIODevice *io = audiosink->start();
    m_audioBuffer = new QBuffer(this);
    m_audioBuffer->open(QIODevice::ReadWrite);
    io->write(m_audioBuffer->buffer());
}

AudioOutput::~AudioOutput()
{
    if (m_audioOutput)
    {
        m_audioOutput->stop();
    }
}

void AudioOutput::writeData(const QByteArray &data)
{
    QMutexLocker locker(&m_mutex);
    if (m_audioBuffer && m_audioOutput && m_audioOutput->state() != QAudio::StoppedState)
    {
        m_audioBuffer->write(data);
        // 简单的缓冲控制：如果积压太多，就等待一下（避免内存无限增长）
        while (m_audioBuffer->size() > 1024 * 1024) // 1MB 阈值
        {
            locker.unlock();
            QThread::msleep(10);
            locker.relock();
        }
    }
}

void AudioOutput::reset()
{
    QMutexLocker locker(&m_mutex);
    if (m_audioOutput)
    {
        m_audioOutput->stop();
        m_audioBuffer->buffer().clear();
        m_audioOutput->start(m_audioBuffer);
    }
}

qint64 AudioOutput::getPlaybackClock() const
{
    QMutexLocker locker(&m_mutex);
    if (m_audioOutput && m_audioOutput->state() == QAudio::ActiveState)
    {
        // 返回已播放的微秒数
        return m_audioOutput->processedUSecs();
    }
    return 0;
}