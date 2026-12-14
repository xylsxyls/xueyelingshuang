#pragma once
#include <memory>
#include <functional>
#include <type_traits>
#include <cstddef>
#include <stdint.h>
#include <new>

/** 检查普通函数指针能否调用，接受兼容的返回值和参数签名
@param [in] function 只检查地址，不调用目标
@return 空地址返回 true
*/
template <typename Target>
bool LockFreeHashMapNullCallback(Target* function);

/** 检查引用包装器借用的成员指针，空成员指针不能交给调用适配器
@param [in] function 待检查的成员指针
@return 空成员指针返回 true
*/
template <typename F>
typename std::enable_if<std::is_member_pointer<F>::value, bool>::type LockFreeHashMapNullCallback(const F& function);

/** 函数对象按其调用合同执行，不尝试转换为 bool 或复制目标
@param [in] function 调用期间借用的函数对象
@return false
*/
template <typename F>
typename std::enable_if<!std::is_member_pointer<F>::value, bool>::type LockFreeHashMapNullCallback(const F& function);

/** 检查借用回调的当前目标；包装对象本身可以非空而其中的函数指针已清除
@param [in] function 调用期间有效的引用包装，原对象由调用方同步访问
@return 被借用的函数指针为空时返回 true
*/
template <typename F>
bool LockFreeHashMapNullCallback(const std::reference_wrapper<F>& function);

/** 策略调用接口，由共享句柄拥有，避免 v120 的 std::function::_Copy 异常泄漏
*/
template <typename ResultType, typename... ContextTypes>
class LockFreeHashMapPolicyFunction
{
public:
    /** 释放用户回调，要求其析构不抛异常
    */
    virtual ~LockFreeHashMapPolicyFunction() = default;

    /** 调用用户提供的线程安全策略或增长通知，执行异常交由调用边界处理
    @param [in] context 调用期间借用的策略上下文或增长通知参数
    @return 非void类型返回策略请求；void通知不返回结果
    */
    virtual ResultType invoke(const ContextTypes&... context) = 0;
};

/** 一次异常安全的申请拥有完整回调，构造失败自动释放申请
*/
template <typename ResultType, typename FunctionType, typename... ContextTypes>
class LockFreeHashMapPolicyHolder : public LockFreeHashMapPolicyFunction<ResultType, ContextTypes...>
{
public:
    /** 在 make_shared 构造中复制回调，异常时释放整个申请
    @param [in] function 待复制的回调，目标析构不得抛异常
    */
    explicit LockFreeHashMapPolicyHolder(const FunctionType& function);

    /** 析构已成功构造的回调对象，外层存储随共享句柄释放
    */
    virtual ~LockFreeHashMapPolicyHolder();

    /** 调用持有的回调，可变状态必须自行保证线程安全
    @param [in] context 调用期间借用的策略上下文或增长通知参数
    @return 非void类型透传回调结果；void通知不返回结果，异常向调用边界传播
    */
    virtual ResultType invoke(const ContextTypes&... context);
private:
    /** 目标地址指向本对象内部，所有权只通过策略句柄共享
    @param [in] other 禁止复制的存储
    */
    LockFreeHashMapPolicyHolder(const LockFreeHashMapPolicyHolder& other) = delete;

    /** 禁止覆盖内部独占目标
    @param [in] other 禁止赋值的存储
    @return 不可调用
    */
    LockFreeHashMapPolicyHolder& operator=(const LockFreeHashMapPolicyHolder& other) = delete;
private:
    // C++11 的 make_shared 不保证扩展对齐，在同一申请内预留回调的对齐余量
    unsigned char m_storage[sizeof(FunctionType) + std::alignment_of<FunctionType>::value - 1];
    // 定位构造返回的唯一对象指针，不单独释放地址
    FunctionType* m_function;
};

/** 可复制的策略所有权句柄，回调自身可能被并发调用
准备回调的分配和复制异常由调用方处理，池评估捕获回调执行异常
*/
template <typename ResultType, typename... ContextTypes>
class LockFreeHashMapPolicy
{
public:
    /** 构造空句柄；增长使用默认算法，缩容及增长通知保持关闭
    */
    LockFreeHashMapPolicy() = default;

    /** 构造空句柄，也允许以 nullptr 清除尚未安装的回调
    @param [in] function 空指针标记
    */
    LockFreeHashMapPolicy(std::nullptr_t function);

    /** 共享所有权，不申请内存或复制用户回调
    @param [in] other 同步借用的源句柄，不得同时修改它
    */
    LockFreeHashMapPolicy(const LockFreeHashMapPolicy& other) = default;

    /** 替换所有权，不申请内存或复制用户回调
    @param [in] other 同步借用的源句柄，不得同时修改它
    @return 当前句柄，仅外部静止时修改已安装的策略
    */
    LockFreeHashMapPolicy& operator=(const LockFreeHashMapPolicy& other) = default;

    /** 复制并持有 lambda 或函数对象
    @param [in] function 待复制回调，分配和复制异常由调用方捕获
    */
    template <typename FunctionType>
    LockFreeHashMapPolicy(const FunctionType& function);

    /** 持有普通函数指针，分配异常由调用方处理
    @param [in] function 策略函数，接收调用期观测并返回请求；空指针构造空策略
    */
    LockFreeHashMapPolicy(ResultType (*function)(const ContextTypes&... context));

    /** 持有按值接收通知参数的普通函数指针
    @param [in] function 空指针构造空句柄，非空时分配异常由调用方处理
    */
    LockFreeHashMapPolicy(ResultType (*function)(ContextTypes... context));

    /** 禁止调用 v120 不安全的类型擦除回调复制，改用 fromShared
    @param [in] function 不可直接复制的 std::function 对象
    */
    template <typename SignatureType>
    LockFreeHashMapPolicy(const std::function<SignatureType>& function) = delete;

    /** 共享已有回调或 std::function，不复制目标回调
    @param [in] function 共享所有权句柄，空值构造空策略
    @return 持有源回调的策略，准备包装时的分配异常由调用方处理
    */
    template <typename FunctionType>
    static LockFreeHashMapPolicy fromShared(const std::shared_ptr<FunctionType>& function);

    /** 查询是否安装了用户策略
    @return 非空为 true，不执行回调
    */
    explicit operator bool() const;

    /** 执行策略，容器在评估边界捕获异常
    @param [in] context 调用期间借用的策略上下文或增长通知参数
    @return 非void类型透传结果，void通知不返回结果；空句柄抛bad_function_call，直接调用者负责捕获
    */
    ResultType operator()(const ContextTypes&... context) const;

    /** 外部静止时交换策略所有权句柄
    @param [in,out] other 参与交换的句柄，不执行或复制回调
    */
    void swap(LockFreeHashMapPolicy& other);
private:
    // 固定所有权，复制配置时共享，不在运行中更换
    std::shared_ptr<LockFreeHashMapPolicyFunction<ResultType, ContextTypes...>> m_function;
};

#include "LockFreeHashMapPolicy.inl"