#pragma once
#include "SplitViewerPlatform.h"
class SplitViewerForeignWindowIdentity;

/** 各平台借用窗口的嵌入、同步和恢复
*/
class SplitViewerForeignWindowHelper
{
public:
    /** 取得原容器捕获的ID用于查找稳定记录，不信任可变的foreignId属性
    @param [in] container 嵌入容器
    @return 捕获时的借用ID，可能已失效，原生操作须再检查foreignWindowValid
    */
    static WId capturedWindowId(QWidget* container);

    /** 借用外部句柄创建嵌入容器；句柄或宿主无效时返回空
    @param [in] windowId 借用的外部窗口句柄
    @param [in] parent Qt宿主窗口
    @return 借用外部句柄创建嵌入容器；句柄或宿主无效时返回空
    */
    static QWidget* embedForeignWindow(WId windowId, QWidget* parent);

    /** 同步容器及外部窗口客户区尺寸
    @param [in] container 嵌入容器
    @param [in] geometry 目标几何区域
    */
    static void syncForeignWindow(QWidget* container, const QRect& geometry);

    /** 先恢复外部窗口，再释放Qt容器；不销毁外部进程
    @param [in] container 嵌入容器，可空；调用后不可继续借用
    @param [in] restoreVisibility 是否恢复外部窗口可见性；即将关闭时使用false
    */
    static void detachForeignWindow(QWidget* container, bool restoreVisibility = true);

    /** 查询鼠标下外部顶层窗口；不支持的平台返回零
    @param [in] ownWindowId 本进程宿主句柄
    @return 查询鼠标下外部顶层窗口；不支持的平台返回零
    */
    static WId windowUnderCursor(WId ownWindowId);

    /** 通过平台接口获取嵌入窗口的导出快照
    @param [in] container 嵌入容器
    @return 通过平台接口获取嵌入窗口的导出快照
    */
    static QImage foreignWindowSnapshot(QWidget* container);

    /** 判断是否为可嵌入的外部顶层窗口
    @param [in] id 借用的外部原生窗口句柄，不持有其所有权
    @param [in] own 宿主窗口句柄
    @return 判断是否为可嵌入的外部顶层窗口是否成功
    */
    static bool isExternalWindow(WId id, WId own);

    /** 检查容器借用的窗口是否仍然有效
    @param [in] container 嵌入容器
    @return 检查容器借用的窗口是否仍然有效是否成功
    */
    static bool foreignWindowValid(QWidget* container);

    /** 将脱离宿主的窗口移至指定中心
    @param [in] id 借用的外部原生窗口句柄，不持有其所有权
    @param [in] center 目标中心坐标
    */
    static void moveDetachedWindow(WId id, const QPoint& center);

private:
    /** 查找容器拥有的身份对象，不借用可变属性中的裸指针
    @param [in] container 嵌入容器
    @return 原生身份对象；不存在时为空
    */
    static SplitViewerForeignWindowIdentity* identity(QWidget* container);
};