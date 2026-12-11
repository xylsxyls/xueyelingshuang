#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "Config.h"
#include "LumaPlayerHelper.h"
#include <algorithm>
#include <cmath>
#include <QFont>
#include <QFontMetrics>

Config::Config() :
m_captureSubmitFailed(QStringLiteral("无法提交媒体任务，请稍后重试")),
m_captureCountdownCanceled(QStringLiteral("录屏倒计时已取消")),
m_captureEnding(QStringLiteral("正在结束媒体任务…")),
m_captureTitle(QStringLiteral("屏幕录制")),
m_captureFinishing(QStringLiteral("正在收尾，请稍候…")),
m_captureCanceled(QStringLiteral("操作已取消")),
m_captureEnumerationFailed(QStringLiteral("无法枚举录音设备")),
m_captureExists(QStringLiteral("输出文件已存在，请另选文件名")),
m_captureFailure(QStringLiteral("媒体任务分配或编码失败")),
m_captureFullScreen(QStringLiteral("全屏")),
m_captureRegion(QStringLiteral("区域")),
m_captureFrame(QStringLiteral("保存当前视频帧")),
m_captureCrop(QStringLiteral("裁剪原视频（AB / 全片）")),
m_captureHint(QStringLiteral("拖动蓝框内部移动，拖动四角缩放；截视频直接读取原文件，AB不完整时导出全片。")),
m_captureEnumerating(QStringLiteral("正在获取播放设备…")),
m_captureNoMic(QStringLiteral("不录制")),
m_captureCancel(QStringLiteral("取消")),
m_captureStart(QStringLiteral("开始录制")),
m_captureOutputPrefix(QStringLiteral("播放设备：")),
m_captureInputPrefix(QStringLiteral("同时录制麦克风：")),
m_captureNoFrame(QStringLiteral("请先打开有视频画面的文件")),
m_captureCropHint(QStringLiteral("裁剪保留原视频音轨，使用源文件时间，不采用播放倍速或K歌效果。")),
m_capturePngHint(QStringLiteral("保存原尺寸PNG，不包含播放器按钮。")),
m_captureScreenMissing(QStringLiteral("所选显示器已移除，请重新打开设置")),
m_captureCountdownHint(QStringLiteral("确认后显示3、2、1倒计时；在录制框内点停止录制后选择保存位置。")),
m_captureInvalid(QStringLiteral("画面、选区或播放设备不可用，请重新选择")),
m_captureSaveTitle(QStringLiteral("选择保存位置")),
m_captureDefaultName(QStringLiteral("LumaPlayer-截取")),
m_captureScreenChanged(QStringLiteral("显示器配置已变化，请重新选择区域")),
m_captureScreenDenied(QStringLiteral("无法读取屏幕，请检查屏幕录制权限")),
m_capturePngFilter(QStringLiteral("PNG (*.png)")),
m_captureMp4Filter(QStringLiteral("MP4 (*.mp4)")),
m_captureSavedFormat(QStringLiteral("已保存：%ls")),
m_captureRecordingFormat(QStringLiteral("录屏 %d 秒 · 在录制框内停止")),
m_captureExportFormat(QStringLiteral("正在导出 %d%% · 右键摄像机可取消导出")),
m_captureResultFormat(QStringLiteral("媒体处理未完成 (%d)")),
m_captureCommitFormat(QStringLiteral("无法提交目标文件，成品保留在：%ls")),
m_captureRemoveFormat(QStringLiteral("；未完成文件无法删除：%ls")),
m_captureScreenFormat(QStringLiteral("屏幕 %d · %ls")),
m_captureCountdownMs(3000),
m_captureNoticeMs(8000),
m_captureDevicePollMs(100),
m_captureCountdownFontPixels(88),
m_captureCountdownTextColor(143, 222, 255),
m_capturePanelSize(QSize(640, 540)),
m_capturePreviewMinimum(QSize(320, 180)),
m_captureActiveColor(QColor(244, 85, 85)),
m_captureBackground(QColor(12, 17, 24)),
m_captureNoticeBackground(QColor(12, 17, 24, 200)),
m_captureHandleSize(8),
m_captureHandleTolerance(10),
m_captureNoticeMargin(10),
m_captureNoticeHeight(48),
m_windowTitle(QStringLiteral("流光播放器")),
m_applicationIconPath(QStringLiteral(":/icons/LumaPlayer.png")),
m_loadText(QStringLiteral("加载视频")),
m_videoFileFilter(QStringLiteral("视频文件 (*.mp4 *.avi);;所有文件 (*.*)")),
m_setAText(QStringLiteral("设置A点")),
m_setBText(QStringLiteral("设置B点")),
m_clearABText(QStringLiteral("清除AB点")),
m_aLabel(QStringLiteral("A")),
m_bLabel(QStringLiteral("B")),
m_closeText(QStringLiteral("×")),
m_confirmText(QStringLiteral("确认")),
m_timeMeasureText(QStringLiteral("00:00:00")),
m_zoomTextFormat("%d%%"),
m_timeTextFormat("%02d:%02d:%02d"),
m_preciseTimeTextFormat("%02d:%02d:%02d.%03d"),
m_emptySizeDivisor(8),
m_emptyMinSize(38),
m_emptyMaxSize(76),
m_emptyBorderInset(1),
m_emptyStroke(2.0),
m_emptyArmDivisor(4),
m_centerTipSizeDivisor(7),
m_centerTipMinSize(42),
m_centerTipMaxSize(96),
m_zoomTipWidth(84),
m_zoomTipHeight(32),
m_zoomTipRadius(4.0),
m_zoomTipFontSize(11),
m_uiRefreshMs(16),
m_zoomStep(5),
m_zoomFineStep(1),
m_rateStep(100),
m_fallbackDesktopSize(QSize(1280, 720)),
m_initialDesktopFraction(0.5),
m_markerOverlapTolerance(1),
m_menuPaddingVertical(5),
m_menuPaddingLeft(20),
m_menuPaddingRight(26),
m_menuBorderWidth(1),
m_menuBackgroundColor(QColor(20, 20, 20, 235)),
m_menuBorderColor(QColor(255, 255, 255, 80)),
m_menuSelectionColor(QColor(255, 255, 255, 35)),
m_timeTextColor(QColor(235, 235, 235, 230)),
m_playbackPositionColor(QColor(255, 255, 255, 240)),
m_iconColor(QColor(245, 245, 245, 220)),
m_zoomTextColor(QColor(255, 255, 255, 235)),
m_buttonHoverColor(QColor(255, 255, 255, 38)),
m_buttonColor(QColor(255, 255, 255, 8)),
m_playButtonColor(QColor(255, 255, 255, 18)),
m_centerTipBackgroundColor(QColor(0, 0, 0, 95)),
m_emptyButtonColor(QColor(70, 70, 70, 190)),
m_emptyHoverColor(QColor(95, 95, 95, 210)),
m_emptyIconColor(QColor(210, 210, 210, 220)),
m_videoBackgroundColor(QColor(0, 0, 0)),
m_overlayBorderColor(QColor(255, 255, 255, 55)),
m_overlayColor(QColor(16, 16, 16, 220)),
m_textColor(QColor(255, 255, 255, 230)),
m_playHoverColor(QColor(255, 255, 255, 45)),
m_trackColor(QColor(255, 255, 255, 70)),
m_centerTipIconColor(QColor(255, 255, 255, 175)),
m_tipBackgroundColor(QColor(0, 0, 0, 180)),
m_titleButtonSize(22),
m_titleButtonGap(6),
m_titleMargin(8),
m_titleButtonTop(5),
m_titleIconSize(22),
m_windowButtonGroupGap(10),
m_timeWidth(72),
m_timeMargin(6),
m_timeTrackGap(6),
m_minTrackWidth(64),
m_minVideoHeight(24),
m_trackHeight(4),
m_trackHitExtra(2),
m_playButtonBottom(6),
m_timeFontSize(8),
m_fontSize(10),
m_fontFamily(QStringLiteral("楷体")),
m_markerWidth(2),
m_markerHoverWidth(3),
m_markerHeight(12),
m_markerHitWidth(8),
m_markerHitTop(14),
m_markerHitBottom(18),
m_markerLabelWidth(20),
m_markerLabelHeight(14),
m_markerLabelGap(2),
m_timestampPadding(6),
m_timestampGap(6),
m_positionRadius(5),
m_positionDragRadius(6),
m_cornerRadius(3.0),
m_iconCanvasSize(24.0),
m_iconStroke(1.6),
m_pinAngle(35.0),
m_helpWidth(480),
m_helpHeight(450),
m_helpMargin(20),
m_helpSpacing(14),
m_helpTitleSize(15),
m_helpButtonWidth(80),
m_helpButtonHeight(30),
m_themeColor(QColor(35, 140, 255)),
m_loopAColor(QColor(127, 209, 165, 235)),
m_loopBColor(QColor(255, 205, 92, 235)),
m_disabledColor(QColor(110, 115, 125, 160)),
m_helpBackground(QColor(24, 28, 36)),
m_loadIcon(QPainterPath()),
m_captureIcon(QPainterPath()),
m_resetIcon(QPainterPath()),
m_pinIcon(QPainterPath()),
m_minimizeIcon(QPainterPath()),
m_maximizeIcon(QPainterPath()),
m_restoreIcon(QPainterPath()),
m_closeIcon(QPainterPath()),
m_playIcon(QPainterPath()),
m_pauseIcon(QPainterPath()),
m_questionIcon(QPainterPath()),
m_timeTextOffset(2),
m_trackExtension(20),
m_buttonPressOpacity(0.25),
m_buttonPressColor(m_themeColor.lighter(140)),
m_closeButtonColor(QColor(205, 48, 48)),
m_closePressDarkening(140),
m_resetText(QStringLiteral("重置")),
m_pinText(QStringLiteral("固定工具栏")),
m_unpinText(QStringLiteral("取消固定工具栏")),
m_helpTitle(QStringLiteral("关于流光播放器")),
m_helpTooltip(QStringLiteral("帮助")),
m_versionLabel(QStringLiteral("版本 1.1")),
m_helpText(QStringLiteral("加载：点击文件夹或中央加号选择视频，也可双击关联的视频文件。\n播放：空格或播放按钮切换播放/暂停，双击画面切换全屏。\n跳转：左右键前进/后退%g秒；进度条支持点击和拖动。\nAB循环：右键进度条设置A/B；悬停端点后按左右键逐帧调整。手动跳出B点后正常播放，回到区间后恢复循环。\n画面：拖动平移，滚轮缩放，Ctrl+滚轮精调；Ctrl+上下键调整倍速。\n重置：恢复居中、缩放和倍速，保留AB、播放进度和播放状态。\n图钉：斜放时工具栏自动显隐；竖直时固定显示并为视频留出空间。\nFFmpeg、SoundTouch（© Olli Parviainen）适用 LGPL 2.1 或更新版，Qt 适用 LGPL。\n许可证见安装目录 licenses/。用户可按 LGPL 替换或重新链接兼容库，并调试这些修改。\nThis software is based in part on the work of the Independent JPEG Group.")),
m_keyboardSeekSeconds(2.0),
m_logicQueueLimit(512),
m_corePendingLimit(512),
m_topOverlayHeight(32),
m_bottomOverlayHeight(89),
m_playButtonSize(34),
m_progressTrackTop(26),
m_overlayStep(7),
m_mouseIdleHideMs(1000),
m_resizeMargin(7),
m_progressTriggerMargin(15),
m_topTriggerMargin(18),
m_minWindowWidth(160),
m_minWindowHeight(90),
m_minZoomPercent(10),
m_maxZoomPercent(500),
m_volumeNormalPercent(100),
m_volumeStep(5),
m_microphoneMaxGainPercent(500),
m_microphoneGainStep(10),
m_microphoneGainScale(10),
m_karaokeSeparationWindowFrames(261120),
m_karaokeSeparationOverlapFrames(130560),
m_microphoneMaxCount(3),
m_volumePopupSize(44, 194),
m_volumePadding(12),
m_volumeGap(8),
m_volumeRadius(4),
m_volumeIconOffset(-5, 0),
m_volumeMuteButtonOffset(2, 0),
m_volumePressOffset(-2, -1),
m_volumeKnobOffset(1, 0),
m_progressKnobOffset(0, 1),
m_volumeFooterHeight(38),
m_volumeSeparatorColor(QColor(255, 255, 255, 140)),
m_volumeSeparatorHeight(1),
m_volumeMuteColor(QColor(235, 65, 65)),
m_volumeMuteIcon(),
m_volumeMuteText(QStringLiteral("静音")),
m_volumeRestoreText(QStringLiteral("恢复原音量")),
m_volumeLowPercent(33),
m_volumeMediumPercent(66),
m_volumeTooltipFormat(QStringLiteral("音量 %d%%")),
m_speakerIcon(),
m_previewDragIntervalMs(16),
m_audioServiceIntervalMs(5),
m_microphoneDeviceBufferMs(20),
m_microphoneMonitorQueueMs(40),
m_microphoneServiceIntervalMs(2),
m_second100ns(10000000),
m_millisecond100ns(10000),
m_audioMaxQueue100ns(30000000),
m_debugEnabled(false),
m_startupMediaPath(),
m_logMaxFileBytes(20 * 1024 * 1024),
m_logMaxFileCount(8),
m_logInitialized(false),
m_coreConfig(),
m_accountTitleWidth(96),
m_accountWidth(480),
m_accountHeight(460),
m_rechargeTitleWidth(76),
m_rechargeHeight(580),
m_accountQrModuleSize(5),
m_screenCaptureFps(30),
m_accountGatewayPid(0),
m_accountDemoQr(QStringLiteral("1111111011000000001111111100000100000001010100000110111010100111000010111011011101011011010001011101101110101111011100101110110000010010000101010000011111111010101010101111111000000000101101000000000011110010100011101100111010011000111000100010100100001011111001010011011100001101100100111110010011100000011001011100001011111000000011011101011111000101011011000011000000011101010100001000001101010001001010110111000111111100100000000100011101000101001111111001100001101011011100000100111101110001101010111010011101101111100111011101010000000011110111101110101101101101011001010000010111001101100011001111111010110010001001111")),
m_rechargeEntry(QStringLiteral("充值VIP")),
m_rechargeTitle(QStringLiteral("流光播放器 VIP")),
m_accountDemoText(QStringLiteral("演示二维码 · 不可付款")),
m_accountNewQuestion(QStringLiteral("获取题目")),
m_accountGranted(QStringLiteral("答题成功，已增加3分钟流光播放器VIP")),
m_accountChannelDisabled(QStringLiteral("服务器未开放答题充值")),
m_accountSignInFirst(QStringLiteral("请先登录后充值VIP")),
m_accountTitle(QStringLiteral("账号与会员")),
m_accountEntry(QStringLiteral("登录 / 注册")),
m_accountLogin(QStringLiteral("登录")),
m_accountRegister(QStringLiteral("注册并登录")),
m_accountLogout(QStringLiteral("退出账号")),
m_accountRefresh(QStringLiteral("刷新状态")),
m_accountLoginHint(QStringLiteral("账号（3至64字节）")),
m_accountPasswordHint(QStringLiteral("密码（8至128位）")),
m_accountAnswerHint(QStringLiteral("输入计算结果")),
m_accountRecharge(QStringLiteral("获取答题充值题目（3分钟）")),
m_accountSubmitAnswer(QStringLiteral("提交答案")),
m_accountInvalid(QStringLiteral("非法用户 · 未通过账号验证")),
m_accountNormal(QStringLiteral("普通用户 · VIP0")),
m_accountVip(QStringLiteral("VIP%u")),
m_accountConnecting(QStringLiteral("正在连接登录服务，请稍候")),
m_accountUnavailable(QStringLiteral("登录服务连接失败（%d，%d），请检查网关和服务端后重新连接")),
m_accountReconnect(QStringLiteral("重新连接")),
m_accountPending(QStringLiteral("正在处理，请稍候")),
m_accountDone(QStringLiteral("操作成功")),
m_accountFailed(QStringLiteral("操作未完成（%d），请检查输入或重试"))
{

    m_captureIcon.addRoundedRect(QRectF(4, 7, 16, 13), 2, 2);
    m_captureIcon.addEllipse(QPointF(12, 13), 3, 3);
    m_captureIcon.moveTo(7, 7);
    m_captureIcon.lineTo(9, 4);
    m_captureIcon.lineTo(15, 4);
    m_captureIcon.lineTo(17, 7);
    m_loadIcon.moveTo(3, 8);
    m_loadIcon.lineTo(3, 5);
    m_loadIcon.lineTo(9, 5);
    m_loadIcon.lineTo(11, 8);
    m_loadIcon.lineTo(21, 8);
    m_loadIcon.lineTo(19, 19);
    m_loadIcon.lineTo(3, 19);
    m_loadIcon.closeSubpath();
    m_loadIcon.moveTo(10, 11);
    m_loadIcon.lineTo(10, 16);
    m_loadIcon.lineTo(15, 13.5);
    m_loadIcon.closeSubpath();
    m_resetIcon.moveTo(5, 9);
    m_resetIcon.cubicTo(8, 2, 20, 5, 20, 13);
    m_resetIcon.cubicTo(20, 21, 8, 24, 4, 16);
    m_resetIcon.moveTo(5, 4);
    m_resetIcon.lineTo(5, 10);
    m_resetIcon.lineTo(11, 10);
    m_pinIcon.moveTo(8, 3);
    m_pinIcon.lineTo(16, 3);
    m_pinIcon.moveTo(9, 3);
    m_pinIcon.lineTo(9, 10);
    m_pinIcon.lineTo(6, 14);
    m_pinIcon.lineTo(18, 14);
    m_pinIcon.lineTo(15, 10);
    m_pinIcon.lineTo(15, 3);
    m_pinIcon.moveTo(12, 14);
    m_pinIcon.lineTo(12, 22);
    m_minimizeIcon.moveTo(6, 17);
    m_minimizeIcon.lineTo(18, 17);
    m_maximizeIcon.addRect(QRectF(6, 6, 12, 12));
    m_restoreIcon.addRect(QRectF(8, 5, 10, 10));
    m_restoreIcon.addRect(QRectF(5, 9, 10, 10));
    m_closeIcon.moveTo(7, 7);
    m_closeIcon.lineTo(17, 17);
    m_closeIcon.moveTo(17, 7);
    m_closeIcon.lineTo(7, 17);
    m_playIcon.moveTo(9, 6);
    m_playIcon.lineTo(9, 18);
    m_playIcon.lineTo(19, 12);
    m_playIcon.closeSubpath();
    m_pauseIcon.addRect(QRectF(7, 6, 3, 12));
    m_pauseIcon.addRect(QRectF(14, 6, 3, 12));
    m_questionIcon.moveTo(7, 7);
    m_questionIcon.cubicTo(7, 1, 20, 2, 18, 9);
    m_questionIcon.cubicTo(17, 12, 12, 12, 12, 16);
    m_questionIcon.moveTo(12, 20);
    m_questionIcon.lineTo(12, 21);
    m_speakerIcon.moveTo(2, 9);
    m_speakerIcon.lineTo(6, 9);
    m_volumeMuteIcon.moveTo(15, 9);
    m_volumeMuteIcon.lineTo(21, 15);
    m_volumeMuteIcon.moveTo(21, 9);
    m_volumeMuteIcon.lineTo(15, 15);
    m_speakerIcon.lineTo(11, 5);
    m_speakerIcon.lineTo(11, 19);
    m_speakerIcon.lineTo(6, 15);
    m_speakerIcon.lineTo(2, 15);
    m_speakerIcon.closeSubpath();
    for (int32_t index = 0; index < 3; ++index)
    {
        const qreal radius = 4 + index * 3;
        m_volumeArcs[index].arcMoveTo(QRectF(11 - radius, 12 - radius, radius * 2, radius * 2), -55);
        m_volumeArcs[index].arcTo(QRectF(11 - radius, 12 - radius, radius * 2, radius * 2), -55, 110);
    }
}

