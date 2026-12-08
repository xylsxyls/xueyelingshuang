#pragma once
#ifndef LUMAPLAYERCORE_USE_C_API
#define LUMAPLAYERCORE_USE_C_API
#endif
#include "LumaPlayerCore/LumaPlayerCoreAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <QImage>
#include <QString>
#include <QStringList>
#include <QRect>
#include <atomic>

/** 一个有界媒体任务；结果在done发布后读取，输入在投递前冻结
*/
class LumaPlayerCaptureJob : public CTask
{
public:
    /** 初始化枚举模式，不打开设备
    */
    LumaPlayerCaptureJob();

    /** 在独立线程执行枚举、截帧、源文件裁剪或屏幕录制
    */
    virtual void doTask();

    /** 只设置停止意图；录屏正常收尾，裁剪取消并清理临时输出
    */
    virtual void stopTask();

public:
    // 0枚举、1截帧、2源文件裁剪、3录屏、4保存录屏，投递前冻结
    int m_mode;
    // 输出路径；采集结束时返回临时成品位置
    QString m_path;
    // 仅保存录屏时有效，用户已确认覆盖当前输出路径
    bool m_replaceExisting;
    // 原视频路径；模式4为已完成录屏的临时路径，任务成功才移除
    QString m_source;
    // 截帧使用的不可变原始图像
    QImage m_frame;
    // 裁剪区域和原文件时间范围
    LumaPlayerCoreCCropOptions m_crop;
    // 桌面物理像素区域
    QRect m_screen;
    // 录制帧率
    int m_fps;
    // 选择的播放设备稳定标识
    QByteArray m_outputToken;
    // 可选麦克风稳定标识
    QList<QByteArray> m_microphones;
    // 倒计时显示于所选桌面逻辑区域
    QRect m_countdownArea;
    // 已完成，release/acquire发布其余结果
    std::atomic<bool> m_done;
    // 裁剪百分比或录屏秒数
    std::atomic<int> m_progress;
    // 停止意图
    std::atomic<bool> m_stop;
    // 任务成功结果，只在done后读
    bool m_success;
    // 失败说明，只在done后读
    QString m_error;
    // 枚举到的播放设备名
    QStringList m_outputs;
    // 对应播放设备标识
    QList<QByteArray> m_outputTokens;
    // 枚举到的麦克风名
    QStringList m_inputs;
    // 对应麦克风标识
    QList<QByteArray> m_inputTokens;

private:
    /** 接收后台设备枚举，结果发布前不供GUI读取
    @param [in] input 是否麦克风
    @param [in] token 稳定标识，调用时复制
    @param [in] name UTF-8设备名，调用时复制
    @param [in] user 本任务
    */
    static void device(int32_t input, const char* token, const char* name, void* user);

    /** 发布进度并检查停止意图
    @param [in] value 进度或秒数
    @param [in] user 本任务
    @return 非零继续，零停止
    */
    static int progress(int value, void* user);
};