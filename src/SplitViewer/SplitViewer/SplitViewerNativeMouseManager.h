#pragma once
#include "SplitViewerNativeClick.h"
#include "SplitViewerNativeEvent.h"
#include <vector>
#include <atomic>
#include <string>
class QTimer;
#include <QtCore/QMap>
#include <QtCore/QSet>
#include <QtCore/QObject>
#include <functional>
#include <memory>
#include <stdint.h>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
class SplitViewerNativeHookTask;
struct SplitViewerTaskContext;
/** 进程级原生输入状态；钩子独占手势，GUI 独占订阅表
*/
class SplitViewerNativeMouseManager
{
public:
    /** 获取唯一钩子上下文，生命周期覆盖所有宿主窗口
    @return 获取唯一钩子上下文，生命周期覆盖所有宿主窗口
    */
    static SplitViewerNativeMouseManager& instance();

public:
    /** GUI线程按需启动任务；失败由统一协调者异步回收。
    @return 钩子任务是否已接纳
    */
    bool start();
    /** GUI订阅变化后启停分派计时器，不在钩子线程操作QObject。 */
    void updateTimer();
    // GUI创建时复制的只读配置；后台不读取可修改的应用Config
    const int32_t m_clickTimeoutMs;
    const int m_dragDistance;
    const uint32_t m_eventBudget;
    const uint32_t m_controlReserve;
    /** 钩子发布有序通知，移动事件预留按键容量。 */
    void enqueue(const SplitViewerNativeEvent& event);
    /** GUI 创建和钩子核对的同进程窗口身份属性名称。 */
    const std::wstring m_windowProperty;
    // GUI 分配单调嵌入身份，避免 HWND 回收后误发旧点击。
    quintptr m_nextWindowToken;
    // 钩子独占，记录手势开始时的嵌入身份。
    QMap<HWND, quintptr> m_gestureTokens;
    // GUI 发布订阅版本，零表示没有接收者。
    std::atomic<quint64> m_subscription;
    // 钩子独占，合并相邻移动，在下一次控制输入或本轮消息结束前发送。
    SplitViewerNativeEvent m_move;
    bool m_hasMove;
    // 各窗口上一次点击时刻
    QMap<HWND, DWORD> m_lastClickTicks;
    // 各窗口上一次点击位置
    QMap<HWND, QPoint> m_lastClickPoints;
    // 需要抑制双击抬起事件的窗口
    QSet<HWND> m_suppressButtonUp;
    // 等待单击或双击判定的原生输入
    QMap<HWND, SplitViewerNativeClick> m_pendingClicks;
    // 订阅代次，注销后已经排队的通知失效
    quint64 m_clientGeneration;
    // 已转交宿主菜单的右键，抬起时不再交给播放器
    bool m_suppressRightButtonUp;
    // GUI登记每个存活订阅的身份；新登记的订阅跳过旧通知
    QMap<QObject*, quint64> m_clientGenerations;
    // 本进程拥有的唯一钩子任务；无订阅时保持空闲，进程收尾时停止
    std::shared_ptr<SplitViewerNativeHookTask> m_hookTask;
    // 初始化前登记到统一生命周期管理器，GUI结束后仍可靠回收
    std::shared_ptr<SplitViewerTaskContext> m_context;
    // 借用GUI接收者；销毁前注销，其上下文控制回调有效期
    QMap<QObject*, std::function<void(int, const QPoint&, WId)>> m_mouseClients;

private:
    // 预分配单生产者单消费者环，写入完成后发布，下标递增。
    std::vector<SplitViewerNativeEvent> m_events;
    std::atomic<quint64> m_write;
    std::atomic<quint64> m_read;
    // 控制事件溢出时丢弃此前通知，让 GUI 取消手势。
    std::atomic<quint64> m_discardBefore;
    /** 在GUI消费有界通知，在GUI线程调用接收者，不在钩子执行界面操作。 */
    void dispatch();
    // QApplication拥有的GUI计时器，不由钩子线程访问
    QTimer* m_eventTimer;
    // 模态菜单可能嵌套事件循环，防止同一消费端重入
    bool m_dispatching;

    /** 初始化对象及其默认状态
    */
    SplitViewerNativeMouseManager();

    /** 释放本对象持有的资源
    */
    ~SplitViewerNativeMouseManager();

    /** 禁止复制钩子所有权
    @param [in] other 不可复制的源对象
    */
    SplitViewerNativeMouseManager(const SplitViewerNativeMouseManager& other);

    /** 禁止复制赋值
    @param [in] other 不可复制的源对象
    @return 不提供实现
    */
    SplitViewerNativeMouseManager& operator=(const SplitViewerNativeMouseManager& other);
};
#endif