#pragma once
#include <QtCore/QObject>
#include <QtCore/QString>

/** GUI线程持有的借用窗口身份；Windows同时固定进程、线程及窗口寿命标记
*/
class SplitViewerForeignWindowIdentity : public QObject
{
public:
    /** 在修改窗口样式或父子关系之前取得身份；失败时matches返回false
    @param [in] window 借用原生窗口
    @param [in] parent 拥有本身份的容器
    */
    SplitViewerForeignWindowIdentity(quintptr window, QObject* parent);

    /** 移除仍属于本对象的标记并释放进程身份，不结束外部进程
    */
    ~SplitViewerForeignWindowIdentity();

    /** 校验句柄属于捕获时的窗口寿命，而非仅检查IsWindow
    @param [in] window 本次拟操作的句柄
    @return 原窗口仍存活、进程线程及独占标记均匹配
    */
    bool matches(quintptr window) const;

    /** 取回仍有效的原始句柄，不依赖可变的容器属性
    @return 原窗口身份失效时为0
    */
    quintptr windowId() const;

    /** 取得捕获时的原ID，只用于注销或查找持有记录，不授予原生操作资格
    @return 原始借用ID，窗口销毁后仍保留；操作前必须再次matches
    */
    quintptr capturedWindowId() const;

#ifdef Q_OS_WIN
    /** 发布本次嵌入身份，供输入钩子按窗口代次识别。 */
    bool registerInput();
    /** 撤销当前身份，不移除句柄复用后其他宿主的属性。 */
    void unregisterInput();
#endif
private:
    // 每次成功嵌入获得唯一的进程内标识。
    quintptr m_inputToken;
    // 原句柄只作借用，不负责DestroyWindow
    quintptr m_window;
    // 稳定进程HANDLE，只查询状态，不具有结束进程权限
    quintptr m_process;
    // 捕获原窗口时的所属进程编号
    quint32 m_processId;
    // 捕获原窗口时的所属GUI线程编号
    quint32 m_threadId;
    // 每个身份对象独占的窗口属性；DestroyWindow后系统自动删除
    QString m_cookieName;
};