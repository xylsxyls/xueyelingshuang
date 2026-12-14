#pragma once
#include <set>

/** 固定编号对应的中文说明、压力分类和独立判定函数
*/
struct LockFreeMapTestEntry
{
public:
    // 用例中文说明
    const char* m_name;
    // 可独立复核的简要判定，场景及输入详见测试主头同号用例
    const char* m_expected;
    // 是否属于压力模式
    bool m_stress;
    // 返回 true 才视为通过
    bool (*m_run)();
};

/** 参数严格校验、结果落盘和资源复核入口
*/
class LockFreeMapTestRunner
{
public:
    /** 校验参数并执行实际存在的用例
    @param [in] argc 包括程序名的参数个数，至少为一
    @param [in] argv 至少含 argc 项的参数数组，每项指向有效的零结尾字符串
    @return 测试进程退出码
    */
    static int run(int argc, char** argv);

    /** 请求正在运行的批次在下一用例边界停止，当前项正常汇合
    @note 宿主收到批次开始行后从控制线程调用，不应在信号处理器中调用
    */
    static void requestStop();

    /** 根据宿主实际观察判定批次终态
    @param [in] code 进程退出码，异常退出使用系统实际退出码
    @param [in] timedOut 是否由宿主判为超时
    @param [in] complete 报告尾行及逐项内容是否已由宿主核对完整
    @return 稳定的终态名称，仅 PASS 表示通过
    */
    static const char* outcome(int code, bool timedOut, bool complete);

    /** 以外部参数合同检查错误退出码，不运行递归用例
    @return 非法参数返回 2、报告打开失败返回 3 时通过
    */
    static bool arguments();

private:
    /** 解析并验证选择，参数自检在打开报告前返回
    @param [in] argc 参数个数
    @param [in] argv 只读参数数组
    @param [in] parseOnly 仅校验语法及编号，不触发用例
    @return 校验成功为零，正式执行时返回批次退出码
    */
    static int dispatch(int argc, char** argv, bool parseOnly);

    /** 解析逗号分隔的编号和闭区间
    @param [in] text 完整选择表达式
    @param [out] ids 去重后的编号集合
    @return 所有输入均合法且非空时返回 true
    */
    static bool selection(const char* text, std::set<unsigned>& ids);
};