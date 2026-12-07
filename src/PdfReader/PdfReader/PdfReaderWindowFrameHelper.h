#pragma once
#include <QObject>
#include <QPointer>
#include <QWidget>
#include <QRect>
#include <QPoint>

/** 为产品自定义标题保留桌面窗口边缘缩放；不创建控件或业务弹窗
*/
class PdfReaderWindowFrameHelper : public QObject
{
public:
    /** 在GUI线程安装只作用于本主窗口的边缘事件过滤
    */
    explicit PdfReaderWindowFrameHelper(QWidget* window);

protected:
    /** 处理边缘调整大小并在失活或丢失按键时释放鼠标
    */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** 把全局鼠标位置转换为该窗口可缩放边缘
    */
    Qt::Edges edges(const QPoint& global) const;
    /** 根据命中边缘设置系统缩放光标
    */
    void cursor(Qt::Edges edges);
    // 借用受控主窗口的弱指针，销毁后过滤器不再访问
    QPointer<QWidget> m_window;
    // 本次窗口边缘拖动命中的方向，无命中时为空
    Qt::Edges m_edges;
    // 开始调整窗口大小时的全局鼠标位置
    QPoint m_pressed;
    // 开始调整大小时的窗口几何，避免逐次移动积累偏差
    QRect m_original;
};