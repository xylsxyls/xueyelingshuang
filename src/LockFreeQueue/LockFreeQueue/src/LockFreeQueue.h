#pragma once

#include "LockFreeQueueModels.h"
#include "LockFreeQueueProducer.h"

// MPSC FIFO; one consumer owns pop/clear/maintain. Lifecycle/policy changes
// require external quiescence. No batch reversal and no producer link debt.
template <class T>
#if defined(_MSC_VER)
class __declspec(align(8)) LockFreeQueue
#else
// 保留队列的 8 字节最低对齐，同时满足当前标准库中节点池的自然对齐
class alignas(8) alignas(LockFreeQueueArena<T>) LockFreeQueue
#endif
{
public:
    /** 建立空通道并尝试默认初始化；分配失败时保留未初始化状态，需通过tryInit取得具体错误
    */
    LockFreeQueue();

    /** 可延迟节点池初始化，供先设置池参数的所属对象避免重复分配
    @param [in] initializeImmediately true 保持默认构造行为，false 待配置后显式 tryInit
    */
    explicit LockFreeQueue(bool initializeImmediately);

    /** 在所有生产者调用、上下文及消费者均结束后释放队列存储；外部Entry本体仍由调用方销毁
    */
    ~LockFreeQueue();

    /** 禁止复制或移动；所有权、登记与原子状态不能按位转移
    @param [in] other 禁止复制或移动的源对象
    */
    LockFreeQueue(const LockFreeQueue& other) = delete;

    /** 禁止复制或移动；所有权、登记与原子状态不能按位转移
    @param [in] other 禁止复制或移动的源对象
    @return 不可调用；此赋值操作已禁用
    */
    LockFreeQueue& operator=(const LockFreeQueue& other) = delete;

    /** 清空旧代并重新初始化；外部静止
    @return true初始化成功，false保持不可接纳状态
    */
    bool init();

    /** 清空旧代并重新初始化；外部静止，失败保持不可接纳状态
    @return Success表示初始存储和通道均就绪；失败清理部分申请并保持未初始化
    */
    LockFreeQueueResult tryInit();

    /** 唯一消费者逐项丢弃直到观察为空；无需载荷可赋值，可与 push 并发，持续生产时不保证有限结束
    */
    void clear();

    /** 外部静止下析构有效载荷并释放本实例全部存储；可重复调用
    */
    void destroy();

    /** 设置节点池参数；仅允许未初始化且外部静止时调用
    固定容量 1 合法但唯一额度用于哨兵，需要存放业务项时物理容量上限至少为 2
    @param [in] config 本实例保存的配置副本；最大容量为 -1 或不小于初始容量，传入的对象只借用至返回
    @return Success表示配置已保存；InvalidState或InvalidConfiguration保持原配置，回调复制失败返回AllocationFailure
    */
    LockFreeQueueResult configurePool(const LockFreeQueuePoolConfig& config);

    /** 静止且未初始化时选择计数方式，默认保持统一计数
    @param [in] distributed true 减少生产者共同写入；size/empty 改为遍历已使用的生产者位置
    @return 已初始化则拒绝，成功后仍保持近似 size 和精确静止计数语义
    */
    LockFreeQueueResult configureProducerCounters(bool distributed);

    /** 配置消费者按已取项数触发自动维护的间隔与预算，仅限初始化前外部静止时调用
    @param [in] interval 正的消费项数，默认 64；单次消费批次至多触发一次维护
    @param [in] workBudget 每次自动维护的正工作预算，默认 8；显式 maintain 独立传参
    @return Success 表示保存，零参数返回 InvalidConfiguration，已初始化返回 InvalidState
    */
    LockFreeQueueResult configureAutomaticMaintenance(uint32_t interval, size_t workBudget);

    /** 设置等待容量的生产者退避，仅限未初始化且外部静止时调用
    入队等待期间若观察到消费归还，醒来后重新获得快速重试次数。登记等待不重置次数。
    @param [in] retriesBeforeSleep 首次休眠前的重试次数，默认 4096，0 表示直接进入休眠阶段
    @param [in] sleepMilliseconds 后续每次等待的毫秒数，必须为正，默认 1；单线程 Wasm 在此阶段返回资源不可用
    @return Success 表示保存，零时长返回 InvalidConfiguration，已初始化返回 InvalidState；失败保留原设置
    */
    LockFreeQueueResult configureCapacityWait(uint32_t retriesBeforeSleep, uint32_t sleepMilliseconds);

    /** 设置唯一消费者的协作让步间隔；仅限未初始化且外部静止时调用
    @param [in] operations 协作记账阈值，1..65536，默认4096。首项探测和其余已消费前缀分别结算
    每次结算达到剩余额度时让步一次，超额不结转。观察到多名活跃生产者时下一次预算至多 128。
    预约扫描也计费，不承诺每N项或固定时间让步
    @return Success表示设置完成；已初始化返回InvalidState，越界返回InvalidConfiguration，失败保留原值
    */
    LockFreeQueueResult configureConsumerYieldInterval(uint32_t operations);

    /** 静止且未初始化时选择可取消预约的 FIFO；默认关闭，关闭时以槽位发布 CAS 排序
    @param [in] enabled true 时重叠投递按最终有效预约排序，未填充预约可被消费者取消并由投递方重试
    @return 已初始化则拒绝；两种方式均保持非重叠操作 FIFO，不等待某个暂停生产者
    */
    LockFreeQueueResult configureCancelableReservations(bool enabled);

    /** 静止且未初始化时选择仅借用外部载荷模式；默认关闭
    @param [in] enabled true 时初始化成功后只接纳 Entry 入队，值 push 返回 false，值 tryPush 返回 InvalidConfiguration
    @return 每个外部载荷占一个额度。改回值模式若现有容量超出寻址上限，返回 InvalidConfiguration 并保持原模式
    */
    LockFreeQueueResult configureEntryOnly(bool enabled);

    /** 外部静止下替换扩容算法；空策略恢复默认，复制失败保留原策略
    @param [in] policy 线程安全、短小、不递归调用本池的策略；保存其副本
    @return Success表示替换完成；复制失败返回AllocationFailure并保留原策略
    */
    LockFreeQueueResult setGrowPolicy(const LockFreeQueueGrowPolicy& policy);

    /** 外部静止下替换缩容算法；空策略禁用自动缩容，已退役块继续回收
    @param [in] policy 线程安全、短小、不递归调用本池的策略；保存其副本
    @return Success表示替换完成；复制失败返回AllocationFailure并保留原策略
    */
    LockFreeQueueResult setShrinkPolicy(const LockFreeQueueShrinkPolicy& policy);

    /** 由本线程复制并发布一个元素；竞争持续重试并定期让出执行机会
    容量不足持续重试，按 configureCapacityWait 设置从重试切换为休眠；不返回竞争或满载失败
    单线程Wasm不能阻塞等待消费者，容量重试耗尽后返回false；勿在唯一消费者线程向满池push
    固定容量 1 不存在可用业务额度，在原生平台上等待容量可能永远无法返回
    @param [in] value 待复制的载荷；借用至本次调用返回
    @return true已提交；false为初始化、分配或复制等错误，不传播异常
    */
    bool push(const T& value);

    /** 尝试复制并发布；竞争失败为 Busy，额度已满为 CapacityLimit；失败未接纳
    成功提交后也可能主动让步或短暂退避，不提供调用耗时上限
    单线程Wasm无法完成容量等待时返回ResourceUnavailable；需要等待的业务应在宿主异步重试
    @param [in] value 待复制的载荷；借用至本次调用返回
    @param [in] retryContention true持续重试CAS竞争，false允许返回Busy
    @param [in] retryCapacity true等待容量；按 configureCapacityWait 决定重试次数和随后每次休眠时长；单线程Wasm不能等待时返回ResourceUnavailable
    @return 未初始化返回 NotInitialized，初始化后的 EntryOnly 返回 InvalidConfiguration；仅 Success 表示接纳
    */
    LockFreeQueueResult tryPush(const T& value, bool retryContention = false, bool retryCapacity = false);

    /** 复制并发布一项，成功路径保证发布先于调用者后续的原子读取
    @param [in] value 借用至返回，与 tryPush 使用相同的复制及失败语义
    @param [in] retryContention true持续重试CAS竞争，false允许返回Busy
    @param [in] retryCapacity true等待容量；按 configureCapacityWait 决定重试次数和随后每次休眠时长；单线程Wasm不能等待时返回ResourceUnavailable
    @return 成功时附加完整发布屏障，可与消费者的 SC 屏障及复查配对；不排序返回后的新写入
    */
    LockFreeQueueResult tryPushAndFence(const T& value, bool retryContention = false, bool retryCapacity = false);

    /** 发布调用方拥有的外部载荷；容量、扩缩容、计数、FIFO 与复制入队共用同一队列
    @param [in,out] entry 不得重复提交在队对象；成功后地址和字段保持不变至消费返回或静止 destroy
    @param [in] retryContention true持续重试CAS竞争，false允许返回Busy
    @param [in] retryCapacity true等待容量；按 configureCapacityWait 决定重试次数和随后每次休眠时长；单线程Wasm不能等待时返回ResourceUnavailable
    @return 失败未接纳；值输出接口复制临时 T 后赋值，Entry 地址接口不复制载荷
    */
    LockFreeQueueResult tryPushEntry(LockFreeQueueEntry<T>& entry, bool retryContention = false, bool retryCapacity = false);

    /** 发布外部载荷，并完成发布到调用者后续原子读取之间的屏障
    @param [in,out] entry 借用与失败语义同 tryPushEntry；队列不析构其中的 T
    @param [in] retryContention true持续重试CAS竞争，false允许返回Busy
    @param [in] retryCapacity true等待容量；按 configureCapacityWait 决定重试次数和随后每次休眠时长；单线程Wasm不能等待时返回ResourceUnavailable
    @return 成功时具有与 tryPushAndFence 相同的发布屏障保证
    */
    LockFreeQueueResult tryPushEntryAndFence(LockFreeQueueEntry<T>& entry, bool retryContention = false, bool retryCapacity = false);

    /** 取得可选生产者上下文；成功后必须在队列换代或析构前释放
    @param [in,out] producer 未绑定的上下文；成功后借用本队列，须在换代前 release
    @param [in] retryContention true持续重试CAS竞争，false允许返回未提交竞争状态
    @param [in] retryCapacity true等待可复用容量；退避参数由 configureCapacityWait 设置
    @return Success 表示取得独占登记；已绑定时返回 InvalidState 并保留原绑定，未绑定时失败仍可重试
    */
    LockFreeQueueResult tryAcquireProducer(LockFreeQueueProducer<T>& producer,
        bool retryContention = false, bool retryCapacity = false);

    /** 唯一消费者取出一项；nullptr 表示丢弃，输出赋值异常不移除元素
    @param [out] output 接收值，可为 nullptr；赋值抛异常时输出可能部分改变
    @return true 消费一项，false 观察为空或队列未初始化
    */
    bool pop(T* output);

    /** 仅检查并消费已发布首项，空观察不主动扫描退役段
    @param [out] output 可为空；与 pop 保持相同的赋值及 FIFO 语义
    @return 是否消费一项；唯一消费者需定期调用 maintain 或普通 pop 回收退役段
    */
    bool popReady(T* output);

    /** 唯一消费者有界取出一个 FIFO 前缀并合并归还节点；不进行反转
    @param [out] output 连续输出空间，可为空表示丢弃；至少容纳 min(maximum,16) 项
    @param [in] maximum 本轮预算，内部限制为至多 16 项，0 不取出
    @param [out] consumed 已提交的前缀项数；赋值抛异常时仍准确，异常项留在队首
    @return 是否取到至少一项；异常传播前归还已经成功消费的节点
    */
    bool popReadyBatch(T* output, size_t maximum, size_t& consumed);

    /** 唯一消费者取出至多 64 项的 FIFO 前缀，合并池额度归还；不等待发布者
    @param [out] output 可空，非空时至少容纳 min(maximum,64) 项
    @param [in] maximum 本轮消费预算，0 不取出
    @param [out] consumed 已提交数量；异常保证与 popReadyBatch 相同
    @return 是否取到至少一项；调用方仍须定期维护退役段
    */
    bool popReadyPrefix(T* output, size_t maximum, size_t& consumed);

    /** 唯一消费者在仅外部载荷模式下取出至多 64 个 Entry 地址，不复制或移动其中的 T
    @param [out] output 可空表示丢弃，非空时至少容纳 min(maximum,64) 个地址；返回后 Entry 重新归调用方控制
    @param [in] maximum 本轮预算，0 不取出；与普通前缀接口使用相同 FIFO
    @param [out] consumed 实际取出数量，对应池额度在返回前全部归还
    @return 是否取到至少一项；未配置 EntryOnly 时返回 false 且不消费元素；调用方仍须定期维护
    */
    bool popReadyEntryPrefix(LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed);

    /** 唯一消费者显式扫描已就绪 Entry 前缀，不使用短前缀的单项自适应提示
    @param [out] output 可空表示丢弃，非空时至少容纳 min(maximum,64) 个地址
    @param [in] maximum 本轮预算，0 不取出；只扫描当前段中已发布的连续前缀
    @param [out] consumed 实际取出数量，对应池额度在返回前全部归还
    @return 是否取到至少一项；所有权、FIFO、维护及 EntryOnly 要求同 popReadyEntryPrefix
    */
    bool probeReadyEntryPrefix(LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed);

    /** 唯一消费者显式扫描一个段内的就绪Entry前缀，固定外部额度模式至多256项
    @param [out] output 可空，非空时须容纳min(maximum,256)个地址
    @param [in] maximum 本次预算；可增长池仍使用至多64项的通用回收路径
    @param [out] consumed 实际消费并归还额度的数量
    @return 是否取得前缀；FIFO、所有权及维护契约与probeReadyEntryPrefix相同
    */
    bool probeReadyEntrySpan(LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed);

    /** 唯一消费者只读探测发布首槽，不消费、不维护；不得与其他消费者操作并发
    @return false 为本次空观察；true 也可能是段边界，须调用 pop 系列确认；不能作为销毁许可
    */
    bool possiblyReady() const;

    /** 近似观察队列是否为空；不能用作容量判定或销毁许可
    @return 近似数量是否为零
    */
    bool empty() const;

    /** 近似观察未消费数量；可能计入正在发布项，静止时精确
    @return 未消费项近似数，正在发布或并发观察可能影响结果
    */
    uint64_t size() const;

    /** 唯一消费者执行有预算回收；不启动后台线程，纯空闲需要 owner 主动调用
    @param [in] workBudget 池内轮转检查次数上限。正预算时封段、推进消费游标与对应段回收另计，零不做工作
    @return 策略或时钟结果、实际归还缓存节点数及物理释放容量
    */
    LockFreeQueueMaintenanceResult maintain(size_t workBudget = 64);

    /** 取得弱一致资源快照；不得作为严格接纳额度
    @return 实际容量、预留、空闲、已使用及退役容量、字节与诊断计数
    */
    LockFreeQueuePoolStatistics poolStatistics() const;

    /** 核实当前目标使用的原子宽度是否由无锁后端支持
    @return true表示当前实例使用的发布、计数和保护原子均由无锁后端支持
    */
    bool atomicsLockFree() const;

private:
    typedef LockFreeQueueArena<T> Arena;
    typedef typename Arena::Node Node;
    typedef typename Arena::Block Block;
    typedef typename Arena::Record Record;
    typedef LockFreeQueueChannelPool<T> SegmentPool;

    /** 消费已确认的外部 Entry 前缀，空队列探测不进入本路径
    @param [in] node 当前已发布首项的编码地址，要求外部载荷模式
    @param [out] output 可空；固定EntryOnly池非空时容纳maximum个地址，可增长池至多64个
    @param [in] maximum 已截断的非零预算，范围1..256
    @param [out] consumed 成功消费数量，调用前为零
    @return 是否消费至少一项
    */
    bool consumeEntryPrefix(Node* node, LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed);

    /** 唯一消费者判断普通前缀是否走单项路径，尚有单项预算时扣减一次
    @param [in] maximum 调用方提供的非零消费预算
    @return 显式只取一项或尚有单项预算时返回 true
    */
    bool preferSingle(size_t maximum);

    /** 根据普通前缀实际消费量更新单项预算，显式探测不参与
    @param [in] taken 本次实际取出项数
    @param [in] maximum 调用方提供的非零消费预算
    */
    void notePrefix(size_t taken, size_t maximum);

    /** 消费可能跨多个额度块的外部前缀，临时归还数组只占用本分支的栈
    @param [in] node 由 front 确认的首项地址，已带外部标记
    @param [out] output 可为空，接收原有顺序的外部 Entry 地址
    @param [in] maximum 本次最多消费数量，内部截断为 64
    @param [out] consumed 已提交消费数量
    */
    void consumeVariableEntryPrefix(Node* node, LockFreeQueueEntry<T>** output, size_t maximum, size_t& consumed);

    /** 只读预取已发布的载荷，去除外部 Entry 标记
    @param [in] node 已发布的非空槽位值，借用期间不得释放
    @return 原始载荷地址，所有权不变
    */
    static void* prefetchPayload(Node* node);

    /** 静止时清除队列游标与累计值，保留配置；池内资源由销毁或初始化入口释放
    */
    void resetState();

    /** 成功发布后补足完整屏障；已由后端发布 CAS 完成时只保留编译器屏障
    */
    static void publicationFence();

    /** 申请并构造载荷后用槽位 CAS 发布。未提交时归还本次节点，纯竞争失败可保留私有缓存
    @param [in] value 待复制的载荷；借用至本次调用返回
    @param [in] wait true 持续重试纯竞争，false 可在第一次竞争失败时返回
    @param [in,out] retained 可空的已绑定登记槽；非空时调用者保留租约
    @param [in] yielded 本轮已执行容量退避时避免重复让步
    @return 成功或明确失败状态；失败不接纳当前载荷
    */
    LockFreeQueueResult pushImpl(const T& value, bool wait, Record* retained, bool yielded = false);

    /** 领取一个物理额度并发布外部载荷地址，不在额度节点中再构造 T
    @param [in,out] entry 调用方独占且尚未入队的载荷
    @param [in] wait 是否内部持续重试CAS竞争
    @param [in,out] retained 可空的已登记生产者位置
    @param [in] yielded 本轮已执行容量退避时避免重复让步
    @return 发布或具体失败状态；成功后不再访问 entry
    */
    LockFreeQueueResult pushImpl(LockFreeQueueEntry<T>& entry, bool wait, Record* retained, bool yielded = false);

    /** 值与外部载荷共用重试开关，按实参类型选择单次发布路径
    @param [in,out] value 借用的只读值或独占的外部 Entry，成功后不再访问
    @param [in] retryContention 是否持续重试竞争
    @param [in] retryCapacity 是否持续等待容量
    @param [in,out] retained 可空的已绑定生产者记录
    @return 成功或未提交的具体错误
    */
    template <class Payload>
    LockFreeQueueResult pushRetry(Payload& value, bool retryContention, bool retryCapacity, Record* retained);

    /** 处理首次未提交后的重试，不让等待计数和退避状态进入成功路径
    @param [in,out] value 借用的只读值或外部 Entry，仅在未提交时再次尝试发布
    @param [in] retryContention 是否持续重试竞争
    @param [in] retryCapacity 是否持续等待容量
    @param [in,out] retained 可空的已绑定生产者记录
    @param [in] result 首次操作的未提交结果
    @return 成功或未提交的具体错误
    */
    template <class Payload>
    LockFreeQueueResult retryPushFailure(Payload& value, bool retryContention, bool retryCapacity,
        Record* retained, LockFreeQueueResult result);

    /** 登记槽已满且允许等待时重试，隔离正常绑定路径与容量等待路径
    @param [in,out] producer 尚未绑定的本线程上下文
    @param [in] retryContention 是否持续重试登记槽竞争
    @return 绑定成功或未绑定的具体错误
    */
    LockFreeQueueResult retryAcquireProducer(LockFreeQueueProducer<T>& producer, bool retryContention);

    /** 共同的发布记账与失败回滚，发布地址可为带外部载荷标志的地址
    @param [in] address 发布到通道的地址
    @param [in,out] credit 本次独占的节点池额度
    @param [in,out] record 本次独占的生产者位置
    @return 成功或段池失败状态；失败归还当前额度，纯竞争失败可保留可复用私有缓存
    */
    LockFreeQueueResult publishNode(Node* address, Node* credit, Record& record);

    /** 执行单项消费和空轮询维护，clear 传入块指针以跳过载荷赋值
    @param [in,out] output 值输出指针为空时丢弃。clear 传固定外部额度块，其余池传空块指针并按项解析归属
    @return 是否成功消费一项
    */
    template <class Output>
    bool popImpl(Output output);

    /** 仅解析首项所属的节点池额度，不构造或赋值载荷
    @param [in] address 通道中的完整发布地址
    @param [in] fixed 固定外部专用池的额度块，其余配置传 nullptr
    @param [out] externalOwner 外部载荷的额度所属块，普通载荷为 nullptr
    @return 本项占用的真实节点池额度
    */
    Node* copyFront(Node* address, Block* fixed, Block*& externalOwner);

    /** 读取一个完整发布项，外部载荷只复制并直接返回额度所属块
    @param [in] address 通道中的完整发布地址
    @param [out] output 可空输出；赋值异常时不提交消费
    @param [out] externalOwner 外部载荷的额度所属块；普通载荷为 nullptr
    @return 本项占用的真实节点池额度
    */
    Node* copyFront(Node* address, T* output, Block*& externalOwner);

    /** 复制外部载荷到临时值，再按普通 pop 的赋值规则输出；不移动或修改源对象
    @param [out] output 接收值
    @param [in] source 借用的外部值
    */
    static void assignEntry(T& output, const T& source);

    /** 完成已取得首项的输出、消费和有界维护；空返回路径不进入此函数
    @param [in,out] node 唯一消费者借用的非空首节点
    @param [in,out] output 可空的值输出指针，赋值失败时保留首项。clear 传入块指针，仅归还额度
    @param [out] consumed 可空；成功提交后写1，输出赋值异常时不写入
    @return 成功消费一项
    */
    template <class Output>
    bool consumeNode(Node* node, Output output, size_t* consumed = nullptr);

    /** Issue one bounded CPU hint after four empty observations when publisher parking is eligible
    Sole-consumer state only; neither a scheduler sleep nor a wait for publication
    */
    void relaxEmpty();

    /** 消费已确认非空的同段前缀；异常边界不进入空队列热路径
    @param [in] node 由 front 确认的首项地址，可能带外部标记
    @param [out] output 可为空，接收成功赋值的前缀
    @param [in] maximum 非零消费预算，至多 64
    @param [out] consumed 返回已提交的数量，输出赋值异常时也写回
    @return 是否成功消费至少一项
    */
    bool consumeBatch(Node* node, T* output, size_t maximum, size_t& consumed);

    /** 合并归还已提交前缀，并将异常前提交的项也计入自动维护预算
    @param [in] nodes 本消费者拥有的节点数组，不与其他消费调用重入
    @param [in] externalOwners 可为空的块数组，非空时与 nodes 一一对应，普通载荷对应 nullptr
    @param [in] count 有效节点数，0 至 64
    */
    void releaseBatch(Node* const* nodes, Block* const* externalOwners, size_t count);

    /** 唯一消费者结算已归还的额度，达到配置间隔时执行一次有界维护
    @param [in] count 本次实际消费的正项数，最多一个段
    */
    void accountMaintenance(size_t count);

    /** 归还已知同一块的外部额度，并结算自动维护间隔
    @param [in,out] owner 已取出 Entry 的共同归属块；必须处于 entry-only 模式
    @param [in] count 有效额度数，0 至 256
    */
    void releaseBatch(Block& owner, size_t count);

    /** 归还上下文缓存与登记槽；队列在调用结束前必须存活
    @param [in,out] record 本次操作独占的登记槽；借用至返回
    */
    void releaseProducer(Record& record);

    /** 按赋值异常保证选择 noexcept 移动或复制；不提交消费
    @param [out] output 已验证存在的输出引用；赋值抛异常时可能已被部分修改
    @param [in,out] source 队列仍拥有的载荷；仅在 noexcept 移动路径改变其内容
    @param [in] moveTag 编译期赋值策略标签
    */
    static void assign(T& output, T& source, std::true_type moveTag);

    /** 按赋值异常保证选择 noexcept 移动或复制；不提交消费
    @param [out] output 已验证存在的输出引用；赋值抛异常时可能已被部分修改
    @param [in,out] source 队列仍拥有的载荷；仅在 noexcept 移动路径改变其内容
    @param [in] copyTag 编译期赋值策略标签
    */
    static void assign(T& output, T& source, std::false_type copyTag);

    // 只允许同载荷类型的生产者使用私有发布与归还路径，不向调用方暴露裸登记记录。
    friend class LockFreeQueueProducer<T>;

private:
    // 唯一发布通道，固定池和动态池共用同一 FIFO 算法
    LockFreeQueueChannel<Node, SegmentPool, Record> m_channel;
    // 生命周期之间保留的发布方式；初始化后冻结，默认使用原 CAS 发布顺序
    bool m_cancelableReservations;
    // 生产者已准备发布项的模计数；失败回滚，与消费计数求差
    std::atomic<size_t> m_prepared;
    // 初始化后冻结；true 使用租约位置的私有累计预留
    bool m_distributedCounters;
    // 等待容量时切换到休眠前允许的重试次数，初始化后只读
    uint32_t m_capacityRetriesBeforeSleep;
    // 容量重试进入休眠后的每次等待毫秒数，初始化后只读
    uint32_t m_capacitySleepMilliseconds;
    // 缓存行隔离填充，不承载业务状态
    char m_preparedPadding[64];
    // 唯一消费者自动维护的摊销计数
    size_t m_maintenance;
    // 自动维护触发间隔，单位为消费项，初始化期间冻结
    uint32_t m_maintenanceInterval;
    // 每次自动维护最多执行的工作量
    size_t m_maintenanceBudget;
    // 唯一消费者的短前缀探测间隔；浅队列先逐项读取，定期重新尝试批量
    size_t m_prefixSingleBudget;
    // Sole-consumer cadence for retrying retirement scans during empty polling.
    uint8_t m_emptyReclamation;
    // One bounded CPU hint after four empty value-consumer observations, if eligible.
    uint8_t m_emptyHintBudget;
    // Both counters occupy two bytes of the existing consumer padding.
    char m_consumedPadding[62];
    // 本队列拥有的统一节点池，destroy 释放其全部存储
    Arena m_arena;
};

#include "LockFreeQueue.inl"