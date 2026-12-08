#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "TestCaseRegistry.h"
#include <QStringList>
#include <QRegExp>

const std::map<TestCaseId, TestCaseMetadata> kTestCases =
    {
        {CaseCppLifecycle, {QStringLiteral("未初始化、空路径及倍率边界应返回约定结果"), TestInstant, "legacy", 30000}},
        {CaseRepeatedInit, {QStringLiteral("反复初始化20次并释放，不得残留初始化状态"), TestPressure, "legacy", 60000}},
        {CaseCApiLifecycle, {QStringLiteral("C接口生命周期和非法参数返回值正确"), TestInstant, "legacy", 30000}},
        {CaseCApiMedia, {QStringLiteral("C接口打开、预览、逐帧及异步播放暂停正确"), TestInstant, "legacy", 30000}},
        {CaseMediaControl, {QStringLiteral("预览覆盖目标帧，短AB包括B帧，暂停不清音频，调速不丢定位"), TestInstant, "legacy", 30000}},
        {CaseConfiguration, {QStringLiteral("C和C++独立配置、错误描述及参数校验一致"), TestInstant, "legacy", 30000}},
        {CaseFullLoopCache, {QStringLiteral("完整缓存循环接缝及单帧100次循环均正确"), TestPressure, "legacy", 60000}},
        {CasePrefixLoopCache, {QStringLiteral("小缓存循环不得跳过A帧或越过B边界"), TestPressure, "legacy", 60000}},
        {CaseLatestPreview, {QStringLiteral("频繁拖动预览应保留最新目标且安全退出"), TestInstant, "legacy", 30000}},
        {CaseLoopMoveCancel, {QStringLiteral("AB逐帧连续移动与取消不得残留旧操作"), TestInstant, "legacy", 30000}},
        {CaseFrameAndRate, {QStringLiteral("时间溢出保护和实际PCM倍速转换正确"), TestInstant, "legacy", 30000}},
        {CaseReentry, {QStringLiteral("回调重入应拒绝，关闭后不得再输出旧帧"), TestInstant, "legacy", 30000}},
        {CaseMediaAndPixels, {QStringLiteral("AVI和MP4可打开，切镜颜色及错误后恢复正确"), TestInstant, "core", 30000}},
        {CaseAbBoundary, {QStringLiteral("25fps独立帧表的AB左右边界与末帧正确"), TestInstant, "core", 30000}},
        {CasePlayingAb, {QStringLiteral("播放中设置AB不得暂停、清音频或重新启动"), TestInstant, "core", 30000}},
        {CaseAbReentry, {QStringLiteral("手动跳出AB继续播放，重入恢复循环，结尾从零开始"), TestInstant, "core", 30000}},
        {CaseExitRace, {QStringLiteral("打开、定位、预览、逐帧及播放中立即退出各5次"), TestPressure, "core", 60000}},
        {CaseMultiCore, {QStringLiteral("两个Core同时播放，销毁一个不影响另一个"), TestInstant, "core", 30000}},
        {CaseLongPlayback, {QStringLiteral("持续播放2分钟，帧持续输出且结尾正常重播"), TestPressure, "stress", 180000}},
        {CaseLongLoop, {QStringLiteral("短AB持续循环2分钟，输出不断流且循环正常"), TestPressure, "stress", 180000}},
        {CaseEmptyUi, {QStringLiteral("空窗口只出现上浮框，中央加号无提示"), TestInstant, "gui", 30000}},
        {CasePlayPauseUi, {QStringLiteral("单击判定后切换播放，完整双击序列不改变播放状态"), TestInstant, "gui", 30000}},
        {CaseDragUi, {QStringLiteral("32次拖动进度即时跟手，松开定位到正确帧"), TestInstant, "gui", 30000}},
        {CaseSeekKeys, {QStringLiteral("普通左右键按默认2秒跳转，不受AB范围限制"), TestInstant, "gui", 30000}},
        {CaseFractionalKeys, {QStringLiteral("配置为0.5秒时左右键按小数步长跳转"), TestInstant, "gui", 30000}},
        {CaseAbMenu, {QStringLiteral("播放中右键菜单及设置AB不改变播放状态"), TestInstant, "gui", 30000}},
        {CasePausedMenu, {QStringLiteral("暂停时右击定位，画面和进度同步"), TestInstant, "gui", 30000}},
        {CaseFrameKey, {QStringLiteral("悬停AB按方向键只移动一个实际帧并暂停"), TestInstant, "gui", 30000}},
        {CaseResetUi, {QStringLiteral("平移缩放倍率重置，保留AB进度和播放状态"), TestInstant, "gui", 30000}},
        {CaseWindowState, {QStringLiteral("Esc与双击退出全屏恢复目标窗口，重复Esc不反向切换且保持暂停、进度与图钉"), TestInstant, "gui", 30000}},
        {CasePinnedUi, {QStringLiteral("固定浮框避让视频，取消固定后隐藏，Esc退出保持未固定状态"), TestInstant, "gui", 30000}},
        {CaseHelpUi, {QStringLiteral("关于框标题贴边、无描边带阴影、可拖动且两按钮关闭"), TestInstant, "gui", 30000}},
        {CaseQueuedClose, {QStringLiteral("重置尚在执行时关闭窗口，应正常收敛退出"), TestInstant, "gui", 30000}},
        {CaseStartup, {QStringLiteral("独立播放器重复启动，窗口可见并正常退出"), TestPressure, "player", 60000}},
        {CaseDiagnostics, {QStringLiteral("日志实际落盘并包含源码文件信息"), TestInstant, "core", 30000}},
        {CaseSelectionRules, {QStringLiteral("指定范围去重、删除跳过和非法输入判定正确"), TestInstant, "core", 30000}},
        {CaseButtonVisuals, {QStringLiteral("工具提示、按钮按下态和进度圆点悬停按下态正确"), TestInstant, "gui", 30000}},
        {CaseThreadStopRace, {QStringLiteral("任务切换中停止当前任务并回收线程200次，不得崩溃或残留线程"), TestPressure, "core", 60000}},
        {CaseRatePitch, {QStringLiteral("0.1至5倍流式音频连续、分块一致且实际PCM供给充足"), TestInstant, "legacy", 30000}},
        {CaseProgressClick, {QStringLiteral("1/2/5倍进度单击后800ms内持续播放，无暂停往返"), TestInstant, "gui", 30000}},
        {CaseAbRateLatency, {QStringLiteral("播放2倍及暂停5倍AB实际完成及时，清除淘汰在途解析"), TestInstant, "gui", 30000}},
        {CaseRateSeekLoopRace, {QStringLiteral("AB与连续调速后24次前后跳转，持续解码不崩溃并正常关闭"), TestPressure, "gui", 90000}},
        {CaseInitialMediaFit, {QStringLiteral("超大视频初始尺寸不超半屏，等比例居中且保留窗口状态"), TestInstant, "gui", 30000}},
        {CaseInputCancel, {QStringLiteral("失焦取消未完成单击、收尾实际拖动，旧手势不影响新媒体"), TestInstant, "gui", 30000}},
        {CaseTestIoBoundary, {QStringLiteral("空素材目录不复用旧路径，报告落盘失败不得计通过"), TestInstant, "core", 30000}},
        {CaseKaraokeTimeline, {QStringLiteral("录音前补静音、跳过补空白、回录只覆盖新区间并正确映射变速时长"), TestInstant, "legacy", 30000}},
        {CaseKaraokePcmTimeline, {QStringLiteral("录音PCM分段、跳过静音、覆盖保留、变速时长及内存边界"), TestInstant, "legacy", 30000}},
        {CaseKaraokeCApi, {QStringLiteral("K歌PCM时间线C ABI生命周期、写入、静音读取和清理"), TestInstant, "legacy", 30000}},
        {CaseKaraokePitchShift, {QStringLiteral("合成纯音升降-7至+7半音，验证频率、范围、时长及Windows独立LGPL动态库"), TestInstant, "legacy", 30000}},
        {CaseKaraokePcmProcessing, {QStringLiteral("麦克风0至5000%实际增益、静音、独立监听和混音饱和边界正确"), TestInstant, "legacy", 30000}},
        {CaseKaraokeCaptureFlow, {QStringLiteral("播放时录制写入时间线，暂停仍监听但不录，未录区间补静音且回录覆盖"), TestInstant, "legacy", 30000}},
        {CaseKaraokeMonitorPcmConversion, {QStringLiteral("监听输出适配不同采样率和声道，分块总时长稳定且非法输入拒绝"), TestInstant, "legacy", 30000}},
        {CaseKaraokeDeviceMonitor, {QStringLiteral("真实麦克风默认关闭、逐设备采集、暂停未录仍监听及开关恢复"), TestInstant, "gui", 60000}},
        {CaseKaraokeNativeBoundary, {QStringLiteral("原生采集空句柄、增益边界、未启动读取和重复停止"), TestInstant, "core", 30000}},
        {CaseKaraokeSpectrum, {QStringLiteral("FFT封装边界及分离频谱的独立幅相、双声道重建、零谱和非法尺寸"), TestInstant, "core", 30000}},
        {CaseKaraokeSeparation, {QStringLiteral("模型分离流水线/串行一致性、重叠配置、短片/尾段、取消与时长；需本地模型"), TestInstant, "core", 120000}},
        {CaseKaraokeExport, {QStringLiteral("麦克风及混音MP3/MP4真实编码、解码、非零音频和变速时长"), TestInstant, "core", 60000}},
        {CaseKaraokeCompleteUi, {QStringLiteral("人声分离进度弹窗、伴奏开关、保存选项、原子保存和取消保护"), TestInstant, "gui", 120000}},
        {CaseKaraokeRecordingEof, {QStringLiteral("录制时保留AB但不循环，5倍到EOF结束，退出录制恢复正常AB"), TestInstant, "core", 30000}},
        {CaseKaraokeDiskRecording, {QStringLiteral("50分钟生成录音分块落盘、覆盖、快照生命周期及采样时长"), TestPressure, "core", 120000}},
        {CaseKaraokeOddVideo, {QStringLiteral("奇数宽高视频导出偶数画布、方向及变速同步"), TestInstant, "core", 120000}},
        {CaseKaraokeRecordingClock, {QStringLiteral("播放暂停调速和小幅跳转均更新录音位置变更标识"), TestInstant, "core", 30000}},
        {CaseKaraokeSmallPopup, {QStringLiteral("小窗口完整浮窗、增益10倍映射、麦克风移除与稳定轨道身份"), TestInstant, "gui", 30000}},
        {CaseKaraokePortableWriter, {QStringLiteral("通用编码器非法输入、编码器可用性、编码或明确错误及资源释放"), TestInstant, "core", 30000}},
        {CaseKaraokeSaveLifecycle, {QStringLiteral("录制停止与浮窗寿命、取消重开、原生保存及整曲MP4"), TestInstant, "gui", 120000}},
        {CaseKaraokeSaveDropdown, {QStringLiteral("播放中保存框内单选、无额外弹窗、保持存活及取消"), TestInstant, "gui", 30000}},
        {CaseKaraokeErrorReturns, {QStringLiteral("K歌存储非法读写/溢出显式失败、保留内容并恢复；分离/导出错误和取消有界返回"), TestInstant, "core", 30000}},
        {CasePlayback1440, {QStringLiteral("1440p音视频连续送显及界面响应"), TestInstant, "gui", 45000}},
        {CasePlayback2160, {QStringLiteral("2160p音视频连续送显及界面响应"), TestInstant, "gui", 45000}},
        {CaseCapturePanel, {QStringLiteral("录屏控制窗设备选择、固定尺寸和多麦克风混录配置"), TestInstant, "gui", 15000}}};

