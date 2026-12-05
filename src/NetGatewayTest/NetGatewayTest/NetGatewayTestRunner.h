#pragma once

#include <stdint.h>
#include <string>
#include <vector>

// 稳定登记；名称为UTF-8，压力与瞬时按显式模式选择
struct NetGatewayTestEntry
{
    // 测试文档中的唯一编号
    int m_id;
    // 中文用例名，登记表生命周期
    const char* m_name;
    // 是否属于独立压力批次
    bool m_stress;
    // 执行函数；失败抛异常，由runner统一记录
    void (*m_run)();
    // 0沿用瞬时10秒/压力30秒；真实计时协议测试可声明更长但有界的预算。
    uint32_t m_timeoutSeconds;
};
/** 对执行器实际清单排序；全量先瞬时后压力，其他入口只按ID
@param [in,out] entries 指向有效登记项的借用指针，调用期间登记项有效
@param [in] all 是否为全量模式
*/
void NetGatewaySortTestEntries(std::vector<const NetGatewayTestEntry*>& entries, bool all);

// 独占创建CSV结果；不覆盖已有文件，按行立即写入，析构回收句柄。
class NetGatewayTestReport
{
public:
    /** 初始化未打开的报告
    */
    NetGatewayTestReport();

    /** 回收仍打开的报告；正常路径必须显式close检查错误
    */
    ~NetGatewayTestReport();

    /** 独占创建报告
    @param [in] path 非空UTF8文件路径，父目录已存在
    @return 新文件成功创建返回true；既有文件保持不变
    */
    bool open(const std::string& path);

    /** 写入一行或完整记录，调用者负责CSV编码
    @param [in] text 不超过16MiB的完整UTF8内容
    @return 全部写入成功返回true
    */
    bool write(const std::string& text);

    /** 查询是否拥有报告句柄
    @return 已打开返回true
    */
    bool isOpen() const;

    /** 关闭报告并使对象恢复未打开状态
    @return 关闭成功返回true；重复关闭成功
    */
    bool close();

private:
    /** 禁止复制独占句柄
    @param [in] other 不可复制的报告
    */
    NetGatewayTestReport(const NetGatewayTestReport& other) = delete;

    /** 禁止复制赋值
    @param [in] other 不可复制的报告
    @return 不可用
    */
    NetGatewayTestReport& operator=(const NetGatewayTestReport& other) = delete;

private:
    // 非Wasm为CSystem文件句柄，Wasm为文件描述符；-1表示未打开。
    intptr_t m_handle;
    // 已完整写入的字节数；只在写入成功后递增。
    uint64_t m_offset;
};