Config& Config::instance()
{
    static Config s_config;
    return s_config;
}

void Config::init(const QStringList& arguments)
{
    const QFontMetrics timeMetrics(QFont(m_fontFamily, m_timeFontSize));
    m_timeWidth = (std::max)(m_timeWidth, timeMetrics.width(m_timeMeasureText));
    m_progressTrackTop = (std::max)(m_progressTrackTop, timeMetrics.height() + m_timestampGap);
    m_bottomOverlayHeight = (std::max)(m_bottomOverlayHeight, m_progressTrackTop + m_trackHeight + m_markerLabelGap + m_markerLabelHeight + m_playButtonSize + m_playButtonBottom);
    m_minWindowWidth = (std::max)(m_titleIconSize + 8 * m_titleButtonSize + 8 * m_titleButtonGap +
            2 * m_titleMargin + m_windowButtonGroupGap + m_accountTitleWidth + m_rechargeTitleWidth + 2 * m_titleButtonGap,
        2 * (m_timeMargin + m_timeWidth + m_timeTrackGap) + m_minTrackWidth);
    m_minWindowHeight = m_topOverlayHeight + m_bottomOverlayHeight + m_minVideoHeight;
    m_minWindowHeight = (std::max)(m_minWindowHeight, m_topOverlayHeight + m_bottomOverlayHeight + 4 * m_volumePadding + 2 * m_volumeGap + m_volumeFooterHeight);
    if (!std::isfinite(m_keyboardSeekSeconds) || m_keyboardSeekSeconds <= 0.0)
    {
        m_keyboardSeekSeconds = 2.0;
    }
    m_debugEnabled = LumaPlayerHelper::hasDebugArgument(arguments);
    m_startupMediaPath.clear();
    for (int32_t index = 1; index < arguments.size(); ++index)
    {
        const QString& argument = arguments.at(index);
        if (!argument.isEmpty() && argument.compare(QStringLiteral("debug"), Qt::CaseInsensitive) != 0)
        {
            m_startupMediaPath = argument;
            break;
        }
    }
    lumaPlayerCoreDefaultConfig(&m_coreConfig);
}

void Config::uninit()
{
    m_debugEnabled = false;
    m_startupMediaPath.clear();
    m_logInitialized.store(false);
}