#include "SplitViewerReviewTests.h"
#include "../../SplitViewer/SplitViewer/SplitViewerTaskLifecycleManager.h"
#include "SplitViewerCore/SplitViewerCoreAPI.h"
#include <QtCore/QBuffer>
#include <QtGui/QImage>
#include "SplitViewerTestWindow.h"
#include "SplitViewerTestUiHelper.h"
#include "../../SplitViewer/SplitViewer/SplitViewerMediaManager.h"
#include "../../SplitViewer/SplitViewer/SplitViewerTaskManager.h"
#include "../../SplitViewer/SplitViewer/SplitViewerProfileStore.h"
#include "../../SplitViewer/SplitViewer/SplitViewerRenderCache.h"
#include "../../SplitViewer/SplitViewer/SplitViewerRenderer.h"
#include "../../SplitViewer/SplitViewer/SplitViewerLayoutHelper.h"
#include "../../SplitViewer/SplitViewer/SplitViewerAccountTask.h"
#include "../../SplitViewer/SplitViewer/SplitViewerDeviceHelper.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "QtControls/Widget.h"
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QDir>
#include <QtCore/QLockFile>
#include <QtCore/QElapsedTimer>
#include <QtCore/QCoreApplication>
#include <QtTest/QtTest>
#include <QtGui/QPainter>
#include <climits>

bool SplitViewerReviewTests::run(int32_t id, const QString& directory)
{
    switch (id)
    {
    case 242:
    {
        return packageReplacement();
    }
    case 243:
    {
        return missingImage(directory);
    }
    case 244:
    {
        return relativeImage(directory);
    }
    case 245:
    {
        return imageIsolation(directory);
    }
    case 246:
    {
        return pendingVideo(directory);
    }
    case 247:
    {
        return renderCache();
    }
    case 248:
    {
        return devicePublication(directory);
    }
    case 249:
    {
        return windowGeometry();
    }
    default:
    {
        return false;
    }
    }
}

bool SplitViewerReviewTests::writeDocument(const QString& path, const SplitViewerCoreDocument& document)
{
    QImage image(8, 8, QImage::Format_RGB32);
    image.fill(Qt::gray);
    QByteArray png;
    QBuffer buffer(&png);
    return buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG") &&
        SplitViewerProfileStore::write(path, document, png);
}

bool SplitViewerReviewTests::missingImage(const QString& directory)
{
    const QString imagePath = QDir(directory).absoluteFilePath(QStringLiteral("temporarily-missing.png"));
    const QString original = QDir(directory).absoluteFilePath(QStringLiteral("missing.sv"));
    const QString saved = original; // 产品保存入口更新已打开文件，不伪造不存在的另存入口。
    SplitViewerCoreDocument document;
    document.baseRoot()->view.path = imagePath.toStdWString();
    document.baseRoot()->view.hasImage = true;
    document.baseRoot()->view.contentKind = SPLITVIEWER_CORE_CONTENT_IMAGE;
    if (!writeDocument(original, document))
    {
        return false;
    }
    SplitViewerTestWindow window;
    window.canvasFileDropped(original);
    const bool settled = SplitViewerTestUiHelper::settle(&window);
    QFile evidence(QDir(directory).filePath(QStringLiteral("missing-observed.txt")));
    if (evidence.open(QIODevice::WriteOnly))
    {
        evidence.write(QByteArray("settled=") + QByteArray::number(settled) + "\n" + window.m_errors.join(QLatin1Char('\n')).toUtf8());
    }
    if (!settled || window.m_errors.isEmpty())
    {
        return false;
    }
    window.m_nextFile = saved;
    window.saveProfile();
    SplitViewerCoreDocument restored;
    if (!SplitViewerTestUiHelper::settle(&window) || !SplitViewerTestUiHelper::readDocument(saved, restored) ||
        restored.baseRoot()->view.path != imagePath.toStdWString() || !restored.baseRoot()->view.hasContent() ||
        restored.baseRoot()->view.hasImage || restored.baseRoot()->view.contentKind != SPLITVIEWER_CORE_CONTENT_IMAGE)
    {
        return false;
    }
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(QColor(230, 30, 40));
    if (!image.save(imagePath))
    {
        return false;
    }
    window.m_errors.clear();
    window.canvasFileDropped(saved);
    return SplitViewerTestUiHelper::settle(&window) && window.m_errors.isEmpty() &&
        SplitViewerTestUiHelper::pixel(window.centralWidget(),
            SplitViewerTestUiHelper::expectedStage(window.centralWidget()).center().toPoint(), QColor(230, 30, 40));
}

