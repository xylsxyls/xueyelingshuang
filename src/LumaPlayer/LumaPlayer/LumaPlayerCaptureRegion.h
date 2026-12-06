#pragma once
#include "QtControls/Widget.h"
#include <QImage>
#include <QRect>

/** 静态预览区域编辑器；拖动内部移动，拖动四角缩放，空白处重新框选
*/
class LumaPlayerCaptureRegion : public Widget
{
public:
    /** 创建预览控件
    @param [in] parent Qt父控件
    */
    explicit LumaPlayerCaptureRegion(QWidget* parent);

    /** 更换预览并重置选区
    @param [in] image 拥有像素的不可变预览
    @param [in] editable 是否允许选择子区域
    */
    void setImage(const QImage& image, bool editable);

    /** 取得原图像素矩形，宽高向内取偶数，不越界
    @return 原像素矩形，无法编码时为空
    */
    QRect selection() const;

protected:
    /** 绘制预览和选区
    @param [in] event Qt绘制事件
    */
    virtual void paintEvent(QPaintEvent* event);

    /** 开始拖动、缩放或重新选择
    @param [in] event Qt鼠标事件
    */
    virtual void mousePressEvent(QMouseEvent* event);

    /** 更新限制在原图内的选区
    @param [in] event Qt鼠标事件
    */
    virtual void mouseMoveEvent(QMouseEvent* event);

    /** 完成选择
    @param [in] event Qt鼠标事件
    */
    virtual void mouseReleaseEvent(QMouseEvent* event);

private:
    /** 计算等比例预览绘制区域
    @return 控件坐标矩形
    */
    QRect imageRect() const;

    /** 控件坐标映射为限制在原图范围内的坐标
    @param [in] point 控件坐标
    @return 原图像素坐标
    */
    QPoint sourcePoint(const QPoint& point) const;

private:
    // 预览图像，隐式共享
    QImage m_image;
    // 当前原像素选区
    QRect m_selection;
    // 按下时选区
    QRect m_pressedSelection;
    // 按下原像素坐标
    QPoint m_pressedPoint;
    // 缩放固定角
    QPoint m_anchor;
    // 0无拖动、1移动、2缩放或重选
    int m_drag;
    // 是否允许编辑
    bool m_editable;
};