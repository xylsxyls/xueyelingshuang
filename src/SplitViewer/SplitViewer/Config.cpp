#include "Config.h"
#include <QStandardPaths>
#include <QtWidgets/QApplication>

Config::Config() :
m_coreConfig(),
m_missingImagePreviewLimit(10),
m_missingImagesText(QStringLiteral("有%1张图片暂时无法读取，已保留路径：\n")),
m_restoreCaptionWidth(80),
m_restoreCaptionHeight(32),
m_renderCacheKiB(65536),
m_previewThreshold(1536),
m_previewMinimumEdge(128),
m_taskPollIntervalMs(10),
m_taskRetireRetryMs(20),
m_nativeHookPollMs(20),
m_nativeDispatchIntervalMs(8),
m_nativeDispatchSteps(64),
m_nativeEventBudget(256),
m_nativeControlReserve(16),
m_nativeDragDistance(10),
m_embeddedSyncIntervalMs(100),
m_taskBusyError(QStringLiteral("正在处理当前操作，请稍后再试")),
m_plusBorderWidth(1.0),
m_fileDialogType(10732),
m_aboutDialogType(10733),
m_windowStyle(QString::fromLatin1(
    "QMainWindow { background:#eeeeee; } "
    "QToolBar { background:#f6f6f6; border:0; spacing:6px; padding:6px; } "
    "QToolButton { color:#202020; background:#f6f6f6; border:1px solid #bebebe; border-radius:2px; padding:5px 10px; } "
    "QToolButton:hover { background:#d2e2f6; border-color:#4e84be; } "
    "QStatusBar { color:#222222; background:#f6f6f6; } "
    "QLabel#zoomTip { background:#fffcd6; color:#222222; border:1px solid #5c5c46; padding:5px; } "
    "QMenu { background:#f6f6f6; color:#202020; border:1px solid #bebebe; } "
    "QMenu::item { padding:6px 20px; } QMenu::item:selected { background:#d2e2f6; } "
    "QMenu::item:disabled { color:#909090; }")),
m_fileDialogStyle(QString::fromLatin1("QWidget#splitViewerFileView { background:#f6f6f6; color:#202020; } "
                                      "QLabel#fileDialogTitle { font-weight:bold; padding:4px; } "
                                      "QPushButton { padding:5px 14px; } QLineEdit { padding:4px; }")),
m_aboutDialogStyle(QString::fromLatin1(
    "QWidget#splitViewerAboutView { background:#f7faff; color:#162b48; border:1px solid #cad8e8; } "
    "QLabel#aboutLogo { background:#ffffff; border:1px solid #dce9f5; border-radius:18px; padding:5px; } "
    "QLabel#aboutTitle { color:#102a4a; font-family:'Microsoft YaHei'; font-size:24px; font-weight:bold; } "
    "QLabel#aboutVersion { color:#7187a3; font-family:'Microsoft YaHei'; font-size:13px; } "
    "QLabel#aboutSeparator { background:#dce6f0; } "
    "QLabel#aboutMessage { color:#263f5c; font-family:'Microsoft YaHei'; font-size:14px; } "
    "QPushButton#aboutCloseButton { color:#ffffff; background:#3f9fca; border:1px solid #328db7; border-radius:9px; "
    "padding:8px 30px; font-family:'Microsoft YaHei'; font-weight:bold; } "
    "QPushButton#aboutCloseButton:hover { background:#52add5; border-color:#3f9fca; } "
    "QPushButton#aboutCloseButton:pressed { background:#2f83aa; border-color:#287595; } ")),
