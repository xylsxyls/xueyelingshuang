#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

#include "PlayerRequestCompletion.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <stdint.h>

class PlayerEngine;

/** 预览请求值，队列取得独立完成凭据；跳过的请求也由凭据析构派发取消
*/
struct PlayerPreviewRequest
{
public:
    // 源文件位置，100纳秒
    int64_t m_position100ns;
    // 全局递增预览序号，避免旧生产者覆盖新请求
    uint64_t m_serial;
    // 可选完成凭据，拥有直到完成或取消
    std::shared_ptr<PlayerRequestCompletion> m_completion;

public:
    /** 构造空请求，不发起业务
    */
    PlayerPreviewRequest();
};

/** 常驻视频预览任务，只保留最新待处理位置，不改变正式播放读取器的位置
*/
class PlayerPreviewTask : public CTask
{
public:
    // 任务类别，用于取消运行中和排队中的旧预览
    static const int32_t kTaskId = 2001;

    /** 构造预览任务
    @param [in] engine 播放引擎指针，任务不负责释放，必须保证任务执行期间有效
    */
    explicit PlayerPreviewTask(PlayerEngine* engine);

    /** 析构函数不做耗时清理，预览取消通过StopTask控制
    */
    virtual ~PlayerPreviewTask();

private:
    /** 禁止拷贝，避免多个Task共享同一退出标记
    @param [in] other 另一个对象，不转移其资源所有权
    */
    PlayerPreviewTask(const PlayerPreviewTask& other);

    /** 禁止赋值，避免多个Task共享同一退出标记
    @param [in] other 另一个预览任务
    @return 当前对象
    */
    PlayerPreviewTask& operator=(const PlayerPreviewTask& other);

public:
    /** 提交有界预览请求，消费者合并为最新序号；不能在生产侧消费队列
    @param [in] position100ns 预览位置，单位100纳秒
    @param [in] requestSerial 请求序号，旧请求不能覆盖新请求
    @param [in] completion 可空，替换或退出后也产生取消终态
    @return true表示接纳，false表示已停止或队列暂不可用，本次未接受
    */
    bool request(int64_t position100ns, uint64_t requestSerial,
        const std::shared_ptr<PlayerRequestCompletion>& completion = std::shared_ptr<PlayerRequestCompletion>());

    /** 等待并处理最新预览，不使用请求互斥锁
    */
    virtual void doTask();

    /** 请求预览任务尽快退出，FFmpeg读取过程会通过取消回调观察该标记
    */
    virtual void stopTask();

private:
    // 播放引擎指针，不负责释放
    PlayerEngine* m_engine;
    // 多生产者、唯一预览消费者，容量固定，满时拒绝新请求而非阻塞GUI
    LockFreeQueue<PlayerPreviewRequest> m_requests;
    // 请求或停止提示，不承担请求所有权
    Semaphore m_requestReady;
    // 队列初始化结果，运行期不变化
    bool m_initialized;
    // 最近处理的请求序号，仅预览线程读写
    uint64_t m_requestSerial;
    // StopTask只设置意图，队列在消费者或外部静止析构时回收
    std::atomic<bool> m_exit;
};