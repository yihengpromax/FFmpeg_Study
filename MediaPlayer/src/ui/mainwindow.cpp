#include "mainwindow.h"
#include "videowidget.h"
#include "../utils/decodeworker.h"
#include "../utils/audiooutput.h"

#include <QFileDialog>
#include <QPushButton>
#include <QSlider>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QStatusBar>
#include <QMessageBox>

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    createUI();

    m_decodeWorker = new DecodeWorker();
    m_decodeWorker->moveToThread(&m_decodeThread);

    // 连接信号槽
    connect(&m_decodeThread, &QThread::finished, m_decodeWorker, &QObject::deleteLater);
    connect(m_decodeWorker, &DecodeWorker::videoFrameReady, this, &MainWindow::onVideoFrameReady);
    connect(m_decodeWorker, &DecodeWorker::audioBufferReady, this, &MainWindow::onAudioBufferReady);
    connect(m_decodeWorker, &DecodeWorker::playbackFinished, this, &MainWindow::onPlaybackFinished);
    connect(m_decodeWorker, &DecodeWorker::durationChanged, this, &MainWindow::onDurationChanged);
    connect(m_decodeWorker, &DecodeWorker::positionChanged, this, &MainWindow::onPositionChanged);
    connect(m_seekSlider, &QSlider::sliderMoved, this, &MainWindow::onSeek);

    m_decodeThread.start();
}

MainWindow::~MainWindow()
{
    if (m_decodeWorker)
    {
        m_decodeWorker->stop();
    }
    m_decodeThread.quit();
    m_decodeThread.wait();
}

void MainWindow::createUI()
{
    resize(800, 600);
    m_videoWidget = new VideoWidget(this);
    setCentralWidget(m_videoWidget);

    m_openBtn = new QPushButton("打开", this);
    m_playBtn = new QPushButton("播放", this);
    m_pauseBtn = new QPushButton("暂停", this);
    m_stopBtn = new QPushButton("停止", this);
    m_seekSlider = new QSlider(Qt::Horizontal, this);
    m_seekSlider->setRange(0, 0);
    m_timeLabel = new QLabel("0:00 / 0:00", this);

    QHBoxLayout *controlLayout = new QHBoxLayout;
    controlLayout->addWidget(m_openBtn);
    controlLayout->addWidget(m_playBtn);
    controlLayout->addWidget(m_pauseBtn);
    controlLayout->addWidget(m_stopBtn);
    controlLayout->addWidget(m_seekSlider);
    controlLayout->addWidget(m_timeLabel);

    QWidget *controlWidget = new QWidget(this);
    controlWidget->setLayout(controlLayout);
    statusBar()->addWidget(controlWidget);

    connect(m_openBtn, &QPushButton::clicked, this, &MainWindow::onOpenFile);
    connect(m_playBtn, &QPushButton::clicked, this, &MainWindow::onPlay);
    connect(m_pauseBtn, &QPushButton::clicked, this, &MainWindow::onPause);
    connect(m_stopBtn, &QPushButton::clicked, this, &MainWindow::onStop);
}

void MainWindow::onOpenFile()
{
    QString path = QFileDialog::getOpenFileName(this, "选择媒体文件", "",
                                                "媒体文件 (*.mp4 *.mkv *.avi *.mov *.flv *.ts)");
    if (!path.isEmpty())
    {
        startPlayback(path);
    }
}

void MainWindow::startPlayback(const QString &filePath)
{
    if (m_decodeWorker->isRunning())
    {
        m_decodeWorker->stop();
    }
    // 停止后等待一小段时间确保线程清理完成
    QThread::sleep(1);
    m_decodeWorker->setMediaFile(filePath);
    onSeek(0);
    QMetaObject::invokeMethod(m_decodeWorker, "start", Qt::QueuedConnection);
}

void MainWindow::onPlay()
{
    QMetaObject::invokeMethod(m_decodeWorker, "play", Qt::QueuedConnection);
}

void MainWindow::onPause()
{
    QMetaObject::invokeMethod(m_decodeWorker, "pause", Qt::QueuedConnection);
}

void MainWindow::onStop()
{
    QMetaObject::invokeMethod(m_decodeWorker, "stop", Qt::QueuedConnection);
}

void MainWindow::onSeek(int pos)
{
    QMetaObject::invokeMethod(m_decodeWorker, "seekTo", Qt::QueuedConnection, Q_ARG(qint64, pos));
}

void MainWindow::onVideoFrameReady(const QImage &image)
{
    m_videoWidget->updateFrame(image);
}

void MainWindow::onAudioBufferReady(const QByteArray &data)
{
    // 音频输出对象为全局单例，此处直接调用静态方法
    // 实际项目中应该使用依赖注入，这里简单实现
    static AudioOutput audioOut;
    audioOut.writeData(data);
}

void MainWindow::onPlaybackFinished()
{
    statusBar()->showMessage("播放结束", 2000);
}

void MainWindow::onDurationChanged(qint64 ms)
{
    m_seekSlider->setRange(0, ms);
    qint64 seconds = ms / 1000;
    qint64 minutes = seconds / 60;
    seconds = seconds % 60;
    m_timeLabel->setText(QString("0:00 / %1:%2").arg(minutes).arg(seconds, 2, 10, QChar('0')));
}

void MainWindow::onPositionChanged(qint64 pos)
{
    if (!m_seekSlider->isSliderDown())
    {
        m_seekSlider->setValue(pos);
    }
    qint64 seconds = pos / 1000;
    qint64 minutes = seconds / 60;
    seconds = seconds % 60;
    qint64 totalSec = m_seekSlider->maximum() / 1000;
    qint64 totalMin = totalSec / 60;
    totalSec = totalSec % 60;
    m_timeLabel->setText(QString("%1:%2 / %3:%4")
                             .arg(minutes).arg(seconds, 2, 10, QChar('0'))
                             .arg(totalMin).arg(totalSec, 2, 10, QChar('0')));
}