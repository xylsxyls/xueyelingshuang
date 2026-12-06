#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "CoreTestTask.h"
#include "KaraokeBackendTests.h"
#include "LegacyTests.h"
#include "TestConfig.h"
#include "TestCaseRegistry.h"
#include "TestCommandTask.h"
#include "TestMediaHelper.h"
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QCoreApplication>
#include <QCryptographicHash>
#include "TestResults.h"
#include "LogManager/LogManagerAPI.h"
#include "FFmpegCpp/FFmpegCppAPI.h"
#include <QFileInfo>
#include <QDir>
#include <chrono>
#include <thread>
#include <exception>
#include <algorithm>
#include <cmath>
#ifdef _WIN32
#include <Windows.h>
#include <Psapi.h>
#pragma comment(lib, "Psapi.lib")
#endif

extern "C" int RunPureCApiSmoke(void);

/** 用指定分块输入执行同一连续音频流，排空后取得全部输出
@param [in] input 双声道交错PCM
@param [in] rate 千分比倍率
@param [in] chunk 每次输入的每声道帧数
@param [out] output 连续输出样本
@return 完整处理是否成功
*/
static bool RunTempoChunks(const std::vector<int16_t>& input, int32_t rate, size_t chunk,
    std::vector<int16_t>* output)
{
    FFmpegCppAudioTempo tempo;
    if (output == nullptr || chunk == 0 || !tempo.init(48000, 2) || !tempo.setRate(rate))
    {
        return false;
    }
    output->clear();
    for (size_t offset = 0; offset < input.size() / 2;)
    {
        const size_t count = (std::min)(chunk, input.size() / 2 - offset);
        if (!tempo.write(&input[offset * 2], count))
        {
            return false;
        }
        offset += count;
        const size_t ready = tempo.available();
        if (ready > 0)
        {
            const size_t end = output->size();
            output->resize(end + ready * 2);
            if (tempo.read(&(*output)[end], ready) != ready)
            {
                return false;
            }
        }
    }
    if (!tempo.finish())
    {
        return false;
    }
    const size_t end = output->size();
    const size_t ready = tempo.available();
    output->resize(end + ready * 2);
    return ready == 0 || tempo.read(&(*output)[end], ready) == ready;
}

/** 检查分块无关性、时长、音调、连续性和复位边界
@param [in,out] report 用例39的正式结果
*/
static void CheckStreamingTempo(TestResults& report)
{
    const size_t frames = 96000;
    std::vector<int16_t> input(frames * 2);
    for (size_t index = 0; index < frames; ++index)
    {
        const double phase = 2.0 * 3.14159265358979323846 * 220.0 * index / 48000.0;
        const int16_t value = static_cast<int16_t>(10000.0 * std::sin(phase));
        input[index * 2] = value;
        input[index * 2 + 1] = static_cast<int16_t>(-value);
    }
    const int32_t rates[] = {100, 500, 1000, 1500, 2000, 3000, 5000};
    for (size_t rateIndex = 0; rateIndex < sizeof(rates) / sizeof(rates[0]); ++rateIndex)
    {
        const int32_t rate = rates[rateIndex];
        std::vector<int16_t> whole;
        std::vector<int16_t> chunks;
        const bool ok = RunTempoChunks(input, rate, frames, &whole) &&
            RunTempoChunks(input, rate, 257, &chunks);
        report.check(CaseRatePitch, ok && whole == chunks,
            QStringLiteral("流式分块257帧与整段输入结果相同，倍率=") + QString::number(rate));
        if (!ok || chunks.size() < 9600)
        {
            report.check(CaseRatePitch, false, QStringLiteral("输出不足，不能判定音频质量"));
            continue;
        }
        const double seconds = chunks.size() / 2.0 / 48000.0;
        report.check(CaseRatePitch, std::fabs(seconds - 2000.0 / rate) < 0.05,
            QStringLiteral("实际音频时长接近独立预期，秒=") + QString::number(seconds));
        int32_t crossings = 0;
        int32_t maxJump = 0;
        bool channels = true;
        const size_t begin = 2400;
        const size_t end = chunks.size() / 2 - 2400;
        for (size_t index = begin; index < end; ++index)
        {
            const int32_t previous = chunks[(index - 1) * 2];
            const int32_t sample = chunks[index * 2];
            crossings += previous <= 0 && sample > 0 ? 1 : 0;
            maxJump = (std::max)(maxJump, std::abs(sample - previous));
            channels = channels && std::abs(sample + chunks[index * 2 + 1]) <= 2;
        }
        const double frequency = crossings * 48000.0 / (end - begin);
        report.check(CaseRatePitch, std::fabs(frequency - 220.0) < 8.0 && maxJump < 1800 && channels,
            QStringLiteral("连续音频无包边界突跳、双声道不串扰；频率=") + QString::number(frequency) +
                QStringLiteral("，最大相邻采样差=") + QString::number(maxJump));
    }
    FFmpegCppAudioTempo tempo;
    report.check(CaseRatePitch, !tempo.init(0, 2) && !tempo.setRate(1000) && tempo.init(48000, 2) && !tempo.setRate(0) && !tempo.write(nullptr, 1),
        QStringLiteral("未初始化、非法格式、非法速度及空输入被拒绝"));
    tempo.write(&input[0], 257);
    tempo.uninit();
    report.check(CaseRatePitch, tempo.available() == 0 && tempo.init(48000, 2) && tempo.available() == 0,
        QStringLiteral("定位/换媒体重建流，不残留旧音频"));
}

