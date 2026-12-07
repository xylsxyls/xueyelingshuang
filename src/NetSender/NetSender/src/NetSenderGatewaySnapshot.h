#pragma once
#include <stdint.h>
#include <string>
#include <vector>

// 低频网关控制的不可变快照；单一原子head提交整份状态，不在收发路径使用
// 一个对象只由一个生命周期执行者操作；跨对象、跨进程通过共享原子文件协调
class NetSenderGatewaySnapshot
{
public:
    /** 构造尚未打开的控制存储，不创建资源
    */
    NetSenderGatewaySnapshot();

    /** 关闭本对象映射，保留协调文件及已发布状态
    */
    ~NetSenderGatewaySnapshot();

    /** 打开本次系统启动内的同机唯一协调目录，目录及访问权限由部署层预先建立
    @param [in] directory 非空绝对目录；整个协调对象生存期间禁止删除、替换或截断其文件
    @param [in] create false不创建控制文件
    @return 成功true；失败不接管原映射，不回退另一目录
    */
    bool open(const std::string& directory, bool create = true);

    /** 关闭本对象映射，不撤销发布，不删除共享控制页
    @return 本对象映射已关闭且状态清空时true
    */
    bool close();

    /** 只读取当前发布代次，供控制循环避免重复文件读取
    @param [out] head 成功代次，失败保持
    @return 映射有效且读取成功true
    */
    bool head(uint64_t& head) const;

    /** 读取同一代完整不可变正文，遇到已淘汰快照重试
    @param [out] head 成功为当前非回绕代次，初始0；失败保持
    @param [out] bytes 成功为完整正文，初始空；失败保持
    @return 完整稳定读取true；当前head文件缺失、损坏或资源错误false
    */
    bool read(uint64_t& head, std::vector<uint8_t>& bytes) const;

    /** 尝试一次稳定读取，竞争时立即交还调用者以遵守其总期限
    @param [out] head,bytes 成功写入同一代状态，其余保持
    @return 1完整读取、0竞争需要重试、-1存储或格式错误
    */
    int32_t readOnce(uint64_t& head, std::vector<uint8_t>& bytes) const;

    /** 只有expectedHead仍为当前代时才提交整份正文；分配新代次后不复用
    @param [in] expectedHead 同一存储read所得代次，0仅对应首次提交
    @param [in] bytes 完整正文，最大UINT32_MAX字节，允许空；调用期间不修改
    @param [out] publishedHead 成功为新的严格递增代次，冲突或失败保持
    @return 1已提交，0需重新读head并重试（竞争或Windows重启遗留同号候选），-1资源/格式错误。Windows索引刷新失败时保留旧快照，已对进程可见的提交仍返回1
    */
    int32_t publish(uint64_t expectedHead, const std::vector<uint8_t>& bytes, uint64_t& publishedHead);

private:
    /** 按代次生成本目录内唯一候选路径
    @param [in] token 非零代次
    @return UTF8绝对路径
    */
    std::string path(uint64_t token) const;

    /** 回收早于已提交上界的直接子文件；目录枚举失败可延后重试
    @param [in] committed 已提交代次，从不删除它及更高代候选
    */
    void reclaim(uint64_t committed) const;

    /** 读取指定代次的实际文件，核对完整长度及独立文件头
    @param [in] token 非零代次
    @param [out] bytes 成功交换完整正文，失败保持
    @return 完整且格式正确true
    */
    bool readFile(uint64_t token, std::vector<uint8_t>& bytes) const;

    /** 分配一次性非回绕代次，拒绝耗尽或控制页错误
    @param [out] token 成功非零，失败保持
    @return 1成功、0原子竞争、-1耗尽或存储错误
    */
    int32_t allocate(uint64_t& token);

    /** 文件格式用明确的大端字节序，与共享原子字的本机字节序分开
    @param [out] bytes 可写8字节
    @param [in] value 完整64位值
    */
    static void writeNumber(uint8_t* bytes, uint64_t value);

    /** 解码文件格式的8字节无符号大端数，不要求地址对齐
    @param [in] bytes 可读8字节
    @return 完整64位值
    */
    static uint64_t readNumber(const uint8_t* bytes);

    /** 禁止复制映射所有权
    @param [in] other 原对象
    */
    NetSenderGatewaySnapshot(const NetSenderGatewaySnapshot& other);

    /** 禁止赋值映射所有权
    @param [in] other 原对象
    @return 不提供实现
    */
    NetSenderGatewaySnapshot& operator=(const NetSenderGatewaySnapshot& other);

private:
    // 不随工作目录变化的本机本次启动目录，open成功后固定
    std::string m_directory;
    // 每次打开后的第一次成功提交做孤儿回收，此后按代次分段回收。
    bool m_firstPublish;
    // 本模块拥有的两个64位原子字：已分配代次、已发布head
    std::vector<uint64_t> m_state;
};