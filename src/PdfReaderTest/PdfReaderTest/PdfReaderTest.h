#ifndef PDFREADERTEST_H
#define PDFREADERTEST_H

/*
PdfReaderTest 1.1 测试入口与用例

运行方法
在匹配 Qt 5.5.1 的 Windows x64 Release 构建环境中，从 lib 运行。省略参数可打开交互式测试窗口。
    PdfReaderTest1.1.exe --regression --reports reports
    PdfReaderTest1.1.exe --regression --cases 29-32,43 --reports reports
默认执行 40 个离线用例。--cases 支持编号和闭区间，以逗号分隔；17 和 18 已停用。
在线用例 39、40 分别使用独立的测试账号和对应的网关进程，40 需准备高等级账号。
    PdfReaderTest1.1.exe --regression --cases 39 --account-gateway-pid <PID> --account-login <测试账号> --account-password-file <密码文件> --reports reports
报告写入指定目录下的时间戳子目录。核对 results.txt 的 TOTAL、PASS、FAIL 和进程退出码；全部通过时退出 0。

用例编号及检查内容（对应 PdfReaderRegression::run）
 1  缩略图始终单列
 2  短按移动不拖拽不双选
 3  长按重排及正文颜色一致
 4  拖动取消与原位置不变
 5  缩略图比例和独立缩放
 6  正文点击选择与缩放边界
 7  前后插入选择与顺序
 8  Core中文路径覆盖保存及重开
 9  分页命名和冲突前置检查
10  范围导出与非法输入隔离
11  多页可见渲染与边缘拖动滚动
12  失败打开与覆盖取消保留状态
13  保存失败保留原件和恢复文件
14  范围先验证再选择输出
15  Core配置校验快照与实例隔离
16  桌面配置问号按钮与图标
19  DialogManager生命周期与QtControls控件
20  正文滚动同步当前页与缩略图
21  配置单例和显式标题选项
22  阴影生命周期和菜单像素
23  异步接纳身份与忙碌拒绝
24  旧预览与新文档隔离
25  在途关闭与多窗口隔离
26  失败终态及错误信息隔离
27  覆盖原件失败保留工作页序并可重试
28  渲染预算失败终态与缩小后恢复
29  500毫秒初始蓝线和浅蓝透内容蒙层
30  首前尾后蓝线可见并与落点一致
31  按住滚轮及Ctrl滚轮保留拖动状态
32  相邻短距离蓝线及取消重建清理
33  字符串缓冲区与路径边界
34  失败编辑和导出前缀隔离
35  完成回调销毁窗口后的安全收尾
36  账号Core配置与C接口非法状态隔离
37  标题登录与托管账号窗口
38  演示充值及标题拖动窗口缩放
39  真实界面注册及答题VIP充值
40  真实高等级账号登录与答题保级续时
41  异常页几何拒绝及打开插入事务
42  关闭未接纳回滚与异常观察者隔离
43  千页滚动选择与可见位图回收
44  导出检查后同名文件竞争不覆盖

最近验证
2026-12-07 Windows x64 Release 1.1 发布时，默认 40 项全部通过。在线用例的运行环境和结果见以下批次记录。
2026-12-06　PdfReader 1.1 客户端及 Core 回归
Windows x64、VS2013 Release、Qt 5.5.1。Windows 原生插件与离屏插件各自完成默认 40 项回归，均为 40/40。用例 31 在长按前等待侧栏布局稳定；用例 32 等待实际手势取消后再取像素，保留蓝线、选中项及页面内容断言。
另在 Windows 原生插件下运行在线用例 39、40，均通过。真实窗口完成注册、答题发放 VIP1、高等级账号登录、VIP3 保级和续时 180 秒，标题显示与服务器状态一致。
使用独立的 NTW3 网关进程、测试凭据及回环 MySQL。未验证生产公网、其他操作系统或真实支付。
*/

#include "QtControls/MainWindow.h"

#define PDFREADERCORE_USE_C_API
#include "PdfReaderCore/PdfReaderCoreAPI.h"
#undef PDFREADERCORE_USE_C_API

class LineEdit;
class TextEdit;
class Label;

class PdfReaderTest : public MainWindow
{
    Q_OBJECT
public:
    explicit PdfReaderTest(QWidget* parent = nullptr);
    ~PdfReaderTest();

private slots:
    void chooseFile();
    void initCore();
    void openDocument();
    void renderFirstPage();
    void runApiSmoke();

private:
    void log(const QString& text);
    QString lastError() const;

private:
    PdfReaderCoreHandle m_handle;
    LineEdit* m_pathEdit;
    LineEdit* m_passwordEdit;
    Label* m_pageCountLabel;
    TextEdit* m_logEdit;
};

#endif