/** 等待真实帧输出到达门槛，退出或超时均返回false
@param [in] video 帧计数器
@param [in] target 期望累计帧数
@param [in] exit 协作停止标记
@return 是否实际达到
*/
static bool WaitFrames(LumaPlayerTestVideoRender& video, int32_t target, const std::atomic<bool>& exit)
{
    const int64_t deadline = LumaPlayerTestHelper::nowMs() + 4000;
    while (!exit.load() && LumaPlayerTestHelper::nowMs() < deadline)
    {
        if (video.stats().m_frameCount >= target)
        {
            return true;
        }
        LumaPlayerTestHelper::sleepMs(5);
    }
    return false;
}

CoreTestTask::CoreTestTask(const QString& mode, const QString& media, const QString& fixture,
    const QString& directory, const std::shared_ptr<TestRunState>& state) :
m_exit(false),
m_mode(mode),
m_media(media),
m_fixture(fixture),
m_directory(directory),
m_state(state)
{

}

void CoreTestTask::stopTask()
{
    m_exit.store(true);
}

void CoreTestTask::doTask()
{
    const int32_t id = m_mode.toInt();
    TestResults report(m_directory, id);
    try
    {
        if (m_exit.load())
        {
            m_state->m_result.store(3);
            m_state->m_done.store(true);
            return;
        }
        if (id == CaseRatePitch)
        {
            CheckStreamingTempo(report);
            LumaPlayerTestAudioRender audio;
            LumaPlayerTestVideoRender video;
            LumaPlayerCore core;
            core.setAudioRender(&audio);
            core.setVideoRender(&video);
            const bool opened = core.init() == LumaPlayerCoreResultSuccess &&
                core.openMedia(m_fixture.toUtf8().constData()) == LumaPlayerCoreResultSuccess;
            report.check(id, opened, QStringLiteral("真实解码链打开本批素材"));
            if (opened)
            {
                const int32_t rates[] = {1000, 2000, 5000};
                for (size_t index = 0; index < 3 && !m_exit.load(); ++index)
                {
                    core.pause();
                    const bool positioned = core.setPlaybackRatePermille(rates[index]) == LumaPlayerCoreResultSuccess &&
                        core.seekTo(0, false) == LumaPlayerCoreResultSuccess;
                    const size_t before = audio.stats().m_pcmBytes;
                    const bool playing = core.play() == LumaPlayerCoreResultSuccess;
                    LumaPlayerTestHelper::sleepMs(400);
                    core.pause();
                    const size_t bytes = audio.stats().m_pcmBytes - before;
                    const LumaPlayerAudioFormat format = core.snapshot().m_mediaInfo.m_audioFormat;
                    const int64_t duration = format.bytesPerFrame() > 0 && format.m_sampleRate > 0 ? static_cast<int64_t>(bytes / format.bytesPerFrame()) * 1000 / format.m_sampleRate : 0;
                    report.check(id, positioned && playing && duration >= 330 && duration <= 700,
                        QStringLiteral("400ms实际播放提供330至700msPCM，不因等待视频帧而饿死音频；倍率=") +
                            QString::number(rates[index]) + QStringLiteral("，音频ms=") + QString::number(duration));
                }
            }
            core.uninit();
            const int32_t result = RunLegacyTest(CaseFrameAndRate, m_fixture.toUtf8().constData(), true,
                (m_directory + "/pitch.txt").toUtf8().constData());
            report.check(id, result == 0, kTestCases.at(static_cast<TestCaseId>(id)).m_description + QStringLiteral("；频率断言详见pitch.txt"));
        }
        else if (id == CaseTestIoBoundary)
        {
            QTemporaryDir temporary(m_directory + "/io-XXXXXX");
            report.check(id, temporary.isValid(), QStringLiteral("创建本批独占临时目录"));
            if (temporary.isValid())
            {
                QString media = "previous.mp4";
                QString fixture = "previous.avi";
                std::atomic<bool> canceled(false);
                const TestConfig config;
                const QString error = TestMediaHelper::prepare(temporary.path(), temporary.path() + "/fixtures",
                    QCoreApplication::applicationFilePath(), canceled, &media, &fixture);
                report.check(id, error == config.m_noVideo && media == "previous.mp4" && fixture == "previous.avi",
                    QStringLiteral("空目录返回未找到视频，不能把上次路径当本次结果"));
                canceled.store(true);
                report.check(id, TestMediaHelper::prepare(temporary.path(), temporary.path() + "/fixtures", QCoreApplication::applicationFilePath(), canceled, &media, &fixture) == config.m_mediaCanceled && media == "previous.mp4" && fixture == "previous.avi", QStringLiteral("取消不发布半成品输出"));
                LumaPlayerTestReport legacy;
                legacy.beginCase("report-boundary");
                legacy.check(true, "report-sentinel");
                legacy.endCase();
                report.check(id, !legacy.writeReport((temporary.path() + "/absent/report.txt").toUtf8().constData()),
                    QStringLiteral("报告父目录不存在时返回失败"));
                const QString path = temporary.path() + QStringLiteral("/中文 报告.txt");
                const bool written = legacy.writeReport(path.toUtf8().constData());
                QFile file(path);
                report.check(id, written && file.open(QIODevice::ReadOnly) && file.readAll().contains("report-sentinel"),
                    QStringLiteral("中文路径完整写入后读回实际报告"));
                file.close();
                TestResults failedOutput(path);
                failedOutput.check(id, true, "expected-report-write-failure");
                report.check(id, failedOutput.failures() == 1, QStringLiteral("JSON落盘失败增加失败数，不伪报通过"));
            }
        }
        else if (id >= 1 && id <= 12)
        {
            const int32_t result = RunLegacyTest(id, m_fixture.toUtf8().constData(), true,
                (m_directory + "/legacy.txt").toUtf8().constData());
            report.check(id, result == 0, kTestCases.at(static_cast<TestCaseId>(id)).m_description + QStringLiteral("；断言详见legacy.txt"));
            if (id == CaseCApiLifecycle)
            {
                report.check(id, RunPureCApiSmoke() == 0, QStringLiteral("独立.c文件编译及C生命周期实际运行"));
            }
        }
        else if (id == CaseKaraokeTimeline)
        {
            const int32_t result = RunLegacyTest(id, m_fixture.toUtf8().constData(), true,
                (m_directory + "/karaoke-timeline.txt").toUtf8().constData());
            report.check(id, result == 0,
                kTestCases.at(static_cast<TestCaseId>(id)).m_description + QStringLiteral("；分段断言详见karaoke-timeline.txt"));
        }
        else if (id == CaseKaraokePcmTimeline)
        {
            const int32_t result = RunLegacyTest(id, m_fixture.toUtf8().constData(), true,
                (m_directory + "/karaoke-pcm-timeline.txt").toUtf8().constData());
            report.check(id, result == 0,
                kTestCases.at(static_cast<TestCaseId>(id)).m_description + QStringLiteral("；分段断言详见karaoke-pcm-timeline.txt"));
        }
        else if (id == CaseKaraokeCApi)
        {
            const int32_t result = RunLegacyTest(id, m_fixture.toUtf8().constData(), true,
                (m_directory + "/karaoke-c-api.txt").toUtf8().constData());
            report.check(id, result == 0,
                kTestCases.at(static_cast<TestCaseId>(id)).m_description + QStringLiteral("；分段断言详见karaoke-c-api.txt"));
        }
        else if (id == CaseKaraokePitchShift)
        {
            const int32_t result = RunLegacyTest(id, m_fixture.toUtf8().constData(), true,
                (m_directory + "/karaoke-pitch-shift.txt").toUtf8().constData());
            report.check(id, result == 0,
                kTestCases.at(static_cast<TestCaseId>(id)).m_description + QStringLiteral("；频率和时长断言详见karaoke-pitch-shift.txt"));
        }
        else if (id == CaseKaraokePcmProcessing)
        {
            const int32_t result = RunLegacyTest(id, m_fixture.toUtf8().constData(), true,
                (m_directory + "/karaoke-pcm-processing.txt").toUtf8().constData());
            report.check(id, result == 0,
                kTestCases.at(static_cast<TestCaseId>(id)).m_description + QStringLiteral("；增益和混音断言详见karaoke-pcm-processing.txt"));
        }
        else if (id == CaseKaraokeCaptureFlow)
        {
            const int32_t result = RunLegacyTest(id, m_fixture.toUtf8().constData(), true,
                (m_directory + "/karaoke-capture-flow.txt").toUtf8().constData());
            report.check(id, result == 0,
                kTestCases.at(static_cast<TestCaseId>(id)).m_description + QStringLiteral("；暂停门控和时间线断言详见karaoke-capture-flow.txt"));
        }
        else if (id == CaseKaraokeMonitorPcmConversion)
        {
            const QString detailsPath = m_directory + "/karaoke-monitor-conversion.txt";
            const int32_t result = RunLegacyTest(id, m_fixture.toUtf8().constData(), true,
                detailsPath.toUtf8().constData());
            report.check(id, result == 0,
                kTestCases.at(static_cast<TestCaseId>(id)).m_description + QStringLiteral("；legacyResult=") +
                    QString::number(result) + QStringLiteral("，断言报告=") + detailsPath +
                    QStringLiteral("，报告存在=") + (QFileInfo::exists(detailsPath) ? QStringLiteral("是") : QStringLiteral("否")));
        }
        else if (id == CaseKaraokeNativeBoundary || id == CaseKaraokeSpectrum || id == CaseKaraokeSeparation || id == CaseKaraokeExport || id == CaseKaraokeRecordingEof || id == CaseKaraokeDiskRecording || id == CaseKaraokeOddVideo || id == CaseKaraokeRecordingClock || id == CaseKaraokePortableWriter || id == CaseKaraokeErrorReturns)
        {
            RunKaraokeBackendCase(id, report, m_directory, m_fixture);
        }
        else if (id == CaseThreadStopRace)
        {
            const int32_t before = CTaskThreadManager::instance().count();
            for (int32_t iteration = 0; iteration < 200 && !m_exit.load(); ++iteration)
            {
                const uint32_t threadId = CTaskThreadManager::instance().init();
                std::shared_ptr<CTaskThread> thread = CTaskThreadManager::instance().getThreadInterface(threadId);
                if (thread == nullptr)
                {
                    report.check(id, false, "regression thread creation failed");
                    break;
                }
                // 有限空任务可能恰好在StopCurTask判空与调用之间完成并被清空。
                std::shared_ptr<std::atomic<bool>> started(new std::atomic<bool>(false));
                /** 发布任务开始后执行有限让步，用于覆盖停止与正常完成交错
                @param [in] exit 借用的任务退出标记，仅在本任务执行期间读取
                */
                std::shared_ptr<TestCommandTask> task(new TestCommandTask([started](const std::atomic<bool>& exit)
                    {
                        started->store(true);
                        for (int32_t step = 0; step < 32 && !exit.load(); ++step)
                        {
                            std::this_thread::yield();
                        }
                    }));
                thread->tryPostTaskResult(task, 1);
                const int64_t deadline = LumaPlayerTestHelper::nowMs() + 1000;
                while (!started->load() && !m_exit.load() && LumaPlayerTestHelper::nowMs() < deadline)
                {
                    std::this_thread::yield();
                }
                for (int32_t stop = 0; stop < 32; ++stop)
                {
                    thread->stopCurTask();
                }
                thread->stopTask(task->getPropertyId());
                thread.reset();
                CTaskThreadManager::instance().uninit(threadId);
                report.check(id, started->load() && CTaskThreadManager::instance().count() == before,
                    "thread stop and reclaim iteration=" + QString::number(iteration + 1));
            }
        }
        else if (id == CaseSelectionRules)
        {
            std::set<int32_t> active;
            active.insert(8);
            active.insert(9);
            active.insert(11);
            active.insert(12);
            std::set<int32_t> deleted;
            deleted.insert(10);
            std::vector<int32_t> selected;
            std::vector<int32_t> skipped;
            report.check(id, TestCaseRegistry::parse("8-12,8", active, deleted, &selected, &skipped).isEmpty() && selected == std::vector<int32_t>({8, 9, 11, 12}) && skipped == std::vector<int32_t>({10}),
                QStringLiteral("闭区间去重并自动跳过已删除10号"));
            const char* invalid[] = {"0", "12-8", "8,99", "8,,9", "-1", "2147483648", "10"};
            for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
            {
                report.check(id, !TestCaseRegistry::parse(invalid[i], active, deleted, &selected, &skipped).isEmpty(),
                    QStringLiteral("应拒绝无效或空选择：") + invalid[i]);
            }
            report.check(id, TestCaseRegistry::validate().isEmpty(), QStringLiteral("枚举与中文登记完整且无冲突"));
        }
        else if (id == CaseDiagnostics)
        {
            LOGINFO("Diagnostic case checks actual log evidence");
            LumaPlayerTestAudioRender audio;
            LumaPlayerTestVideoRender video;
            LumaPlayerCore core;
            core.setAudioRender(&audio);
            core.setVideoRender(&video);
            LOGINFO("Diagnostic logging-disabled begin");
            const bool opened = core.init() == LumaPlayerCoreResultSuccess &&
                core.openMedia(m_fixture.toUtf8().constData()) == LumaPlayerCoreResultSuccess;
            core.uninit();
            LOGINFO("Diagnostic logging-disabled end");
            report.check(id, opened, "diagnostic disabled Core still opens media");
            core.setLogEnabled(true);
            const bool actionsOk = core.init() == LumaPlayerCoreResultSuccess &&
                core.openMedia(m_fixture.toUtf8().constData()) == LumaPlayerCoreResultSuccess &&
                core.setPlaybackRatePermille(2200) == LumaPlayerCoreResultSuccess &&
                core.setLoopAAtPosition(10000000) == LumaPlayerCoreResultSuccess &&
                core.setLoopBAtPosition(20000000) == LumaPlayerCoreResultSuccess &&
                core.seekTo(30000000, true) == LumaPlayerCoreResultSuccess;
            report.check(id, actionsOk, "diagnostic open/rate/AB/seek actual operations");
            for (int32_t sample = 0; sample < 31; ++sample)
            {
                core.snapshot();
            }
            core.uninit();
            // Read numbered segments only; the current-log alias repeats their contents.
            const QStringList logs = QDir(m_directory).entryList(QStringList() << "*.0.log", QDir::Files);
            bool haveLog = false;
            QByteArray evidence;
            for (int32_t index = 0; index < logs.size(); ++index)
            {
                QFile log(m_directory + "/" + logs[index]);
                if (log.open(QIODevice::ReadOnly))
                {
                    const QByteArray text = log.readAll();
                    haveLog = haveLog || text.contains("main.cpp");
                    evidence += text;
                }
            }
            report.check(id, haveLog, QStringLiteral("日志实际落盘并包含源码文件信息"));
            const int32_t disabledBegin = evidence.indexOf("Diagnostic logging-disabled begin");
            const int32_t disabledEnd = evidence.indexOf("Diagnostic logging-disabled end");
            report.check(id, disabledBegin >= 0 && disabledEnd > disabledBegin && !evidence.mid(disabledBegin, disabledEnd - disabledBegin).contains("Core media open"),
                "disabled Core does not emit playback diagnostics");
            report.check(id, evidence.contains("Core media open") && evidence.contains("target=30000000") && evidence.contains("rate=2200") && evidence.contains("hasA=1 A=10000000") && evidence.contains("hasB=1 B=20400000") && evidence.contains(m_fixture.toUtf8()),
                "logs preserve media, requested target, actual rate and exact AB boundaries");
            report.check(id, evidence.contains("Core playback sample") && evidence.contains("frameStart=") && evidence.contains("tickMs=") && evidence.contains("Core seek completed") && evidence.contains("Core diagnostics enabled build="),
                "logs preserve build, actual frames and timestamps without per-frame logging");
            report.check(id, evidence.count("Core playback sample") >= 1 && evidence.count("Core playback sample") <= 2,
                "31 snapshot reads produce at most two sampled playback log entries");
        }
        else
        {
            LumaPlayerTestAudioRender audio;
            LumaPlayerTestVideoRender video;
            LumaPlayerCore core;
            core.setAudioRender(&audio);
            core.setVideoRender(&video);
            core.setLogEnabled(true);
            report.check(2, core.init() == LumaPlayerCoreResultSuccess, "Core init");
            if (core.openMedia(m_fixture.toUtf8().constData()) != LumaPlayerCoreResultSuccess)
            {
                report.check(3, false, QStringLiteral("确定性素材打开失败：") + QString::fromStdString(core.lastError()));
                core.uninit();
            }
            else if (id == CaseLongPlayback || id == CaseLongLoop)
            {
                TestConfig config;
                for (int32_t phase = id == CaseLongPlayback ? 0 : 1; phase <= (id == CaseLongPlayback ? 0 : 1) && !m_exit.load(); ++phase)
                {
                    core.pause();
                    core.clearLoop();
                    if (phase == 1)
                    {
                        report.check(19, core.setLoopAAtPosition(10000000) == LumaPlayerCoreResultSuccess && core.setLoopBAtPosition(11600000) == LumaPlayerCoreResultSuccess, "short AB setup");
                    }
                    core.seekTo(phase == 0 ? 0 : 10000000, false);
                    report.check(19, core.play() == LumaPlayerCoreResultSuccess, "stress play actual result");
                    const int64_t begin = LumaPlayerTestHelper::nowMs();
                    int32_t previous = video.stats().m_frameCount;
                    int64_t lastFrame = begin;
                    int32_t cycles = 0;
                    int64_t lastPts = -1;
                    int32_t samples = 0;
                    bool alive = true;
                    while (!m_exit.load() && LumaPlayerTestHelper::nowMs() - begin < config.m_stressMs)
                    {
                        LumaPlayerTestHelper::sleepMs(100);
                        LumaPlayerTestVideoStats stats = video.stats();
                        if (stats.m_frameCount > previous)
                        {
                            lastFrame = LumaPlayerTestHelper::nowMs();
                            previous = stats.m_frameCount;
                        }
                        alive = alive && LumaPlayerTestHelper::nowMs() - lastFrame < 3000;
                        const std::vector<int64_t> history = video.frameHistory();
                        for (size_t i = 0; i < history.size(); ++i)
                        {
                            if (lastPts >= 0 && history[i] < lastPts)
                            {
                                ++cycles;
                            }
                            lastPts = history[i];
                        }
                        video.clearFrameHistory();
                        if (++samples % 50 == 0)
                        {
#ifdef _WIN32
                            PROCESS_MEMORY_COUNTERS memory = {};
                            memory.cb = sizeof(memory);
                            DWORD handles = 0;
                            GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory));
                            GetProcessHandleCount(GetCurrentProcess(), &handles);
                            LOGINFO("Stress phase=%d elapsed=%lld frames=%d workingSet=%llu handles=%lu", phase,
                                LumaPlayerTestHelper::nowMs() - begin, previous,
                                static_cast<unsigned long long>(memory.WorkingSetSize), handles);
#endif
                            report.check(19, alive, "playback liveness checkpoint phase=" + QString::number(phase) + " elapsedMs=" + QString::number(LumaPlayerTestHelper::nowMs() - begin));
                        }
                    }
                    core.pause();
                    report.check(19, !m_exit.load() && alive && cycles >= 2,
                        "phase=" + QString::number(phase) + " cycles=" + QString::number(cycles));
                }
                core.uninit();
            }
            else
            {
                if (id == CaseMediaAndPixels)
                {
                    report.check(3, core.mediaInfo().m_hasVideo && core.mediaInfo().m_hasAudio, "AVI video/audio streams present");
                    report.check(20, core.previewFrame(9600000) == LumaPlayerCoreResultSuccess, "known red frame at 0.96s");
                    std::vector<uint32_t> colors = video.frameColors();
                    report.check(20, !colors.empty() && ((colors.back() >> 16) & 255) > 200 && (colors.back() & 255) < 30,
                        "decoded first pixel matches independent red fixture");
                    report.check(20, core.previewFrame(10000000) == LumaPlayerCoreResultSuccess, "known blue frame at 1s");
                    colors = video.frameColors();
                    report.check(20, !colors.empty() && (colors.back() & 255) > 200 && ((colors.back() >> 16) & 255) < 30,
                        "decoded first pixel matches independent blue fixture");
                }
                if (id == CaseAbBoundary)
                {
                    report.check(8, core.setLoopAAtPosition(10100000) == LumaPlayerCoreResultSuccess && core.setLoopBAtPosition(20100000) == LumaPlayerCoreResultSuccess, "set frame-rounded AB");
                    LumaPlayerLoopRange range = core.snapshot().m_loopRange;
                    report.check(8, range.start100ns() == 10000000 && range.end100ns() == 20400000,
                        "25fps independent boundary expected [10000000,20400000)");
                    core.seekTo(range.start100ns(), false);
                    video.clearFrameHistory();
                    report.check(8, core.play() == LumaPlayerCoreResultSuccess && WaitFrames(video, video.stats().m_frameCount + 65, m_exit),
                        "play at least two AB cycles");
                    core.pause();
                    std::vector<int64_t> frames = video.frameHistory();
                    bool bounded = !frames.empty();
                    bool endSeen = false;
                    for (size_t i = 0; i < frames.size(); ++i)
                    {
                        bounded = bounded && frames[i] >= range.start100ns() && frames[i] < range.end100ns();
                        endSeen = endSeen || frames[i] == 20000000;
                    }
                    report.check(8, bounded && endSeen, "B frame included; no frame at/after exclusive B");
                }
                if (id == CasePlayingAb)
                {
                    core.clearLoop();
                    core.seekTo(0, false);
                    core.play();
                    WaitFrames(video, video.stats().m_frameCount + 3, m_exit);
                    LumaPlayerTestAudioStats before = audio.stats();
                    report.check(9, core.setLoopAAtPosition(30000000) == LumaPlayerCoreResultSuccess && core.setLoopBAtPosition(50000000) == LumaPlayerCoreResultSuccess, "edit AB while playing");
                    LumaPlayerTestAudioStats after = audio.stats();
                    report.check(9, core.snapshot().m_state == LumaPlayerCoreStatePlaying && before.m_pauseCount == after.m_pauseCount && before.m_flushCount == after.m_flushCount && before.m_resumeCount == after.m_resumeCount, "playing AB edit causes no pause/flush/resume");
                    const LumaPlayerTestAudioStats beforeSeek = audio.stats();
                    report.check(15, core.seekTo(4000000, true) == LumaPlayerCoreResultSuccess && core.snapshot().m_state == LumaPlayerCoreStatePlaying && WaitFrames(video, video.stats().m_frameCount + 3, m_exit), "playing seek produces following real frames");
                    const LumaPlayerTestAudioStats afterSeek = audio.stats();
                    report.check(15, beforeSeek.m_pauseCount == afterSeek.m_pauseCount && beforeSeek.m_resumeCount == afterSeek.m_resumeCount && afterSeek.m_flushCount == beforeSeek.m_flushCount + 1,
                        "playing seek replaces old PCM without pause/resume device round trip");
                    const std::shared_ptr<std::atomic<int32_t>> completed(new std::atomic<int32_t>(0));
                    const std::shared_ptr<std::atomic<int32_t>> failed(new std::atomic<int32_t>(0));
                    for (int32_t point = 0; point < 2; ++point)
                    {
                        LumaPlayerCoreRequest request;
                        request.m_requestId = 100 + point;
                        request.m_operation = point == 0 ? LumaPlayerCoreOperationSetA : LumaPlayerCoreOperationSetB;
                        request.m_position100ns = point == 0 ? 32000000 : 52000000;
                        /** 只累计真实完成及失败数，不阻塞Core完成线程
                        @param [in] result 借用的本次异步AB结果，回调返回后不得保留引用
                        */
                        report.check(15, core.submitAsyncEx(request, [completed, failed](const LumaPlayerCoreCompletion& result)
                                             {
                                                 if (result.m_result != LumaPlayerCoreResultSuccess)
                                                 {
                                                     ++(*failed);
                                                 }
                                                 ++(*completed);
                                             }) == LumaPlayerCoreResultSuccess,
                            "asynchronous AB accepted");
                    }
                    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                    while (completed->load() < 2 && !m_exit.load() && std::chrono::steady_clock::now() < deadline)
                    {
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    }
                    const LumaPlayerLoopRange actual = core.snapshot().m_loopRange;
                    report.check(15, completed->load() == 2 && failed->load() == 0 && actual.start100ns() == 32000000 && actual.end100ns() == 52400000,
                        "two-phase AB reports each completion with exact 25fps boundaries");
                }
                if (id == CaseAbReentry)
                {
                    core.pause();
                    core.setLoopAAtPosition(10000000);
                    core.setLoopBAtPosition(20000000);
                    core.seekTo(30000000, true);
                    report.check(10, WaitFrames(video, video.stats().m_frameCount + 8, m_exit) && video.stats().m_lastTimestamp100ns >= 30000000, "manual seek outside AB continues outside");
                    core.seekTo(12000000, true);
                    video.clearFrameHistory();
                    WaitFrames(video, video.stats().m_frameCount + 40, m_exit);
                    core.pause();
                    std::vector<int64_t> frames = video.frameHistory();
                    bool wrapped = false;
                    for (size_t i = 1; i < frames.size(); ++i)
                    {
                        wrapped = wrapped || frames[i] < frames[i - 1];
                    }
                    report.check(10, wrapped, "manual reentry restores AB looping");
                    core.seekTo(core.mediaInfo().m_duration100ns - 800000, true);
                    video.clearFrameHistory();
                    WaitFrames(video, video.stats().m_frameCount + 35, m_exit);
                    core.pause();
                    frames = video.frameHistory();
                    bool zeroSeen = false;
                    for (size_t i = 0; i < frames.size(); ++i)
                    {
                        zeroSeen = zeroSeen || frames[i] == 0;
                    }
                    report.check(10, zeroSeen, "outside AB EOF restarts at zero");
                }
                core.uninit();
                if (id == CaseExitRace)
                {
                    for (int32_t action = 0; action < 5 && !m_exit.load(); ++action)
                    {
                        for (int32_t iteration = 0; iteration < 5 && !m_exit.load(); ++iteration)
                        {
                            LumaPlayerTestVideoRender output;
                            LumaPlayerCore instance;
                            instance.setVideoRender(&output);
                            instance.init();
                            if (action == 0)
                            {
                                instance.openMediaAsync(m_fixture.toUtf8().constData());
                            }
                            else
                            {
                                instance.openMedia(m_fixture.toUtf8().constData());
                                if (action == 1)
                                {
                                    instance.seekToAsync(30000000, true);
                                }
                                else if (action == 2)
                                {
                                    for (int32_t n = 0; n < 50; ++n)
                                    {
                                        instance.previewFrameAsync(n * 800000);
                                    }
                                }
                                else if (action == 3)
                                {
                                    instance.setLoopAAtPosition(10000000);
                                    instance.setLoopBAtPosition(20000000);
                                    instance.moveLoopPointAsync(LumaPlayerCoreLoopPointA, 1);
                                    instance.cancelLoopPointMove();
                                }
                                else
                                {
                                    instance.setPlaybackRatePermilleAsync(1000);
                                    instance.playAsync();
                                }
                            }
                            instance.uninit();
                            const int32_t count = output.stats().m_frameCount;
                            LumaPlayerTestHelper::sleepMs(30);
                            report.check(16, count == output.stats().m_frameCount && !instance.isInit(),
                                "exit action=" + QString::number(action) + " iteration=" + QString::number(iteration));
                        }
                    }
                }
                if (id == CaseMultiCore)
                {
                    LumaPlayerTestVideoRender firstVideo;
                    LumaPlayerTestVideoRender secondVideo;
                    LumaPlayerCore first;
                    LumaPlayerCore second;
                    first.setVideoRender(&firstVideo);
                    second.setVideoRender(&secondVideo);
                    first.init();
                    second.init();
                    first.openMedia(m_fixture.toUtf8().constData());
                    second.openMedia(m_fixture.toUtf8().constData());
                    first.play();
                    second.play();
                    first.uninit();
                    report.check(17, WaitFrames(secondVideo, secondVideo.stats().m_frameCount + 5, m_exit), "second Core plays after first destroyed");
                    second.uninit();
                }
                if (id == CaseMediaAndPixels)
                {
                    core.init();
                    report.check(3, core.openMedia("Z:/absent-luma-test.mp4") != LumaPlayerCoreResultSuccess, "missing file rejected");
                    report.check(3, core.openMedia(m_media.toUtf8().constData()) == LumaPlayerCoreResultSuccess, "real MP4 opens after error");
                    core.uninit();
                }
            }
        }
        m_state->m_result.store(m_exit.load() ? 3 : (report.failures() == 0 ? 0 : 1));
    }
    catch (const std::exception& error)
    {
        report.check(1, false, QString::fromUtf8(error.what()));
        m_state->m_result.store(1);
    }
    catch (...)
    {
        report.check(1, false, "unhandled test exception");
        m_state->m_result.store(1);
    }
    m_state->m_done.store(true);
}