bool SplitViewerReviewTests::relativeImage(const QString& directory)
{
    const QString previous = QDir::currentPath();
    const QString imagePath = QDir(directory).absoluteFilePath(QStringLiteral("relative.png"));
    const QString saved = QDir(directory).absoluteFilePath(QStringLiteral("relative.sv"));
    const QString legacy = QDir(directory).absoluteFilePath(QStringLiteral("legacy-relative.sv"));
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(Qt::blue);
    bool passed = image.save(imagePath) && QDir::setCurrent(directory);
    {
        SplitViewerTestWindow window;
        window.canvasFileDropped(QStringLiteral("relative.png"));
        passed = SplitViewerTestUiHelper::settle(&window) && passed;
        window.m_nextFile = saved;
        window.saveProfile();
        SplitViewerCoreDocument restored;
        passed = SplitViewerTestUiHelper::settle(&window) &&
            SplitViewerTestUiHelper::readDocument(saved, restored) &&
            QString::fromStdWString(restored.baseRoot()->view.path) == imagePath && passed;
        passed = QDir::setCurrent(QCoreApplication::applicationDirPath()) && passed;
        window.canvasFileDropped(saved);
        passed = SplitViewerTestUiHelper::settle(&window) && window.m_errors.isEmpty() &&
            SplitViewerTestUiHelper::pixel(window.centralWidget(),
                SplitViewerTestUiHelper::expectedStage(window.centralWidget()).center().toPoint(), Qt::blue) && passed;
        restored.baseRoot()->view.path = L"relative.png";
        passed = writeDocument(legacy, restored) && passed;
        window.canvasFileDropped(legacy);
        passed = SplitViewerTestUiHelper::settle(&window) && window.m_errors.isEmpty() &&
            SplitViewerTestUiHelper::pixel(window.centralWidget(),
                SplitViewerTestUiHelper::expectedStage(window.centralWidget()).center().toPoint(), Qt::blue) && passed;
    }
    return QDir::setCurrent(previous) && passed;
}

