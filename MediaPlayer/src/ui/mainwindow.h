#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QThread>
#include <QImage>

class VideoWidget;
class DecodeWorker;

QT_BEGIN_NAMESPACE
class QPushButton;
class QSlider;
class QLabel;
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    void onOpenFile();
    void onPlay();
    void onPause();
    void onStop();
    void onSeek(int pos);
    void onVideoFrameReady(const QImage &image);
    void onAudioBufferReady(const QByteArray &data);
    void onPlaybackFinished();
    void onDurationChanged(qint64 ms);
    void onPositionChanged(qint64 pos);

private:
    void createUI();
    void startPlayback(const QString &filePath);

    VideoWidget *m_videoWidget = nullptr;
    QPushButton *m_openBtn = nullptr;
    QPushButton *m_playBtn = nullptr;
    QPushButton *m_pauseBtn = nullptr;
    QPushButton *m_stopBtn = nullptr;
    QSlider *m_seekSlider = nullptr;
    QLabel *m_timeLabel = nullptr;

    QThread m_decodeThread;
    DecodeWorker *m_decodeWorker = nullptr;
};

#endif // MAINWINDOW_H