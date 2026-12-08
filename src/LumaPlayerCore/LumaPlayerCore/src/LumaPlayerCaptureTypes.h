#pragma once
#include <stdint.h>
#include <stddef.h>

struct LumaPlayerCoreCScreenSource;

// C和C++共用捕获值类型，不声明导出函数，不依赖Qt或C包装入口。
/** 原视频像素矩形和源文件时间范围，编码输出要求偶数宽高
*/
typedef struct LumaPlayerCoreCCropOptions
{
    // 原始视频左侧像素坐标
    int32_t m_x;
    // 原始视频顶部像素坐标
    int32_t m_y;
    // 输出偶数像素宽度
    int32_t m_width;
    // 输出偶数像素高度
    int32_t m_height;
    // 起始位置，100纳秒，包含
    int64_t m_start100ns;
    // 结束位置，100纳秒，不包含；0使用源文件时长
    int64_t m_end100ns;
} LumaPlayerCoreCCropOptions;

/** 录屏配置，设备标识由枚举接口提供，调用期间保持有效
*/
typedef struct LumaPlayerCoreCScreenOptions
{
    // 虚拟桌面物理像素左坐标，可负
    int32_t m_x;
    // 虚拟桌面物理像素上坐标，可负
    int32_t m_y;
    // 偶数物理像素宽度
    int32_t m_width;
    // 偶数物理像素高度
    int32_t m_height;
    // 采集帧率，1至60，落后时跳过过期采集时隙
    int32_t m_framesPerSecond;
    // 指定播放设备的稳定标识，不能省略
    const char* m_outputDevice;
    // 可选麦克风稳定标识，空值或空串表示不录制麦克风
    const char* m_microphoneDevice;
    // 可选经系统授权的采集源；空使用原生桌面采集，整个结构须清零初始化
    const struct LumaPlayerCoreCScreenSource* m_source;
} LumaPlayerCoreCScreenOptions;

/** 多输入录屏配置，base 为首成员，设备标识在录制期间保持有效
*/
typedef struct LumaPlayerCoreCScreenOptionsEx
{
    // 原始画面配置；空播放设备表示关闭系统声音，第一路麦克风在此设置
    LumaPlayerCoreCScreenOptions m_base;
    // 第二、第三路麦克风，空表示关闭对应输入
    const char* m_extraMicrophones[2];
} LumaPlayerCoreCScreenOptionsEx;

/** 接收枚举设备，不持有回调提供的字符串
@param [in] input 0播放设备，1麦克风
@param [in] token 稳定标识，复制后用于打开
@param [in] name UTF-8显示名
@param [in] userData 调用方上下文
*/
typedef void (*LumaPlayerCoreCCaptureDeviceCallback)(int32_t input, const char* token, const char* name, void* userData);

/** 捕获进度回调，同步借用上下文，不能在其中等待或销毁执行者
@param [in] value 裁剪为0至99百分比，录屏为已录制秒数
@param [in] userData 调用方上下文，存活至同步接口返回
@return 非零继续；零时裁剪取消，录屏完成封装
*/
typedef int (*LumaPlayerCoreCaptureProgress)(int value, void* userData);

/** 六端统一采集源；宿主负责系统授权和路由，Core负责时钟、混音、编码及MP4封装
* 回调由录制工作线程串行调用，不得等待GUI或重入录制入口。
* Android使用MediaProjection/AudioPlaybackCapture，iOS使用ReplayKit，macOS使用ScreenCaptureKit，
* Wayland使用portal/PipeWire。宿主先取得授权再提供有界缓冲，撤权须返回失败。
*/
typedef struct LumaPlayerCoreCScreenSource
{
    // 结构大小，必须为sizeof(LumaPlayerCoreCScreenSource)
    uint32_t m_size;
    // 1 为原接口；2 支持多路录制，open 的 options 可转换为 LumaPlayerCoreCScreenOptionsEx
    uint32_t m_version;
    // 宿主持有的会话，存活至recordScreen返回
    void* m_context;

    /** 打开区域和设备；失败也会调用一次close回收部分资源
    @param [in] context 会话上下文
    @param [in] options 冻结配置，仅在调用期间借用
    @param [out] error UTF-8错误缓冲
    @param [in] capacity 缓冲容量，须零终止
    @return 1成功，0失败
    */
    int32_t (*m_open)(void* context, const LumaPlayerCoreCScreenOptions* options, char* error, size_t capacity);

    /** 取最近完整BGRA帧；无新画面时可重复最近有效帧
    @param [in] context 会话上下文
    @param [out] pixels Core预分配的宽乘高乘4字节缓冲
    @param [in] capacity 像素缓冲容量
    @param [out] error UTF-8错误缓冲
    @param [in] errorCapacity 错误缓冲容量
    @return 1完整帧，0尚无首帧，负数撤权或设备故障
    */
    int32_t (*m_video)(void* context, uint8_t* pixels, size_t capacity, char* error, size_t errorCapacity);

    /** 消费轨道PCM，不得阻塞等待设备，短缺由Core补零
    @param [in] context 会话上下文
    @param [in] microphone 0为所选播放设备内录，1至3对应配置中的麦克风槽位
    @param [out] samples 48kHz双声道S16，容量为frames乘2样本
    @param [in] frames 请求采样帧数，最多4800
    @param [out] error UTF-8错误缓冲
    @param [in] errorCapacity 错误缓冲容量
    @return 已写采样帧数0至frames，负数为撤权或设备故障，不能伪装静音
    */
    int32_t (*m_audio)(void* context, int32_t microphone, int16_t* samples, uint32_t frames, char* error, size_t errorCapacity);

    /** 停止采集并等待设备回调退出，不得抛异常，每次尝试open后恰好调用一次
    @param [in] context 会话上下文
    */
    void (*m_close)(void* context);
} LumaPlayerCoreCScreenSource;