m_fileDialogSize(QSize(760, 520)),
m_aboutDialogSize(QSize(520, 340)),
m_aboutShadowEnabled(true),
m_aboutShadowSize(2),
m_aboutTitleHeight(42),
m_aboutTitleFontSize(18),
m_aboutCloseSize(34),
m_aboutCloseRight(4),
m_aboutCloseTop(5),
m_aboutCloseRadius(6),
m_aboutAcceptRadius(9),
m_buttonBorderWidth(1),
m_aboutLogoSize(106),
m_aboutIconSize(94),
m_aboutSpacing(22),
m_aboutTextSpacing(4),
m_aboutSeparatorHeight(1),
m_closeIconSize(24),
m_closeIconInset(5.0),
m_closeIconStroke(1.2),
m_stageMargin(10),
m_toolbarHeightAllowance(42),
m_toolbarIconSize(20),
m_statusMinimumWidth(280),
m_initialScreenFraction(0.5),
m_layerEdgeHitWidth(8.0),
m_splitterHitPadding(4.0),
m_splitterWidth(2.0),
m_borderWidth(1.0),
m_minimumPaneSize(48.0),
m_minimumLayerWidth(90.0),
m_minimumLayerHeight(70.0),
m_plusButtonSize(42.0),
m_plusButtonPadding(8.0),
m_plusArmLength(10.0),
m_plusStroke(3.0),
m_previewStroke(3),
m_previewInset(2),
m_zoomTipOffset(40),
m_zoomTipDurationMs(1000),
m_fullscreenSettleMs(50),
m_thumbnailSize(320),
m_exportAspectWidth(4000),
m_nativeClickTimeoutMs(100),
m_profileMaximumBytes(64LL * 1024 * 1024),
m_logMaximumBytes(20LL * 1024 * 1024),
m_logMaximumCount(5),
m_logConsoleEnabled(false),
m_logEnabled(false),
m_aboutGlyphCanvas(32),
m_aboutGlyphStroke(2.6),
m_applicationTitle(QStringLiteral("分屏看图")),
m_toolbarTitle(QStringLiteral("工具")),
m_openProfileText(QStringLiteral("加载配置")),
m_profileToolTip(QStringLiteral("空工作区加载配置，有内容时保存配置")),
m_saveImageText(QStringLiteral("另存图片")),
m_saveImageToolTip(QStringLiteral("另存当前工作区图片")),
m_newLayerText(QStringLiteral("新建图层")),
m_fullscreenText(QStringLiteral("全屏")),
m_borderText(QStringLiteral("边框")),
m_aboutText(QStringLiteral("关于")),
m_selectImageText(QStringLiteral("选择图片")),
m_imageFilter(QStringLiteral("图片 (*.png *.jpg *.jpeg *.jfif *.bmp *.gif *.webp *.tif *.tiff);;所有文件 (*)")),
m_horizontalSplitText(QStringLiteral("水平分割")),
m_verticalSplitText(QStringLiteral("垂直分割")),
m_deleteLayerText(QStringLiteral("删除图层")),
m_deleteSplitText(QStringLiteral("删除当前分屏")),
m_loadImageText(QStringLiteral("载入图片到当前分屏")),
m_embedWindowText(QStringLiteral("嵌入外部窗口")),
m_detachWindowText(QStringLiteral("解除嵌入")),
m_readImageError(QStringLiteral("无法读取图片：")),
m_openProfileFilter(QStringLiteral("SplitViewer配置 (*.sv);;所有文件 (*)")),
m_saveProfileText(QStringLiteral("保存配置")),
m_defaultProfileName(QStringLiteral("layout.sv")),
m_saveProfileFilter(QStringLiteral("SplitViewer配置 (*.sv)")),
m_profileExtension(QStringLiteral(".sv")),
m_profileSuffix(QStringLiteral("sv")),
m_writeProfileError(QStringLiteral("无法写入配置文件。")),
m_defaultImageName(QStringLiteral("split-view.png")),
m_exportImageFilter(
    QStringLiteral("PNG图片 (*.png);;JPEG图片 (*.jpg *.jpeg);;BMP图片 (*.bmp);;TIFF图片 (*.tif *.tiff);;所有文件 (*)")),
