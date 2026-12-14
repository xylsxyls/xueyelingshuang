#pragma once
#include "LockFreeMapBenchmarkClock.h"
#ifndef LOCK_FREE_MAP_SINGLE_STD
#include "LockFreeMap/LockFreeMapAPI.h"
#endif
#include <map>
#include <vector>
#include <string>
#include <stdint.h>
#ifdef LOCK_FREE_MAP_SINGLE_STD
typedef std::map<uint32_t, uint64_t> LockFreeMapSingleContainer;
#else
typedef LockFreeMap<uint32_t, uint64_t> LockFreeMapSingleContainer;
#endif

/** 单线程公共操作基准；标准库分支直接使用 std::map，不添加锁或版本模拟
*/
class LockFreeMapSingleBenchmark
{
public:
    /** 校准或执行一组固定次数的基准，异常由 main 统一转换为退出码
    @param [in] argc 参数数量
    @param [in] argv --platform、--selftest-output、--idle、--record-span、--sparse、--calibrate 或逗号分隔的各场景次数，可追加 --case 与1至46的单项编号
    @return 全部正确返回零，参数、计时、内容校验或报告输出失败返回非零
    */
    static int run(int argc, char** argv);

private:
    /** 编译器屏障，防止单线程只读结果被移到循环外；不生成硬件锁
    @param [in] container 本次必须可观察的容器地址
    */
    static void barrier(const void* container);

    /** 插入一个确定值，供准备阶段与组合负载共用
    @param [in,out] map 被测容器
    @param [in] key 不存在的键
    @return 插入成功返回 true
    */
    static bool insert(LockFreeMapSingleContainer& map, uint32_t key);

    /** 使用散布于uint32_t范围的唯一键检查非等距查找性能
    @param [in] keys 键数，必须为128或4096
    @return 全部命中值、校验和及计时正确时true，并输出一行CSV
    */
    static bool sampleSparse(uint32_t keys);

#ifndef LOCK_FREE_MAP_SINGLE_STD
    /** 以同步重入确定性登记多条保护记录，不把线程调度算入后续单线程批次
    @param [in,out] map 已含键零及其值 17 的表
    @param [in] depth 当前嵌套深度，从一开始
    @param [in] records 要求的最大活动记录数
    @param [in] changeRoot 各层借用不同的索引根，退出时恢复键集合
    @return 每次借用均成功且最深处实际活动数匹配时为真
    */
    static bool registerReaders(LockFreeMapSingleContainer& map, unsigned depth, unsigned records, bool changeRoot);
#endif

    /** 不在每次调用前后计时，测量空表清空或空闲维护的稳定吞吐
    @param [in] maintenance true执行维护，false执行空表清空
    @param [in] records 预先同时占用的保护记录数，常规测试为一，维护专项另测八和三十二
    @return 计时、状态和零保留检查全部通过时true，输出流错误由命令入口判断
    */
    static bool sampleIdle(bool maintenance, unsigned records);

    /** 校验整个容器的数量、顺序和实际值；不计入性能时间
    @param [in] map 被测容器
    @param [in] expected 按偶数键排列的期望值；空数组表示空表
    @return 内容一致返回 true
    */
    static bool validate(const LockFreeMapSingleContainer& map, const std::vector<uint64_t>& expected);

    /** 执行编译期选定的操作。Verify 仅在计时外核对逐键结果或清空前的完整内容
    @param [in,out] map 被测容器
    @param [in] queries 非空且长度为二的幂的查询数组，常规场景用偶数键，稀疏场景用散布键
    @param [in] iterations 操作次数；扫描按整表次数，批次按完整插入及清空轮数
    @param [out] checksum 对所有结果求和，避免编译器消除访问
    @return 操作返回值或数量异常时返回 false
    */
    template <size_t Operation, bool Verify = false>
    static bool exercise(LockFreeMapSingleContainer& map, const std::vector<uint32_t>& queries,
        uint64_t iterations, uint64_t& checksum);

    /** 预热后计时九轮，逐轮用独立公式与最终内容校验负载，输出中位数与四分位数
    @param [in] name 场景标识
    @param [in] keys 偶数键数量
    @param [in] iterations 零表示校准；否则按给定固定次数运行
    @param [in] records 插删专项预先登记的嵌套记录数，默认一表示不额外登记
    @return 计时和校验成功返回 true，调用方另检查报告流是否成功写入
    */
    template <size_t Operation>
    static bool sample(const char* name, uint32_t keys, uint64_t iterations, unsigned records = 1);
};

#include "LockFreeMapSingleBenchmark.inl"