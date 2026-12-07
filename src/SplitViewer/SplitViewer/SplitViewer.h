#ifndef SPLITVIEWER_H
#define SPLITVIEWER_H

#include "SplitViewerHit.h"
#include "SplitViewerRenderCache.h"
#include "QtControls/FramelessMainWindow.h"
#include "SplitViewerCore/SplitViewerCoreAPI.h"
#include <QtCore/QMap>
#include <QtCore/QRectF>
#include <QtGui/QImage>
#include <QtGui/QRegion>
#include <atomic>
#include <functional>
#include <memory>

class QPainter;
class QResizeEvent;
class SplitViewerCanvas;
class QAction;
class ToolBar;
class Label;
class QTimer;
class SplitViewerMediaManager;
class SplitViewerTaskManager;
class SplitViewerAccountController;
class WindowTitleBar;
class PushButton;
struct SplitViewerDocumentSnapshot;

/** Qt桌面主窗口，持有文档和资源映射，协调输入请求及GUI结果；核心算法通过Core调用
*/
class SplitViewer : public FramelessMainWindow
{
    Q_OBJECT
public:
    /** 初始化对象及其默认状态
    @param [in] parent Qt宿主窗口
    */
    explicit SplitViewer(QWidget* parent = nullptr);

    /** 释放本对象持有的资源
    */
    ~SplitViewer();

    /** 观察后台请求，供输入接纳及测试等待使用
    @return 是否存在尚未交付的结果或关闭回收
    */
    bool processing() const;

    /** 绘制工作区及原生窗口拖放预览
    @param [in,out] painter 绘图目标
    @param [in] size 当前画布尺寸，逻辑像素
    */
    void paintCanvas(QPainter& painter, const QSize& size);

    /** 开始鼠标选中、拖动或加号加载操作
    @param [in] point 工作区坐标
    @param [in] button 触发按钮
    @param [in] modifiers 键盘修饰键
    */
    void canvasMousePress(const QPoint& point, Qt::MouseButton button, Qt::KeyboardModifiers modifiers);

    /** 更新拖动、缩放边缘和鼠标提示
    @param [in] point 工作区坐标
    @param [in] buttons 当前按下按钮
    @param [in] modifiers 键盘修饰键
    */
    void canvasMouseMove(const QPoint& point, Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers);

    /** 结束鼠标交互并清除临时拖动状态
    @param [in] point 工作区坐标
    @param [in] button 触发按钮
    @param [in] modifiers 键盘修饰键
    */
    void canvasMouseRelease(const QPoint& point, Qt::MouseButton button, Qt::KeyboardModifiers modifiers);

    /** 处理图片滚轮缩放和缩放提示
    @param [in] point 工作区坐标
    @param [in] delta Qt滚轮angleDelta单位，120表示一个标准刻度
    @param [in] modifiers 键盘修饰键
    */
    void canvasWheel(const QPoint& point, int delta, Qt::KeyboardModifiers modifiers);

    /** 显示命中位置对应的分屏操作菜单
    @param [in] point 工作区坐标
    @param [in] globalPoint 屏幕坐标
    */
    void canvasContextMenu(const QPoint& point, const QPoint& globalPoint);

    /** 处理文件打开或默认位置拖放
    @param [in] path 文件路径
    */
    void canvasFileDropped(const QString& path);

    /** 将拖入的图片加载到实际命中的分屏
    @param [in] path 文件路径
    @param [in] point 工作区坐标
    */
    void canvasFileDroppedAt(const QString& path, const QPoint& point);

    /** 在有效内容区域切换内部全屏
    @param [in] point 工作区坐标
    */
    void canvasDoubleClick(const QPoint& point);

    /** 在画布获得焦点且选中浮动图层时删除整层
    @return 是否实际删除了图层
    */
    bool deleteSelectedLayer();

public slots:
    /** 调整视图比例并同步嵌入窗口尺寸
    */
    void canvasResized();