m_imageExtension(QStringLiteral(".png")),
m_writeImageError(QStringLiteral("图片保存失败：")),
m_aboutTitle(QStringLiteral("关于分屏看图")),
m_aboutMessage(QStringLiteral("把多张图片的精彩区域组合到同一屏幕，也可以嵌入动态窗口。")),
m_windowHandlePrompt(QStringLiteral("输入窗口句柄（十进制或0x十六进制）：")),
m_invalidHandleTitle(QStringLiteral("句柄错误")),
m_invalidHandleMessage(QStringLiteral("无法解析窗口句柄。")),
m_embedFailedTitle(QStringLiteral("嵌入失败")),
m_embedFailedMessage(QStringLiteral("当前平台无法创建外部窗口容器。")),
m_windowMissingTitle(QStringLiteral("未找到窗口")),
m_windowMissingMessage(QStringLiteral("当前平台未找到可嵌入的外部窗口。")),
m_baseLayerText(QStringLiteral("基础层")),
m_operationFailedTitle(QStringLiteral("操作失败")),
m_readProfileError(QStringLiteral("无法读取配置：")),
m_profileTooLargeError(QStringLiteral("配置文件过大。")),
m_invalidProfileError(QStringLiteral("不是有效的SplitViewer配置文件。")),
m_overwriteTitle(QStringLiteral("确认覆盖")),
m_overwritePrompt(QStringLiteral("文件已经存在，是否覆盖？\n")),
m_iconPath(QStringLiteral(":/icons/SplitViewer.png")),
m_versionText(QStringLiteral("SplitViewer 1.1")),
m_acceptAboutText(QStringLiteral("知道了")),
m_debugArgument(QStringLiteral("debug")),
m_associationDescription(QStringLiteral("SplitViewer configuration")),
m_stageColor(QColor(128, 128, 128)),
m_canvasColor(QColor(238, 238, 238)),
m_fullscreenColor(QColor(18, 18, 18)),
m_borderColor(QColor(32, 32, 32)),
m_selectedBorderColor(QColor(255, 0, 0)),
m_splitterHoverColor(QColor(214, 214, 214)),
m_splitterColor(QColor(188, 188, 188)),
m_plusBorderColor(QColor(96, 96, 96)),
m_plusColor(QColor(70, 70, 70)),
m_previewColor(QColor(32, 144, 255)),
m_aboutGlyphColor(QColor(43, 125, 214)),
m_closeColor(QColor(63, 84, 108)),
m_transparentColor(QColor(0, 0, 0, 0)),
m_closeHoverColor(QColor(215, 228, 241)),
m_closePressedColor(QColor(199, 216, 233)),
m_closeActiveTextColor(QColor(35, 61, 88)),
m_closeDisabledTextColor(QColor(150, 165, 180)),
m_closeHoverBorderColor(QColor(191, 210, 227)),
m_closePressedBorderColor(QColor(176, 199, 219)),
m_acceptColor(QColor(63, 159, 202)),
m_acceptHoverColor(QColor(82, 173, 213)),
m_acceptPressedColor(QColor(47, 131, 170)),
m_acceptDisabledColor(QColor(170, 188, 207)),
m_acceptTextColor(QColor(255, 255, 255)),
m_acceptDisabledTextColor(QColor(120, 140, 160)),
m_acceptBorderColor(QColor(50, 141, 181)),
m_acceptPressedBorderColor(QColor(40, 117, 149)),
m_acceptDisabledBorderColor(QColor(145, 165, 185)),
m_canvasMinimumSize(QSize(320, 220)),
m_aboutAcceptSize(QSize(128, 40)),
m_aboutMargins(QMargins(30, 26, 30, 24)),
m_statusFormat(L"图层 %d · 当前 %ls · 滚轮缩放 · 拖动平移 · 右键分割"),
m_moveLeftText(QStringLiteral("移动到左边")),
m_moveRightText(QStringLiteral("移动到右边")),
m_moveUpText(QStringLiteral("移动到上面")),
m_moveDownText(QStringLiteral("移动到下面")),
m_moveOverwriteTitle(QStringLiteral("覆盖分屏内容")),
m_moveOverwritePrompt(QStringLiteral("目标分屏已有内容，是否覆盖？")),
m_playerEnvironmentName(QStringLiteral("LUMAPLAYER")),
m_selectMediaText(QStringLiteral("选择图片或视频")),
m_loadMediaText(QStringLiteral("载入图片/视频到当前分屏")),
m_mediaFilter(QStringLiteral(
    "图片和视频 (*.png *.jpg *.jpeg *.jfif *.bmp *.gif *.webp *.tif *.tiff *.mp4 *.mkv *.avi *.mov *.wmv *.flv *.webm *.m4v *.mpg *.mpeg *.ts *.mts *.m2ts *.3gp *.ogv);;图片 (*.png *.jpg *.jpeg *.jfif *.bmp *.gif *.webp *.tif *.tiff);;视频 (*.mp4 *.mkv *.avi *.mov *.wmv *.flv *.webm *.m4v *.mpg *.mpeg *.ts *.mts *.m2ts *.3gp *.ogv);;所有文件 (*)")),
m_videoExtensions({QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("avi"), QStringLiteral("mov"),
    QStringLiteral("wmv"), QStringLiteral("flv"), QStringLiteral("webm"), QStringLiteral("m4v"), QStringLiteral("mpg"),
    QStringLiteral("mpeg"), QStringLiteral("ts"), QStringLiteral("mts"), QStringLiteral("m2ts"), QStringLiteral("3gp"),
    QStringLiteral("ogv")}),
