#pragma once
#include <QPushButton>

class QPaintEvent;

/** 采用产品效果图配色的标准 Qt 按钮 */
class BatchPrinterButton : public QPushButton
{
public:
    /** 初始化产品按钮的字体、尺寸和状态颜色
    @param [in] parent Qt父控件
    */
    explicit BatchPrinterButton(QWidget* parent = nullptr);
    /** 设置主要操作的蓝色样式
    @param [in] primary 是否主要按钮
    */
    void setPrimary(bool primary);
    /** 返回包含左右留白的文字尺寸，避免预览按钮文字被裁掉 */
    QSize sizeHint() const override;
    /** 最小尺寸与绘制文字需要的尺寸一致 */
    QSize minimumSizeHint() const override;

protected:
    /** 按产品效果图绘制按钮，避免QtControls旧版状态QSS覆盖产品配色
    @param [in] event Qt绘制事件
    */
    void paintEvent(QPaintEvent* event) override;

private:
    bool m_primary;
};