    /** 创建浮动图层并更新界面
    */
    void newLayer();

    /** 选择并加载配置文件
    */
    void openProfile();

    /** 选择路径并保存配置与缩略图
    */
    void saveProfile();

    /** 选择Qt图片格式并导出当前背景板
    */
    void saveImage();

    /** 切换工作区内部全屏并同步原生窗口
    */
    void toggleFullscreen();

    /** 恢复全屏前的窗口状态和布局
    */
    void leaveFullscreen();

    /** 切换背景板与图层边框
    */
    void toggleBorder();

    /** 显示关于信息
    */
    void showAbout();

    /** 读取用户输入的外部句柄并尝试嵌入
    */
    void embedExternalWindow();

    /** 尝试嵌入鼠标下的外部窗口
    */
    void embedWindowUnderCursor();

    /** 分离当前选中分屏的外部窗口
    */
    void detachExternalWindow();

protected:
    /** 关闭前恢复全部外部窗口
    @param [in] event 输入事件
    */
    void closeEvent(QCloseEvent* event);

    /** 窗口尺寸变化后刷新工作区布局
    @param [in] event 输入事件
    */
    void resizeEvent(QResizeEvent* event);

    /** 平台文件选择适配，返回空串表示用户取消
    @param [in] save 是否保存
    @param [in] title 对话框标题
    @param [in] initial 初始路径
    @param [in] filter 文件过滤器
    @return 选择的路径
    */
    virtual QString browseFile(bool save, const QString& title, const QString& initial, const QString& filter);

    /** 呈现操作失败，测试适配可记录而不阻塞
    @param [in] message 错误描述
    */
    virtual void reportError(const QString& message);

private:
    /** 捕获独立场景并提交有限逻辑修改
    @param [in] work 仅接触快照的Core业务，不借用GUI对象
    @return 是否接纳了本次请求
    */
    bool submitDocumentEdit(const std::function<bool(SplitViewerDocumentSnapshot&)>& work);

    /** 应用完整后台结果，先同步容器映射再替换文档
    @param [in] snapshot 已完成的独立场景
    */
    void applyDocument(const std::shared_ptr<SplitViewerDocumentSnapshot>& snapshot);

    /** 根据接纳状态启用输入，关闭阶段不重新启用
    */
    void updateProcessing();

    /** 创建工具栏、工作区和状态栏
    */
    void buildUi();

    /** 处理平台鼠标通知中的拖入、拖出和双击
    @param [in] event 输入事件
    @param [in] screenPoint 鼠标屏幕位置
    @param [in] id 借用的外部原生窗口句柄，不持有其所有权
    */
    void nativeMouseEvent(int event, const QPoint& screenPoint, WId id);

    /** 刷新保存按钮可用性及状态栏
    */
    void updateStatus();

    /** 根据背景板比例和窗口尺寸计算居中区域
    @param [in] size 当前画布尺寸，逻辑像素
    @return 根据背景板比例和窗口尺寸计算居中区域
    */
    QRectF stageRect(const QSize& size) const;

    /** 将归一化图层矩形转换为背景板像素坐标
    @param [in] rect 区域矩形
    @param [in] stage 背景板像素矩形
    @return 将归一化图层矩形转换为背景板像素坐标
    */
    QRectF normalizedToPixel(const SplitViewerCoreRect& rect, const QRectF& stage) const;

    /** 计算空白分屏中央加号的可点击区域
    @param [in] rect 区域矩形
    @return 计算空白分屏中央加号的可点击区域
    */
    QRectF plusButtonRect(const QRectF& rect) const;

    /** 按图层层叠顺序查询当前命中区域
    @param [in] point 工作区坐标
    @param [in,out] hit 命中结果
    @return 按图层层叠顺序查询当前命中区域是否成功
    */
    bool hitAll(const QPointF& point, SplitViewerHit& hit) const;