m_closeEmbeddedProcessNames({L"lumaplayer1.1.exe", L"lumaplayer1.0.exe", L"lumaplayer.exe", L"lumaplayer1.1", L"lumaplayer1.0", L"lumaplayer"}),
m_videoStartTimeoutMs(5000),
m_videoCloseTimeoutMs(5000),
m_videoPollIntervalMs(50),
m_maximumPendingVideos(32),
m_videoPlayerMissingError(QStringLiteral("LUMAPLAYER未设置或没有指向有效的播放器程序。")),
m_videoFileMissingError(QStringLiteral("无法读取视频文件：")),
m_videoStartError(QStringLiteral("无法启动播放器：")),
m_videoWindowError(QStringLiteral("未能在限定时间内找到本次启动的播放器窗口：")),
m_videoEmbedError(QStringLiteral("无法将播放器嵌入目标分屏：")),
m_videoCloseError(QStringLiteral("无法确认播放器已关闭，请检查播放器进程或访问权限。")),
m_videoPlatformError(QStringLiteral("当前平台尚未实现按进程识别播放器窗口，视频未加载。")),
m_videoBusyError(QStringLiteral("正在加载的视频数量已达到上限，请稍后再试。")),
m_titleBarConfig(),
m_accountEnabled(true),
m_accountConfig(),
m_accountDeviceFile(),
m_accountNetworkPollMs(10),
m_accountUiPollMs(100),
m_accountDialogType(10734),
m_rechargeDialogType(10735),
m_accountEntrySize(QSize(180, 34)),
m_rechargeEntrySize(QSize(104, 34)),
m_accountDialogSize(QSize(520, 420)),
m_rechargeDialogSize(QSize(560, 600)),
m_accountMinimumWidth(680),
m_accountQrSize(160),
m_accountQrLogoSize(28),
m_accountSpacing(14),
m_accountInputHeight(40),
m_accountSubmitWidth(204),
m_accountMargins(QMargins(28, 22, 28, 24)),
m_accountStyle(QString::fromLatin1(
    "QWidget#splitViewerAccountView { background:#f9fbff; color:#203550; } "
    "QLabel { color:#203550; background:transparent; } "
    "QLabel#accountSummary { background:#eaf3fc; border:1px solid #d8e5f3; border-radius:7px; padding:12px; font-size:17px; font-weight:bold; } "
    "QLabel#accountQuestion { background:#eef4fa; border-radius:7px; padding:12px; font-size:20px; font-weight:bold; } "
    "QLabel#accountHint, QLabel#accountExpiry { color:#7789a0; } "
    "QLineEdit { background:white; color:#203550; border:1px solid #cfdbe8; border-radius:6px; padding:6px 10px; } "
    "QLineEdit:focus { border-color:#4b9dce; } "
    "QPushButton { background:#edf3fa; color:#426487; border:1px solid #cfdeed; border-radius:6px; padding:8px 14px; } "
    "QPushButton:hover { background:#dceaf6; } QPushButton:disabled { color:#9aaabd; background:#edf1f6; } "
    "QPushButton#accountPrimary { background:#3d9cc7; color:white; border-color:#328db7; } "
    "QPushButton#accountPrimary:hover { background:#52add5; } "
    "QPushButton#accountPrimary:disabled { background:#aabed0; border-color:#aabed0; }")),
