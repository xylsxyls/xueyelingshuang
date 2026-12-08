#pragma once
#include "DialogManager/DialogManagerAPI.h"
#include "LumaPlayerCaptureJob.h"
#include <memory>
#include <functional>
class LumaPlayerCaptureView;
class ComboBox;
class LumaPlayerDesktopRegion;
class QPushButton;
class QScreen;
class Label;
class LumaPlayerButton;
class LumaPlayerCaptureRegion;

/** 捕获面板参数，管理器只借用共享任务结果，不拥有播放器对象
*/
struct LumaPlayerCaptureParam : public CustomDialogParam
{
public:
    // 初始界面：0录屏、2截帧、3裁剪
    int m_initialMode;
    // 首次创建录屏面板时绑定所有者和关闭通知
    std::function<void(LumaPlayerCaptureView*)> m_panelReady;
    // 配置完成后请求启动倒计时；有其他导出任务时保留设置供重试
    std::function<bool(LumaPlayerCaptureView*, const std::shared_ptr<LumaPlayerCaptureJob>&)> m_startRecording;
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
        const std::shared_ptr<LumaPlayerCaptureJob>& job, int initialMode = 0);

    /** 录制与文件截取使用独立的管理器窗口类型。 */
    static DialogType typeForMode(int initialMode);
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

    /** 管理器初始化时保持相同的最小、最大尺寸。 */
    virtual QSize minimumViewSize() const;

    /** 经管理器关闭当前控制窗，空闲和录制阶段均有效。 */
    void closePanel();

    /** 取消保存后保留当前设置与选区，为下一次采集创建独立任务。
    @param [in] warning 上次临时录像未能清理时显示的提示
    */
    void prepareNextRecording(const QString& warning = QString());

    /** 在录制窗显示编码或清理错误，允许直接关闭。
    @param [in] message 需要展示的失败原因
    */
    void showRecordingError(const QString& message);

private:
    /** 更新预览、显示器及音频设置的可用状态
    */
    void updateMode();

    /** 枚举显示器并保留当前选择。 */
    void updateScreens();
    /** 过滤其余通道已选的麦克风并更新加号。 */
    void updateMicrophones(ComboBox* changed = nullptr, int removed = -1);
    /** 根据可见的设备行和错误提示固定窗口尺寸。 */
    void fitPanel();
    /** 显示可操作的错误说明。 */
    void setStatus(const QString& message);
    /** 处理标题拖动和桌面选区与控制窗口的重叠。 */
    virtual bool eventFilter(QObject* watched, QEvent* event);
    /** 绘制统一的深色面板及标题分隔线。 */
    virtual void paintEvent(QPaintEvent* event);

    /** 设备枚举完成后一次性填充选择框
    */
    void updateDevices();

    /** 验证参数、选择目标路径并通知管理器关闭
    */
    void accept();

    /** 结束采集，保留控制窗直至后台封装和路径选择完成。 */
    void requestRecordingStop();

    /** 切换录制窗中设置与主按钮的可用状态。
    @param [in] recording 是否已进入录制倒计时或采集
    */
    void setRecordingControls(bool recording);

private:
    // 枚举任务强引用
    std::shared_ptr<LumaPlayerCaptureJob> m_devices;
    // 待填写的任务强引用
    std::shared_ptr<LumaPlayerCaptureJob> m_job;
    int m_mode; // 0全屏、1区域、2截帧、3裁剪
    QPushButton* m_modes[2]; // 互斥的全屏、区域按钮
    ComboBox* m_screens; // 显示器名称及稳定标识
    QWidget* m_monitorRow; // 单屏隐藏整行
    ComboBox* m_outputs; // 可选的系统回放设备
    ComboBox* m_inputs[3]; // 独立的麦克风选择框
    QWidget* m_inputRows[3]; // 从一行扩展至三行
    Label* m_inputLabels[3]; // 麦克风编号
    QPushButton* m_remove[3]; // 第二、三行的移除按钮
    QPushButton* m_primary; // 同一位置的开始和停止按钮
    QPushButton* m_cancel; // 配置时的取消按钮
    std::function<bool(LumaPlayerCaptureView*, const std::shared_ptr<LumaPlayerCaptureJob>&)> m_startRecording; // 主窗口仅在本轮录制开始时接收一次
    bool m_recording; // 包含倒计时、采集和封装阶段
    QPushButton* m_add[3]; // 当前行的增加按钮
    int m_count; // 已展开的麦克风行数
    QWidget* m_title; // 可拖动的标题栏
    QPoint m_dragOffset; // 标题按点相对窗口左上的偏移
    bool m_dragging; // 标题拖动期间为真
    bool m_positioned; // 首次定位后唤回窗口保持用户拖动的位置
    LumaPlayerDesktopRegion* m_outline; // 独立桌面选区
    // 选区编辑器
    LumaPlayerCaptureRegion* m_region;
    // 状态说明
    Label* m_status;
    // 预览屏幕物理像素区域
    QRect m_desktop;
    // 选定显示器的桌面逻辑坐标
    QRect m_logical;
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