#pragma once
#include <QtCore/QCache>
#include <QtGui/QImage>
#include <QtCore/QVector>
#include <atomic>

/** GUI线程专用平滑缩图缓存，按源图版本和目标尺寸区分，内存预算含全部留存缩图
*/
class SplitViewerRenderCache
{
public:
    /** 设置缓存总预算；过大的单张缩图仍可绘制但不留存
    @param [in] maximumKiB 缓存预算，KiB，负数按0处理
    */
    explicit SplitViewerRenderCache(int maximumKiB);

    /** 取得与Qt平滑缩放相同的缩图，重复绘制复用隐式共享像素
    @param [in] source 原图，cacheKey改变时不会误用旧结果
    @param [in] size 目标像素尺寸
    @return 缩图，输入无效时为空
    */
    QImage scaled(const QImage& source, const QSize& size);

    /** 在解码线程生成平滑半尺寸层级，达到内存预算或取消时停止。
    @param [in] source 已成功解码的原图
    @param [in] threshold 开始预滤波的最小长边
    @param [in] minimumEdge 最小预览层级的长边
    @param [in,out] budgetKiB 减去实际生成层级占用后的剩余容量
    @param [in] exit 后台任务停止标志
    @return 从大到小排列的预览，不修改原图
    */
    static QVector<QImage> buildLevels(const QImage& source, int threshold, int minimumEdge,
        int& budgetKiB, const std::atomic<bool>& exit);

    /** 将后台生成的预览交付给画布，与普通缩图共用一份总预算。
    @param [in] source 同一份原图
    @param [in] levels buildLevels返回的图像
    */
    void storeLevels(const QImage& source, const QVector<QImage>& levels);

    /** 选择能够覆盖目标像素的最小层级；缓存缺失时使用原图。
    @param [in] source 原图
    @param [in] target 绘制目标尺寸
    @return 隐式共享的只读像素
    */
    QImage sample(const QImage& source, const QSize& target);

    /** 查询实际留存缩图的内存计费，供预算诊断与回归检查
    @return 当前缓存占用，KiB
    */
    int costKiB() const;

private:
    // QCache拥有图像对象；返回的QImage值通过隐式共享独立管理像素寿命
    QCache<QString, QImage> m_images;
};