m_accountSecondaryColor(QColor(237, 243, 250)),
m_accountSecondaryPressedColor(QColor(209, 226, 241)),
m_accountSecondaryDisabledColor(QColor(237, 241, 246)),
m_accountSecondaryBorderColor(QColor(207, 222, 237)),
m_accountQrColor(QColor(35, 68, 91)),
m_accountTitle(QStringLiteral("登录 / 账户")),
m_accountEntry(QStringLiteral("登录 / 注册")),
m_accountRechargeEntry(QStringLiteral("充值 VIP")),
m_accountRechargeTitle(QStringLiteral("分屏看图 VIP")),
m_accountInvalidText(QStringLiteral("非法账户 · 未验证")),
m_accountNormalText(QStringLiteral("普通账户 · VIP 0")),
m_accountVipText(QStringLiteral("VIP %1")),
m_accountLoginHint(QStringLiteral("账号")),
m_accountPasswordHint(QStringLiteral("密码")),
m_accountLoginText(QStringLiteral("登录")),
m_accountRegisterText(QStringLiteral("注册并登录")),
m_accountRefreshText(QStringLiteral("刷新状态")),
m_accountLogoutText(QStringLiteral("退出账号")),
m_accountAnswerHint(QStringLiteral("输入答案")),
m_accountSubmitText(QStringLiteral("提交答案 · 领取 3 分钟")),
m_accountQuestionHint(QStringLiteral("答对下面的题目，获得 3 分钟本项目 VIP")),
m_accountGetQuestionText(QStringLiteral("获取题目 / 再领 3 分钟")),
m_accountRefreshQuestionText(QStringLiteral("换一题")),
m_accountDemoCodeText(QStringLiteral("演示占位码 · 当前不收款")),
m_accountSuccessText(QStringLiteral("领取成功，本项目 VIP 已更新")),
m_accountOfflineText(QStringLiteral("账户服务未连接；看图功能仍可使用")),
m_accountBusyText(QStringLiteral("正在处理，请稍候")),
m_accountReadyText(QStringLiteral("账户已由服务端验证")),
m_accountLoginPrompt(QStringLiteral("请登录后查看或领取分屏看图 VIP")),
m_accountGenericErrorText(QStringLiteral("操作未完成（%1），请重试")),
m_accountChannelDisabledText(QStringLiteral("服务端暂未开启答题体验")),
m_accountExpiryText(QStringLiteral("到期：%1")),
m_accountNoVipText(QStringLiteral("当前未开通有效 VIP")),
m_accountScopeText(QStringLiteral("仅适用于分屏看图，与其他项目 VIP 独立")),
m_accountInvalidAnswerText(QStringLiteral("请输入有效的整数答案")),
m_accountDateTimeFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
m_accountResultTexts()
{
    init();
}

void Config::init()
{
    const QStringList userArguments = QCoreApplication::arguments().mid(1);
    m_logEnabled = userArguments.contains(m_debugArgument, Qt::CaseInsensitive);
    m_nativeDragDistance = QApplication::startDragDistance();
    // 仅显式的本轮离线试运行/诊断关闭账户网络，不伪造账户验证成功
    if (qgetenv("SPLITVIEWER_ACCOUNT_ENABLED") == "0")
    {
        m_accountEnabled = false;
    }
    m_accountDeviceFile = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
        QStringLiteral("/SplitViewer/device.ini");
    const QByteArray deviceFile = qgetenv("SPLITVIEWER_ACCOUNT_DEVICE_FILE");
    if (!deviceFile.isEmpty())
    {
        m_accountDeviceFile = QString::fromLocal8Bit(deviceFile);
    }
    const QByteArray gateway = qgetenv("SPLITVIEWER_ACCOUNT_GATEWAY_PID");
    if (!gateway.isEmpty())
    {
        bool ok = false;
        const int value = QString::fromLatin1(gateway).toInt(&ok);
        m_accountConfig.m_gatewayPid = ok && value >= 0 ? value : -1;
    }
    m_accountResultTexts.insert(1, QStringLiteral("输入不符合账户服务要求，请检查后重试"));
    m_accountResultTexts.insert(2, QStringLiteral("账号或会话验证失败，请重新登录"));
    m_accountResultTexts.insert(3, QStringLiteral("账号或操作存在冲突，请检查后重试"));
    m_accountResultTexts.insert(4, QStringLiteral("题目或会话已过期，请刷新"));
    m_accountResultTexts.insert(5, m_accountOfflineText);
    m_accountResultTexts.insert(6, m_accountBusyText);
    m_accountResultTexts.insert(7, QStringLiteral("答案不正确，请再试一次"));
    m_accountResultTexts.insert(8, QStringLiteral("本次尝试次数已用完，请换题"));
    m_accountResultTexts.insert(9, QStringLiteral("账号或订单不存在，请检查后重试"));
    m_accountResultTexts.insert(10, m_accountChannelDisabledText);
    m_accountResultTexts.insert(12, QStringLiteral("账户服务暂时无法保存，请稍后重试"));
    m_accountResultTexts.insert(13, QStringLiteral("账户服务时间校验失败，请稍后重试"));
    m_accountResultTexts.insert(14, QStringLiteral("本次操作已取消"));
}

Config& Config::instance()
{
    static Config s_config;
    return s_config;
}