const std::set<int32_t> kDeletedTestIds;

QString TestCaseRegistry::validate()
{
    const TestCaseId declared[] = {CaseCppLifecycle, CaseRepeatedInit, CaseCApiLifecycle, CaseCApiMedia, CaseMediaControl, CaseConfiguration, CaseFullLoopCache, CasePrefixLoopCache, CaseLatestPreview, CaseLoopMoveCancel, CaseFrameAndRate, CaseReentry, CaseMediaAndPixels, CaseAbBoundary, CasePlayingAb, CaseAbReentry, CaseExitRace, CaseMultiCore, CaseLongPlayback, CaseLongLoop, CaseEmptyUi, CasePlayPauseUi, CaseDragUi, CaseSeekKeys, CaseFractionalKeys, CaseAbMenu, CasePausedMenu, CaseFrameKey, CaseResetUi, CaseWindowState, CasePinnedUi, CaseHelpUi, CaseQueuedClose, CaseStartup, CaseDiagnostics, CaseSelectionRules, CaseButtonVisuals, CaseThreadStopRace, CaseRatePitch, CaseProgressClick, CaseAbRateLatency, CaseRateSeekLoopRace, CaseInitialMediaFit, CaseInputCancel, CaseTestIoBoundary, CaseKaraokeTimeline, CaseKaraokePcmTimeline, CaseKaraokeCApi, CaseKaraokePitchShift, CaseKaraokePcmProcessing, CaseKaraokeCaptureFlow, CaseKaraokeMonitorPcmConversion, CaseKaraokeDeviceMonitor, CaseKaraokeNativeBoundary, CaseKaraokeSpectrum, CaseKaraokeSeparation, CaseKaraokeExport, CaseKaraokeCompleteUi, CaseKaraokeRecordingEof, CaseKaraokeDiskRecording, CaseKaraokeOddVideo, CaseKaraokeRecordingClock, CaseKaraokeSmallPopup, CaseKaraokePortableWriter, CaseKaraokeSaveLifecycle, CaseKaraokeSaveDropdown, CaseKaraokeErrorReturns, CasePlayback1440, CasePlayback2160, CaseCapturePanel};
    std::set<int32_t> ids;
    for (size_t i = 0; i < sizeof(declared) / sizeof(declared[0]); ++i)
    {
        if (!ids.insert(declared[i]).second || kTestCases.count(declared[i]) != 1 || kDeletedTestIds.count(declared[i]) != 0)
        {
            return QStringLiteral("用例枚举存在重复、缺登记或与删除ID冲突");
        }
        const TestCaseMetadata& item = kTestCases.at(declared[i]);
        if (item.m_description.isEmpty() || item.m_timeoutMs <= 0 ||
            (item.m_type != TestInstant && item.m_type != TestPressure))
        {
            return QStringLiteral("用例中文说明、类型或超时配置无效");
        }
    }
    return ids.size() == kTestCases.size() ? QString() : QStringLiteral("存在未声明的用例登记");
}

