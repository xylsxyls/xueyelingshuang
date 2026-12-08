#ifndef BATCH_PRINTER_TEST_H
#define BATCH_PRINTER_TEST_H

#include "BatchPrinterTestRunner.h"
#include <QtCore/QThread>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMainWindow>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>

/**
 * BatchPrinter 1.1 客户端测试说明
 *
 * Windows x64 Release 使用与发布目录匹配的 BatchPrinterCore DLL 和 Qt 平台插件。
 * 从构建输出执行 BatchPrinterTest1.1.exe --mode all --release-dir <产品目录> --report-root <可写目录>。
 * --mode instant、stress 分组运行。--mode selected --ids 48,49,50,51 可复查迁移边界。
 * 未传参数显示测试窗口。每次运行新建报告与样本，result.txt 含逐项结论。
 * 成功条件为所有选中项通过且进程退出码为零。取消或超时需检查请求终态和退出耗时。
 * 离线打印用例指定不存在的设备，预期错误来自打印后端。自动回归不向实体设备送纸。
 * Windows x64 Release（2026-12-08）全量 52 项通过。另用 Microsoft Print to PDF 成功提交匿名作业并核验输出 PDF。
 * 资源用例预热后测量重复创建、取消、销毁的句柄和私有字节，结果受系统分配器影响。
 *
 * 1  核心创建与默认配置（瞬时）
 * 2  结构尺寸错误被拒绝（瞬时）
 * 3  文件导入同路径去重（瞬时）
 * 4  拖入目录被拒绝（瞬时）
 * 5  勾选状态修改（瞬时）
 * 6  批量打印选项（瞬时）
 * 7  清单排序（瞬时）
 * 8  扫描追加去重（瞬时）
 * 9  图片页面预览（瞬时）
 * 10  无效页码返回错误（瞬时）
 * 11  无效编辑路径返回错误（瞬时）
 * 12  打印机枚举（瞬时）
 * 13  协作退出（瞬时）
 * 14  空命令拒绝（瞬时）
 * 15  重复创建退出（压力）
 * 16  重复导入清单（压力）
 * 17  重复页面预览（压力）
 * 18  无效打印机编码被拒绝（瞬时）
 * 19  界面事件深拷贝（瞬时）
 * 20  产品主界面启动退出（瞬时）
 * 21  两页 PDF 预览与越界（瞬时）
 * 22  DOC 正文位置表与改名文件（瞬时）
 * 23  WPS 文档表格内容识别（瞬时）
 * 24  TXT 与 CSV 文本预览（瞬时）
 * 25  HTML 与 RTF 文档预览（瞬时）
 * 26  DBF 表格预览（瞬时）
 * 27  XML、MHTML 与 DIF 预览（瞬时）
 * 28  GBK 中文文本与表格预览（瞬时）
 * 29  旧 Word/WPS 空白正文拒绝成功页（瞬时）
 * 30  旧 DOC 正文按字宽换行（瞬时）
 * 31  旧 Word/WPS 强制分页（瞬时）
 * 32  预览 Esc 协作取消（瞬时）
 * 33  Excel 单元格自动换行（瞬时）
 * 34  列表控件复用与份数输入（瞬时）
 * 35  长文本分页重复预览（压力）
 * 36  Excel 日期格式文字与转义（瞬时）
 * 37  Excel 编号补零与可选小数（瞬时）
 * 38  预览多位页码完整提交（瞬时）
 * 39  主窗口忙碌时锁定预览翻页（瞬时）
 * 40  主窗口取消预览后清理关闭（瞬时）
 * 41  RTF 中文双字节转义（瞬时）
 * 42  UTF-8 标记与正文编码一致（瞬时）
 * 43  CSV 引号字段结束校验（瞬时）
 * 44  透明图片彩色灰度合成（瞬时）
 * 45  高分辨率页面重复合成（压力）
 * 46  Office ZIP 备注与目录定位（瞬时）
 * 47  DOCX 多节页眉页脚与页码（瞬时）
 * 48  未登录提交批次（瞬时）
 * 49  并发提交和退出（压力）
 * 50  重复生命周期资源趋势（压力）
 * 51  离线账号界面（瞬时）
 * 52  Office DEFLATE 分块解压、页面比对与损坏 CRC（瞬时）
 */
class BatchPrinterTest : public QMainWindow
{
    Q_OBJECT
public:
    explicit BatchPrinterTest(QWidget* parent = nullptr);
    ~BatchPrinterTest();

private Q_SLOTS:
    void runSelected();
    void runInstant();
    void runStress();
    void runAll();
    void onProgress(const QString& line, int value);
    void onFinished(const QString& message, bool passed);

Q_SIGNALS:
    void progressLine(const QString& line, int value);
    void finishedLine(const QString& message, bool passed);

private:
    void start(const std::string& mode);

    QLineEdit* m_releaseDir;
    QLineEdit* m_reportDir;
    QLineEdit* m_selectedIds;
    QPlainTextEdit* m_output;
    QProgressBar* m_progress;
    QLabel* m_status;
    QPushButton* m_selected;
    QPushButton* m_instant;
    QPushButton* m_stress;
    QPushButton* m_all;
    QThread* m_thread;
};

#endif
