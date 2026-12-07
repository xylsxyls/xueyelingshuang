#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <QString>
#include <atomic>
#include <string>

/** 并发首次设备初始化的独立任务，只访问测试临时文件
*/
class SplitViewerDeviceInitTask : public CTask
{
public:
    /** 复制绝对测试路径
    @param [in] fileName 测试独占目录下路径
    */
    explicit SplitViewerDeviceInitTask(const QString& fileName);

    /** 调用一次生产Helper验证并发首次创建和读取
    */
    void doTask() override;

    /** 只请求协作停止
    */
    void stopTask() override;

    // 写后以done发布，测试只在done之后读取
    std::string m_device;
    // Helper是否真实成功
    bool m_passed;
    // 所有输入和输出已经收敛
    std::atomic<bool> m_done;

private:
    // 测试自产设备路径
    QString m_fileName;
    // 协作退出标志
    std::atomic<bool> m_exit;
};