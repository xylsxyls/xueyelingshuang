#pragma once
#include <QtCore/QString>
#include <stdint.h>
class SplitViewerCoreDocument;

/** 审查问题的独立回归；复用正式产品入口和独立落盘断言
*/
class SplitViewerReviewTests
{
public:
    /** 执行一个已登记的审查回归
    @param [in] id 稳定用例编号
    @param [in] directory 本用例独占证据目录
    @return 全部独立断言通过
    */
    static bool run(int32_t id, const QString& directory);

private:
    /** 通过真实打开和另存验证缺失图片引用与缺失提示
    @param [in] directory 独立素材目录
    @return 补回文件后能够从另存配置恢复
    */
    static bool missingImage(const QString& directory);

    /** 经真实加载、保存及不同工作目录恢复检查路径含义
    @param [in] directory 独立素材目录
    @return 新加载保存绝对路径，旧相对路径以sv目录为基准
    */
    static bool relativeImage(const QString& directory);

    /** 受控交错其他叶子变更与已接纳图片完成，检查旧结果隔离
    @param [in] directory 独立素材目录
    @return 跨叶变更不丢图，同叶取消不接纳旧图
    */
    static bool imageIsolation(const QString& directory);

    /** 经真实加载入口保存尚未创建窗口的视频
    @param [in] directory 独立素材目录
    @return 落盘文件包含接纳的视频路径，关闭回收所属请求
    */
    static bool pendingVideo(const QString& directory);

    /** 独立平滑缩放参考、源版本、尺寸与内存预算检查
    @return 重复缩图复用像素且预算和质量正确
    */
    static bool renderCache();

    /** 启动真实AccountTask并保持旧版旁路锁，检查设备文件仍然可用
    @param [in] directory 独立身份文件目录
    @return 自动创建有效设备且取消收敛，原坏文件不被覆盖
    */
    static bool devicePublication(const QString& directory);

    /** 独立屏幕矩形检查极值恢复及合法负坐标保留
    @return 屏外回到可用区，合法多屏位置不变
    */
    static bool windowGeometry();

    /** 保存测试文档为实际PNG配置包
    @param [in] path 输出路径
    @param [in] document 待保存文档
    @return 已成功写入并提交
    */
    static bool writeDocument(const QString& path, const SplitViewerCoreDocument& document);

    /** 重复封装必须取出最后提交的配置，失败不改变输出
    @return 新配置替换旧块且支持输入输出别名
    */
    static bool packageReplacement();
};