bool SplitViewerReviewTests::imageIsolation(const QString& directory)
{
    const QString path = QDir(directory).absoluteFilePath(QStringLiteral("isolated.png"));
    QImage image(256, 256, QImage::Format_RGB32);
    image.fill(Qt::red);
    if (!image.save(path))
    {
        return false;
    }
    SplitViewerCoreDocument document;
    document.baseRoot()->makeSplit(SPLITVIEWER_CORE_SPLIT_VERTICAL);
    QMap<QString, QImage> images;
    QMap<SplitViewerCoreNode*, QWidget*> embedded;
    Widget canvas;
    SplitViewerTaskManager tasks(nullptr);
    if (!tasks.init())
    {
        return false;
    }
    SplitViewerRenderCache previews(65536);
    SplitViewerMediaManager media(&document, &images, &embedded, &canvas, &tasks, nullptr, &previews);
    SplitViewerCoreNode* target = document.baseRoot()->first;
    media.load(target, path);
    const bool accepted = tasks.busy();
    // 在GUI交付前真实释放另一叶子，独立媒体变更不得撤销目标的图片。
    media.release(document.baseRoot()->second);
    QElapsedTimer clock;
    clock.start();
    while (tasks.busy() && clock.elapsed() < 5000)
    {
        QTest::qWait(10);
    }
    bool passed = accepted && !tasks.busy() && target->view.hasImage && target->view.path == path.toStdWString();
    media.load(target, path);
    media.release(target);
    target->view.clear();
    clock.restart();
    while (tasks.busy() && clock.elapsed() < 5000)
    {
        QTest::qWait(10);
    }
    passed = !tasks.busy() && !target->view.hasContent() && passed;
    const QString jpeg = QDir(directory).absoluteFilePath(QStringLiteral("2k.jpg"));
    const QString png = QDir(directory).absoluteFilePath(QStringLiteral("4k.png"));
    const QSize sizes[] = {QSize(2560, 1440), QSize(3840, 2160)};
    const QString paths[] = {jpeg, png};
    for (int i = 0; i < 2; ++i)
    {
        QImage pixels(sizes[i], QImage::Format_RGB32);
        if (pixels.isNull())
        {
            return false;
        }
        // 保留可独立检查的红蓝区域，并生成高频纹理，避免用纯色小文件低估解码开销。
        quint32 seed = 42;
        for (int y = 0; y < pixels.height(); ++y)
        {
            QRgb* row = reinterpret_cast<QRgb*>(pixels.scanLine(y));
            for (int x = 0; x < pixels.width(); ++x)
            {
                seed = seed * 1664525u + 1013904223u;
                const int high = 211 + (seed >> 27);
                const int low = (seed >> 15) & 63;
                row[x] = x < pixels.width() / 2 ? qRgb(high, low, 16) : qRgb(16, low, high);
            }
        }
        if (!pixels.save(paths[i]))
        {
            return false;
        }
    }
    SplitViewerCoreNode* second = document.baseRoot()->second;
    clock.restart();
    media.load(target, jpeg);
    media.load(second, path);
    media.load(second, png);
    qint64 largestPumpGap = 0;
    qint64 last = 0;
    while (media.loadingImages() && clock.elapsed() < 10000)
    {
        QTest::qWait(5);
        const qint64 now = clock.elapsed();
        largestPumpGap = qMax(largestPumpGap, now - last);
        last = now;
    }
    const qint64 decodeMs = clock.elapsed();
    passed = !media.loadingImages() && target->view.path == jpeg.toStdWString() &&
        second->view.path == png.toStdWString() && images.value(jpeg).size() == sizes[0] &&
        images.value(png).size() == sizes[1] && passed;
    for (int i = 0; i < 2; ++i)
    {
        const QImage preview = previews.sample(images.value(paths[i]), QSize(640, 360));
        passed = !preview.isNull() && preview.width() >= 640 && preview.width() < sizes[i].width() &&
            qRed(preview.pixel(8, 8)) > 200 && qBlue(preview.pixel(preview.width() - 8, 8)) > 200 && passed;
    }
    document.setBorderVisible(false);
    SplitViewerRenderer renderer(document, images, embedded, QPoint(), false, false, &previews);
    QImage display(1280, 720, QImage::Format_RGB32);
    clock.restart();
    for (int i = 0; i < 20; ++i)
    {
        target->view.autoFit = false;
        target->view.scale = 0.25 + i * 0.015;
        QPainter painter(&display);
        renderer.drawStage(painter, QRectF(0, 0, display.width(), display.height()));
    }
    passed = qRed(display.pixel(240, 360)) > 180 && qBlue(display.pixel(400, 360)) > 180 &&
        qRed(display.pixel(860, 360)) > 180 && qBlue(display.pixel(1060, 360)) > 180 && passed;
    QFile measurements(QDir(directory).absoluteFilePath(QStringLiteral("large-images.txt")));
    if (measurements.open(QIODevice::WriteOnly))
    {
        const QByteArray report = "2K JPEG + 4K PNG open ms=" + QByteArray::number(decodeMs) +
            "\nlongest event pump gap ms=" + QByteArray::number(largestPumpGap) +
            "\n20 two-pane paint frames ms=" + QByteArray::number(clock.elapsed()) + "\n";
        measurements.write(report);
    }
    tasks.stop();
    return passed;
}