    /** 对命中叶节点分屏，并重新绑定嵌入容器
    @param [in] hit 命中结果
    @param [in] direction 分屏方向
    */
    void splitAt(const SplitViewerHit& hit, SplitViewerCoreSplitDirection direction);

    /** 将命中内容移动到同图层的固定方向目标，覆盖须经询问
    @param [in] hit 源叶子命中
    @param [in] direction 移动方向
    */
    void moveAt(const SplitViewerHit& hit, SplitViewerCoreMoveDirection direction);

    /** 删除命中分屏并同步借用节点和嵌入映射
    @param [in] hit 命中结果
    */
    void deleteAt(const SplitViewerHit& hit);

    /** 解除指定图层子树中所有外部窗口的嵌入
    @param [in] root 图层根节点
    */
    void detachEmbeddedTree(SplitViewerCoreNode* root);

    /** 删除浮动图层并同步嵌入窗口及界面状态
    @param [in] index 浮动图层索引
    @return 是否实际删除了图层
    */
    bool deleteLayerAt(int index);

    /** 解码图片后替换叶节点内容，失败保留原内容
    @param [in] leaf 目标叶节点
    @param [in] path 文件路径
    */
    void loadImageToLeaf(SplitViewerCoreNode* leaf, const QString& path);

    /** 将窗口状态及文档交给文件适配层保存
    @param [in] path 文件路径
    @return 将窗口状态及文档交给文件适配层保存是否成功
    */
    bool writeProfile(const QString& path);

    /** 成功加载配置后恢复图片资源并重置交互状态
    @param [in] path 文件路径
    @return 成功加载配置后恢复图片资源并重置交互状态是否成功
    */
    bool readProfile(const QString& path);

    /** 导出背景板图像并恢复所有现场图片变换
    @param [in] size 当前画布尺寸，逻辑像素
    @param [in] includeEmbedded 是否导出嵌入窗口快照
    @return 导出背景板图像并恢复所有现场图片变换
    */
    QImage renderStage(const QSize& size, bool includeEmbedded);

    /** 按边框可见性计算内容区域
    @param [in] owner 父内容矩形，与子区域使用同一坐标系
    @return 按边框可见性计算内容区域
    */
    QRectF contentRect(const QRectF& owner) const;

    /** 将Core分屏几何转换为Qt矩形
    @param [in] owner 父内容矩形，与子区域使用同一坐标系
    @param [in] node 文档持有的节点
    @param [in,out] first 第一子区域
    @param [in,out] splitter 分割线区域
    @param [in,out] second 第二子区域
    */
    void nodeRects(
        const QRectF& owner, SplitViewerCoreNode* node, QRectF& first, QRectF& splitter, QRectF& second) const;

    /** 递归按新区域尺寸更新图片变换
    @param [in] node 文档持有的节点
    @param [in] oldRect 原区域
    @param [in] newRect 新区域
    */
    void scaleViews(SplitViewerCoreNode* node, const QRectF& oldRect, const QRectF& newRect);

    /** 递归同步指定子树中的嵌入窗口
    @param [in] node 文档持有的节点
    @param [in] rect 区域矩形
    @param [in] occlusion 更高图层的画布遮挡区域
    */
    void syncEmbeddedNode(SplitViewerCoreNode* node, const QRectF& rect, const QRegion& occlusion);

    /** 同步背景板和全部图层中的嵌入窗口
    */
    void syncEmbeddedViews();

    /** 查询是否包含内容
    @return 内容类型或图片资源有效时返回true
    */
    bool hasContent() const;

    /** 清除树修改后失效的命中和拖动状态
    */
    void clearInteraction();

    /** 保存有效命中并切换当前图层
    @param [in] hit 命中结果
    */
    void setSelectedHit(const SplitViewerHit& hit);

