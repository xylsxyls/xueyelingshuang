#pragma once
#include <Account/AccountAPI.h>
#include <vector>

// 刻意没有create/connect/controlGateway：验证Account绑定只需要收发接口。
class AccountPostOnlyProbe
{
public:

    /** 保存借用账号及确定性响应；账号和连接由用例拥有
    @param [in,out] account 用例拥有的账号
    @param [in] product 当前产品
    */
    AccountPostOnlyProbe(Account& account, uint32_t product);

    /** 验证借用连接与原始期限，预留递增原号
    @param [in] client,product,operation,timeout 借用连接、产品、命令和总期限
    @param [out] id 非零递增请求号
    @return NI_OK或参数错误
    */
    int32_t beginRequest(int* client, uint32_t product, uint32_t operation, uint32_t timeout, uint64_t& id);

    /** 在返回前交付响应或注入未接纳/异常；不模拟网络算法
    @param [in] client,id,bytes,size 连接、原号、借用正文及长度
    @return 提交状态，异常场景由用例捕获
    */
    int32_t postRequest(int* client, uint64_t id, const uint8_t* bytes, uint32_t size);

    /** 记录仅对本次预留的取消
    @param [in] client,id 借用连接与原号
    @return NI_OK或参数错误
    */
    int32_t cancelRequest(int* client, uint64_t id);

public:
    // 借用账号，所有调用在其owner上执行。
    Account& m_account;
    // 当前产品号。
    uint32_t m_product;
    // 只作身份核验的借用句柄存储。
    int m_client;
    // 已分配的最大请求号。
    uint64_t m_next;
    // 最后取消的请求号。
    uint64_t m_cancelled;
    // 提交次数。
    uint32_t m_posts;
    // 用例指定的接纳或失败方式。
    int32_t m_mode;
    // 同步响应的最终处理结果。
    int32_t m_applied;
    // 测试独立编码的响应。
    std::vector<uint8_t> m_response;
};

// 增加send分派接口，仍不提供任何网络生命周期接口。
class AccountSendProbe : public AccountPostOnlyProbe
{
public:

    /** 借用测试账号
    @param [in,out] account 用例拥有的账号
    @param [in] product 当前产品
    */
    AccountSendProbe(Account& account, uint32_t product);

    /** 记录send选择并交付同一业务响应
    @param [in] client,id,bytes,size 连接、原号、借用正文及长度
    @return 正式提交合同对应的测试结果
    */
    int32_t sendRequest(int* client, uint64_t id, const uint8_t* bytes, uint32_t size);

public:
    // 并行接口调用次数。
    uint32_t m_sends;
};

/** 验证默认post、并行send、空连接及同步完成顺序
@return 0通过，否则检查编号
*/
int RunAccountSenderContract();
/** 验证失败不遗留16条容量，异常不重放，解除绑定不关闭上层
@return 0通过，否则检查编号
*/
int RunAccountSenderFailures();
/** 验证C边界参数、连接代次、跨实例产品隔离及唯一结算
@return 0通过，否则检查编号
*/
int RunAccountCBoundaries();
/** 多实例并行压测；Wasm单执行者运行同量串行批次
@return 0通过，否则检查编号
*/
int RunAccountIndependentStress();