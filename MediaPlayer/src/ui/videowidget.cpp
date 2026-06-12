#include "videowidget.h"
#include <QPainter>

VideoWidget::VideoWidget(QWidget *parent) : QOpenGLWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void VideoWidget::updateFrame(const QImage &frame)
{
    QMutexLocker locker(&m_mutex);
    m_currentFrame = frame.copy(); // 深拷贝以保证线程安全
    update(); // 触发重绘
}

void VideoWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QMutexLocker locker(&m_mutex);
    if (!m_currentFrame.isNull())
    {
        QRect rect = this->rect();
        QImage scaled = m_currentFrame.scaled(rect.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPoint topLeft = QPoint((rect.width() - scaled.width()) / 2,
                                (rect.height() - scaled.height()) / 2);
        painter.drawImage(topLeft, scaled);
    }
    else
    {
        painter.fillRect(rect(), Qt::black);
    }
}