bool SplitViewerReviewTests::pendingVideo(const QString& directory)
{
    const QString video = QDir(directory).absoluteFilePath(QStringLiteral("startup-probe.avi"));
    const QString saved = QDir(directory).absoluteFilePath(QStringLiteral("pending.sv"));
    QFile file(video);
    if (!file.open(QIODevice::WriteOnly) || file.write("probe") != 5)
    {
        return false;
    }
    file.close();
    const QByteArray previous = qgetenv("LUMAPLAYER");
    const bool had = qEnvironmentVariableIsSet("LUMAPLAYER");
    qputenv("LUMAPLAYER", QCoreApplication::applicationFilePath().toLocal8Bit());
    bool passed = false;
    {
        SplitViewerTestWindow window;
        window.canvasFileDropped(video);
        window.m_nextFile = saved;
        window.saveProfile();
        SplitViewerCoreDocument restored;
        passed = SplitViewerTestUiHelper::settle(&window) &&
            SplitViewerTestUiHelper::readDocument(saved, restored) &&
            restored.baseRoot()->view.contentKind == SPLITVIEWER_CORE_CONTENT_VIDEO &&
            restored.baseRoot()->view.path == video.toStdWString() && window.m_errors.isEmpty();
        window.close();
        QElapsedTimer clock;
        clock.start();
        while (window.isVisible() && clock.elapsed() < 5000)
        {
            QTest::qWait(10);
        }
        passed = !window.isVisible() && passed;
    }
    if (had)
    {
        qputenv("LUMAPLAYER", previous);
    }
    else
    {
        qunsetenv("LUMAPLAYER");
    }
    return passed;
}

bool SplitViewerReviewTests::renderCache()
{
    QImage image(1024, 768, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y)
    {
        for (int x = 0; x < image.width(); ++x)
        {
            image.setPixel(x, y, qRgb(x % 256, y % 256, (x + y) % 256));
        }
    }
    SplitViewerRenderCache cache(256);
    const QSize size(120, 90);
    const QImage first = cache.scaled(image, size);
    const QImage reference = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    bool passed = first == reference;
    for (int repeat = 0; repeat < 20; ++repeat)
    {
        passed = cache.scaled(image, size).cacheKey() == first.cacheKey() && passed;
    }
    SplitViewerCoreDocument document;
    document.setBorderVisible(false);
    document.baseRoot()->view.path = L"memory-fixture";
    document.baseRoot()->view.hasImage = true;
    QMap<QString, QImage> originals;
    originals.insert(QStringLiteral("memory-fixture"), image);
    QMap<SplitViewerCoreNode*, QWidget*> embedded;
    SplitViewerRenderCache renderedCache(256);
    QImage painted(size, QImage::Format_RGB32);
    SplitViewerRenderer renderer(document, originals, embedded, QPoint(), false, false, &renderedCache);
    {
        QPainter painter(&painted);
        renderer.drawStage(painter, QRectF(QPointF(), QSizeF(size)));
    }
    const QImage rendered = renderedCache.scaled(image, size);
    passed = painted == reference && renderedCache.costKiB() > 0 && passed;
    for (int repeat = 0; repeat < 20; ++repeat)
    {
        QPainter painter(&painted);
        renderer.drawStage(painter, QRectF(QPointF(), QSizeF(size)));
        passed = renderedCache.scaled(image, size).cacheKey() == rendered.cacheKey() && passed;
    }
    const QImage anotherSize = cache.scaled(image, QSize(121, 90));
    image.fill(Qt::green);
    const QImage changed = cache.scaled(image, size);
    const QImage oversized = cache.scaled(image, QSize(600, 600));
    return passed && anotherSize.size() == QSize(121, 90) && changed.cacheKey() != first.cacheKey() &&
        QColor(changed.pixel(0, 0)) == QColor(Qt::green) && cache.costKiB() <= 256 && !oversized.isNull();
}