QString TestCaseRegistry::parse(const QString& text, const std::set<int32_t>& active,
    const std::set<int32_t>& deleted, std::vector<int32_t>* selected, std::vector<int32_t>* skipped)
{
    selected->clear();
    skipped->clear();
    std::set<int32_t> unique;
    std::set<int32_t> removed;
    const QStringList parts = QString(text).replace(QStringLiteral("，"), ",").split(',');
    QRegExp expression("^([0-9]+)(?:\\s*-\\s*([0-9]+))?$");
    for (int32_t i = 0; i < parts.size(); ++i)
    {
        if (!expression.exactMatch(parts[i].trimmed()))
        {
            return QStringLiteral("编号格式错误：") + parts[i];
        }
        bool firstOk = false;
        bool lastOk = false;
        int32_t first = expression.cap(1).toInt(&firstOk);
        int32_t last = expression.cap(2).isEmpty() ? first : expression.cap(2).toInt(&lastOk);
        if (!firstOk || (!expression.cap(2).isEmpty() && !lastOk) || first <= 0 || last < first || last - first > 100000)
        {
            return QStringLiteral("编号或范围无效：") + parts[i];
        }
        for (int64_t id = first; id <= last; ++id)
        {
            if (deleted.count(static_cast<int32_t>(id)))
            {
                removed.insert(static_cast<int32_t>(id));
            }
            else if (active.count(static_cast<int32_t>(id)))
            {
                unique.insert(static_cast<int32_t>(id));
            }
            else
            {
                return QStringLiteral("未知用例编号：") + QString::number(id);
            }
        }
    }
    selected->assign(unique.begin(), unique.end());
    skipped->assign(removed.begin(), removed.end());
    return selected->empty() ? QStringLiteral("没有可执行的测试用例") : QString();
}

QString TestCaseRegistry::select(const QString& mode, const QString& text,
    std::vector<int32_t>* selected, std::vector<int32_t>* skipped)
{
    selected->clear();
    skipped->clear();
    const QString error = validate();
    if (!error.isEmpty())
    {
        return error;
    }
    std::set<int32_t> active;
    for (std::map<TestCaseId, TestCaseMetadata>::const_iterator it = kTestCases.begin(); it != kTestCases.end(); ++it)
    {
        active.insert(it->first);
    }
    if (mode == "specified")
    {
        return parse(text, active, kDeletedTestIds, selected, skipped);
    }
    if (mode != "instant" && mode != "pressure" && mode != "all")
    {
        return QStringLiteral("未知测试方式");
    }
    for (int32_t type = 0; type <= 1; ++type)
    {
        for (std::map<TestCaseId, TestCaseMetadata>::const_iterator it = kTestCases.begin(); it != kTestCases.end(); ++it)
        {
            if (it->second.m_type == type && (mode == "all" || (mode == "instant" && type == 0) || (mode == "pressure" && type == 1)))
            {
                selected->push_back(it->first);
            }
        }
    }
    return QString();
}