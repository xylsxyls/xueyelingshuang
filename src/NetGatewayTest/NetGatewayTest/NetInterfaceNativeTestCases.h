#pragma once

#include <stdint.h>
#include <string>

// 原生文件、资源及生命周期测试集合，逐用例独立建立预期并检查实际结果
class NetInterfaceNativeTestCases
{
public:
    /** 重复查询共享区容量不能创建不释放的映射；仅Windows执行平台区域检查
    */
    static void sharedMemoryCapacity();

    /** 真实TCP二进制、发送数量/字节上限、恢复后完整交付及幂等关闭
    */
    static void boundedTcp();

    /** 原始TCP写入保持异步完成、容量、字节顺序、回调关闭及共同循环安全
    */
    static void rawWriteOrdering();

    /** 连接容量拒绝、回调异常关闭、旧连接号不能发送到新连接
    */
    static void tcpLifecycle();

    /** 公开系统文件句柄的实际读写、持久化、截断及无覆盖发布
    */
    static void durableFile();

    /** 验证共享CTask I/O与文件流、实际持久化提交组合
    */
    static void asyncFileTransfer();

    /** 具备取消删除所有权的临时文件也必须完成原子发布，不能先关闭而丢失临时文件。
    */
    static void ownedTemporaryTransfer();

    /** 已有可写临时文件从1024字节续传，重新摘要前缀后持句柄发布。
    */
    static void resumedFileTransfer();

    /** 用真实原生后端验证错误完成身份被拒绝，done前关闭两端文件并删除自有临时文件
    */
    static void fileTransferIdentity();

    /** 真实READ和WRITE完成尚未分派时注入异常，验证两流、后端及目录先收尾
    */
    static void fileTransferCleanup();
private:
    /** 真实TCP验证异步写入使用同一公开契约，不修改被测状态
    @param [in] shared 是否让三个通道共用一个原生事件循环
    */
    static void runRawWriteOrdering(bool shared);

    /** 复用实际文件流和持久化后端，不模拟协议或提交结果
    @param [in] createOperation OPEN_NEW、OPEN_TEMPORARY或恢复已有文件的OPEN_WRITE
    @param [in] resumeOffset 恢复前缀长度；0新建，1024验证实际前缀重读／摘要
    @param [in] failureMode 0正常，1至3污染完成身份，4/5在真实READ/WRITE完成分派前抛异常
    @param [out] cleanupObserved 可空，4/5场景观察析构是否在期限内完成流及后端收尾
    @param [out] directoryObserved 可空，记录本次独占目录用于析构后验证
    */
    static void runAsyncFileTransfer(uint32_t createOperation, uint32_t resumeOffset = 0, uint32_t failureMode = 0,
        bool* cleanupObserved = nullptr, std::string* directoryObserved = nullptr);
};

// 仅测试素材的句柄所有权，操作直接调用CSystem静态API，异常路径也关闭素材。
class NetNativeFileTestOwner
{
public:
    /** 初始化测试无效句柄
    */
    NetNativeFileTestOwner();

    /** 幂等关闭测试句柄
    */
    ~NetNativeFileTestOwner();
private:
    /** 禁止复制
    @param [in] other 原对象
    */
    NetNativeFileTestOwner(const NetNativeFileTestOwner& other);

    /** 禁止赋值
    @param [in] other 原对象
    @return 不可调用
    */
    NetNativeFileTestOwner& operator=(const NetNativeFileTestOwner& other);
public:
    // 本用例独占的系统资源句柄，析构兜底回收
    intptr_t m_handle;
};

// 本用例排他创建的目录和三个固定文件；不递归删除，不接管既有目录
class NetNativeFileTestDirectory
{
public:
    /** 创建独占目录，登记固定文件名；创建或登记失败抛异常
    @param [in] first,second,third 本用例固定文件名；可空表示不登记，不接受外部输入
    @param [in] child 可空，本用例可能创建的固定子目录；只删除空目录
    */
    NetNativeFileTestDirectory(const char* first, const char* second, const char* third, const char* child = nullptr);

    /** 异常路径仍清理本用例文件；正常路径先finish并检查结果
    */
    ~NetNativeFileTestDirectory();

    /** 只删除登记文件和已经清空的独占目录
    @return 全部清理成功为true，文件占用等失败为false
    */
    bool finish();

private:
    /** 禁止复制资源所有权
    @param [in] other 原对象
    */
    NetNativeFileTestDirectory(const NetNativeFileTestDirectory& other);

    /** 禁止赋值资源所有权
    @param [in] other 原对象
    @return 不可调用
    */
    NetNativeFileTestDirectory& operator=(const NetNativeFileTestDirectory& other);

public:
    // 本用例排他创建的UTF8绝对目录，借用至本对象析构
    std::string m_directory;

private:
    // 固定文件的宽字符绝对路径，构造时预先转换
    std::wstring m_files[3];
    // 预先登记的可选子目录绝对UTF8路径，析构时不再拼接
    std::string m_child;
    // Windows删除子目录使用的预转换宽路径
    std::wstring m_childWide;
    // 本对象仍负责删除目录
    bool m_owned;
};

class NetFileIo;
class NetFileTransfer;

// 借用本用例后端和两条流；异常时先归还在途工作及文件，再允许调用方析构
class NetNativeFileTransferCleanup
{
public:
    /** 登记同线程资源借用，三者必须活到本对象析构结束
    @param [in,out] io 本用例独占后端
    @param [in,out] sender,receiver 本用例发送流和接收流
    @param [out] observed 可空，析构时记录是否在期限内收敛；借用至析构结束
    */
    NetNativeFileTransferCleanup(NetFileIo& io, NetFileTransfer& sender, NetFileTransfer& receiver, bool* observed = nullptr);

    /** 先记录有界收尾失败，再等待所有权实际归还；外层隔离进程负责最终超时
    */
    ~NetNativeFileTransferCleanup();

    /** 停止流及后端并分派所有在途完成，不能用迟到清理改写失败
    @return 五秒内完成且后端状态正常为true，否则false
    */
    bool finish();

private:
    /** 推进停止中的完成队列、两条流和后端释放
    @return 两条流均done且后端已经released时为true
    */
    bool step();

    /** 禁止复制借用生命周期
    @param [in] other 原对象
    */
    NetNativeFileTransferCleanup(const NetNativeFileTransferCleanup& other);

    /** 禁止赋值借用生命周期
    @param [in] other 原对象
    @return 不可调用
    */
    NetNativeFileTransferCleanup& operator=(const NetNativeFileTransferCleanup& other);

private:
    // 本用例后端，借用至析构结束
    NetFileIo* m_io;
    // 本用例发送流，借用至析构结束
    NetFileTransfer* m_sender;
    // 本用例接收流，借用至析构结束
    NetFileTransfer* m_receiver;
    // 可空的析构观察目标，借用至析构结束
    bool* m_observed;
    // 已开始收尾，不重新起算期限
    bool m_started;
    // 资源已实际归还
    bool m_settled;
    // 首次收尾是否在期限内成功
    bool m_passed;
};