bool SplitViewerReviewTests::devicePublication(const QString& directory)
{
    const QString path = QDir(directory).absoluteFilePath(QStringLiteral("device-retry.ini"));
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(0))
    {
        return false;
    }
    SplitViewerCoreAccountConfig config;
    config.m_deviceHex.clear();
    config.m_gatewayPid = INT_MAX;
    config.m_handshakeTimeoutMs = 100;
    config.m_prepareTimeoutMs = 100;
    config.m_prepareRetryMs = 10;
    const auto context = std::make_shared<SplitViewerTaskContext>();
    if (!SplitViewerTaskLifecycleManager::instance().prepare(context))
    {
        return false;
    }
    context->m_logicId = CTaskThreadManager::instance().init();
    const std::shared_ptr<SplitViewerAccountTask> task(new SplitViewerAccountTask(config, 2, path));
    {
        const auto executor = CTaskThreadManager::instance().getThreadInterface(context->m_logicId);
        if (!executor || !executor->tryPostTaskResult(task).m_committed)
        {
            lock.unlock();
            SplitViewerTaskLifecycleManager::instance().retire(context);
            return false;
        }
    }
    // 旧版旁路锁不能挡住新版设备初始化。
    QElapsedTimer clock;
    clock.start();
    while (!QFileInfo(path).exists() && clock.elapsed() < 2000)
    {
        QTest::qWait(10);
    }
    std::string device;
    QString error;
    const bool created = QFileInfo(path).isFile() && SplitViewerDeviceHelper::loadOrCreate(path, device, error) &&
        SplitViewerCoreGatewayConfig::isDeviceValid(device);
    task->stopTask();
    SplitViewerTaskLifecycleManager::instance().retire(context);
    clock.restart();
    while (!context->m_retired.load() && clock.elapsed() < 4000)
    {
        QTest::qWait(10);
    }
    if (!context->m_retired.load())
    {
        return false;
    }
    const QString badPath = QDir(directory).absoluteFilePath(QStringLiteral("bad-device.ini"));
    QFile bad(badPath);
    if (!bad.open(QIODevice::WriteOnly) || bad.write("bad identity") != 12)
    {
        return false;
    }
    bad.close();
    const bool refused = !SplitViewerDeviceHelper::loadOrCreate(badPath, device, error);
    return created && refused && bad.open(QIODevice::ReadOnly) && bad.readAll() == QByteArray("bad identity");
}

bool SplitViewerReviewTests::windowGeometry()
{
    QList<QRect> screens;
    screens << QRect(0, 0, 1920, 1040) << QRect(-1280, 0, 1280, 1000);
    const QRect valid(-1200, 30, 800, 600);
    const QRect recovered = SplitViewerLayoutHelper::restoredWindowRect(QRectF(9000, 5000, 800, 600), screens);
    const QRect extreme = SplitViewerLayoutHelper::restoredWindowRect(QRectF(INT_MAX - 10, INT_MAX - 10, 800, 600), screens);
    return SplitViewerLayoutHelper::restoredWindowRect(valid, screens) == valid &&
        screens.first().contains(recovered) && recovered.size() == QSize(800, 600) &&
        screens.first().contains(extreme) && extreme.size() == QSize(800, 600);
}

bool SplitViewerReviewTests::packageReplacement()
{
    QImage image(16, 16, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
    {
        return false;
    }
    const std::vector<uint8_t> thumbnail(png.constData(), png.constData() + png.size());
    const std::vector<uint8_t> first(3, 0x41);
    const std::vector<uint8_t> second(5, 0x42);
    std::vector<uint8_t> package, output;
    if (!SplitViewerCoreBuildConfigPackage(thumbnail, first, package) ||
        !SplitViewerCoreBuildConfigPackage(package, second, package) ||
        !SplitViewerCoreExtractEmbeddedConfig(package, output) || output != second)
    {
        return false;
    }
    const std::vector<uint8_t> saved = package;
    std::vector<uint8_t> invalid(thumbnail.begin(), thumbnail.end() - 1);
    return !SplitViewerCoreBuildConfigPackage(invalid, first, package) && package == saved;
}