    /** 将外部窗口嵌入当前选中的空白分屏
    @param [in] windowId 借用的外部窗口句柄
    @return 将外部窗口嵌入当前选中的空白分屏是否成功
    */
    bool embedWindowId(WId windowId);

private:
    // Qt父子关系拥有的画布
    SplitViewerCanvas* m_canvas;
    // Qt父子关系拥有的工具栏
    ToolBar* m_toolbar;
    // 工具栏拥有的配置动作
    QAction* m_saveProfileAction;
    // Qt父子关系拥有的状态标签
    Label* m_statusLabel;
    // 主窗口唯一拥有的Core文档，GUI线程访问
    SplitViewerCoreDocument m_document;
    // 树或交互上下文重置时递增，用于拒绝嵌套窗口返回的过期操作
    quint64 m_documentRevision;
    // 输入暂停结束后恢复原画布焦点，避免Delete和拖动落到其他控件
    bool m_resumeCanvasFocus;
    // 关闭后拒绝排队的鼠标和文件选择结果
    bool m_closing;
    // 主窗口持有的账户GUI协调者，不在GUI执行网络业务。
    SplitViewerAccountController* m_accountController;
    // Qt父子关系拥有的标题账户/充值入口与快照显示计时器。
    WindowTitleBar* m_titleBar;
    PushButton* m_accountEntryButton;
    PushButton* m_rechargeEntryButton;
    QTimer* m_accountTimer;
    // 仅请求执行或关闭收尾时启用，空闲期不轮询
    QTimer* m_closePoll;
    // 上次高亮分割线区域，鼠标移动只使新旧区域失效
    QRect m_hoverSplitter;
    // 当前文档解码图片缓存
    QMap<QString, QImage> m_imageCache;
    // 所有画布重绘共享的有界平滑缩图，不改变原图和Core视图参数
    SplitViewerRenderCache m_renderCache;
    // 按叶子登记的借用窗口宿主；删树前解除嵌入
    QMap<SplitViewerCoreNode*, QWidget*> m_embedded;
    // 每窗口独立的任务提交与结果交付
    SplitViewerTaskManager* m_taskManager;
    // 本窗口拥有的媒体协调者，须在文档和映射成员析构前显式释放
    SplitViewerMediaManager* m_mediaManager;
    // 导出期间禁止改变原生窗口几何
    bool m_exporting;
    // 当前内容全屏状态
    bool m_contentFullscreen;
    // 进入全屏前的窗口布局
    QByteArray m_normalGeometry;
    // 进入全屏前是否最大化
    bool m_wasMaximized;
    // 上次完成布局的舞台区域
    QRectF m_lastStage;
    // 画布拥有的缩放提示控件
    Label* m_zoomTip;
    // GUI线程单次计时器，归主窗口所有，每次滚轮操作重新计时
    QTimer* m_zoomTipTimer;
    // QObject子对象：独立同步原生窗口布局，不依赖绘制或用户再次操作
    QTimer* m_embeddedSyncTimer;
    // 是否正在拖动整层
    bool m_draggingLayer;
    // 是否正在缩放浮动层
    bool m_resizingLayer;
    // 当前参与缩放的边位掩码
    int m_resizeEdges;
    // 是否正在平移图片
    bool m_draggingImage;
    // 上一段拖动起点，画布像素
    QPoint m_dragStart;
    // 拖动开始时的命中矩形
    QRectF m_dragStartRect;
    // 当前借用命中，树改动后清空
    SplitViewerHit m_activeHit;
    // 当前配置保存路径
    QString m_profilePath;
    // 正在拖动的外部窗口，借用不销毁
    WId m_nativeDragWindow;
    // 正在拖出的叶子，借用文档
    SplitViewerCoreNode* m_nativeDragNode;
    // 原生拖动开始的屏幕位置
    QPoint m_nativeDragStart;
    // 上次原生点击的屏幕位置
    QPoint m_nativeLastClick;
    // 上次原生点击时刻，毫秒
    qint64 m_nativeClickTime;
    // 原生窗口拖入预览区域
    QRectF m_nativePreview;
};

#endif