#pragma once
#include "DialogManager/DialogManagerAPI.h"
#include "LumaPlayerCaptureJob.h"
#include <memory>
class ComboBox;
class CheckBox;
class Label;
class LumaPlayerButton;
class LumaPlayerCaptureRegion;

/** 捕获面板参数，管理器只借用共享任务结果，不拥有播放器对象
*/
struct LumaPlayerCaptureParam : public CustomDialogParam
{
public:
    // 后台枚举任务，完成后读取结果
    std::shared_ptr<LumaPlayerCaptureJob> m_devices;
    // 尚未投递的目标任务，确认后由主窗口冻结并提交
    std::shared_ptr<LumaPlayerCaptureJob> m_job;

public:
    /** 创建本轮设置参数
    @param [in] devices 独立后台枚举任务
    @param [in] job 待填写、尚未投递的媒体任务
    */
    LumaPlayerCaptureParam(const std::shared_ptr<LumaPlayerCaptureJob>& devices,
        const std::shared_ptr<LumaPlayerCaptureJob>& job);
};

/** DialogManager拥有的录屏和截取设置面板
*/
class LumaPlayerCaptureView : public CustomViewBase
{
public:
    /** 初始化控件指针
    */
    LumaPlayerCaptureView();

    /** 建立设置和预览，不在GUI执行枚举或编码
    @param [in] param 捕获参数
    @return 是否创建成功
    */
    virtual bool initView(const DialogParam& param);

    /** 取得面板建议尺寸
    @return 逻辑像素尺寸
    */
    virtual QSize preferredSize() const;

private:
    /** 更新预览、显示器及音频设置的可用状态
    */
    void updateMode();

    /** 设备枚举完成后一次性填充选择框
    */
    void updateDevices();

    /** 验证参数、选择目标路径并通知管理器关闭
    */
    void accept();

private:
    // 枚举任务强引用
    std::shared_ptr<LumaPlayerCaptureJob> m_devices;
    // 待填写的任务强引用
    std::shared_ptr<LumaPlayerCaptureJob> m_job;
    // 模式选择
    ComboBox* m_mode;
    // 屏幕选择
    ComboBox* m_screens;
    // 播放设备选择
    ComboBox* m_outputs;
    // 麦克风选择，首项不录制
    ComboBox* m_inputs;
    // 选区编辑器
    LumaPlayerCaptureRegion* m_region;
    // 状态说明
    Label* m_status;
    // 预览屏幕物理像素区域
    QRect m_desktop;
    // 本次预览的物理像素尺寸，映射选区使用同一张预览
    QSize m_previewSize;
    // 本次选定屏幕稳定名称，启动前再次核对
    QString m_screenName;
    // 枚举结果已同步
    bool m_devicesApplied;
};

/** 创建捕获内容，所有权交给DialogManager
*/
class LumaPlayerCaptureFactory : public CustomViewFactory
{
public:
    /** 创建类型匹配的面板
    @param [in] param 管理器参数
    @return 新内容对象或空
    */
    virtual CustomViewBase* createView(const DialogParam& param);

    /** 在管理器关闭后回收工厂
    @param [in] factory 本模块创建的工厂
    */
    static void destroy(CustomViewFactory* factory);
};