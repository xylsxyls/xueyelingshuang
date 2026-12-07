#pragma once
#include <QtCore/QString>
#include <QtCore/QtGlobal>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
class SplitViewerTestWindow;

/** 受控原生窗口的层叠、身份和无响应抓屏回归；不操作用户窗口
*/
class SplitViewerNativeReviewTests
{
public:
    /** 在独立用例目录执行真实原生窗口场景
    @param [in] id 用例250—253
    @param [in] directory 本用例专属目录
    @return 身份、像素或响应预算全部满足
    */
    static bool run(int id, const QString& directory);

    /** Test独占子进程入口：蓝色窗口，只有WM_PRINT故意延迟，20秒自行结束
    @param [in] marker 向父测试报告自身窗口ID的文件
    @return 进程退出码
    */
    static int runProbe(const QString& marker);

private:
    /** 经真实LumaPlayer、产品加载及另存图片入口核对导出文件的视频四象限像素
    @param [in] directory 本用例素材及导出目录，需有效LUMAPLAYER环境
    @return 导出PNG确有原生视频画面，关闭所属播放器且无产品错误
    */
    static bool videoExport(const QString& directory);

    /** 通过产品托管的句柄输入框嵌入受控窗口
    @param [in,out] window 产品窗口
    @param [in] id 已核验属于本轮子进程的窗口
    @param [in] directory 输入驱动诊断目录
    @return 实际创建了该窗口的容器
    */
    static bool embed(SplitViewerTestWindow& window, quintptr id, const QString& directory);

    /** 使用实际产品图层操作验证原生子窗口的遮挡和恢复
    @param [in] id 本轮窗口
    @param [in] directory 素材与桌面截图目录
    @return 桌面像素、遮罩和实际命中结果一致
    */
    static bool layering(quintptr id, const QString& directory);

    /** 注入错误的容器句柄属性，不能改动另一个有效窗口
    @param [in] id 本轮窗口
    @return 原窗口正常恢复，其他窗口未被改动
    */
    static bool identityIsolation(quintptr id);

    /** 实测快照耗时并核对外部窗口没有收到WM_PRINT
    @param [in] id 本轮窗口
    @return 快照500ms内完成且没有同步打印消息
    */
    static bool snapshotBudget(quintptr id);

#ifdef Q_OS_WIN
    /** 仅受控子进程的打印故障注入，不修改真实播放器
    @param [in] window 本测试窗口
    @param [in] message Windows消息
    @param [in] wparam 消息参数
    @param [in] lparam 消息参数
    @return 原窗口过程的处理结果
    */
    static LRESULT CALLBACK probeWindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
#endif
};