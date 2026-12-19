#include <QtTest>

#include "desktop_gif_storage.h"
#include "gif_thumbnail_service.h"
#include "thumbnail_cache.h"

#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>

#include <atomic>
#include <memory>

namespace {

QByteArray tinyGif()
{
    return QByteArray::fromHex(
        "47494638396101000100800000000000ffffff"
        "21f90401000000002c000000000100010000"
        "02024401003b");
}

bool writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write(contents) == contents.size();
}

// Delays thumbnail reads so duplicate requests and clear() can be observed
// before the first job finishes.
class SlowStorage : public DesktopGifStorage
{
public:
    QImage readThumbnail(const QUrl &url, const QSize &size) override
    {
        QThread::msleep(50);
        return DesktopGifStorage::readThumbnail(url, size);
    }
};

class CountingStorage : public SlowStorage
{
public:
    std::atomic_int calls{0};

    QImage readThumbnail(const QUrl &url, const QSize &size) override
    {
        calls.fetch_add(1);
        return SlowStorage::readThumbnail(url, size);
    }
};

class NullStorage : public DesktopGifStorage
{
public:
    QImage readThumbnail(const QUrl &, const QSize &) override { return {}; }
};

class SizeRecordingStorage : public DesktopGifStorage
{
public:
    QSize last_size;

    QImage readThumbnail(const QUrl &, const QSize &size) override
    {
        last_size = size;
        QImage image(64, 32, QImage::Format_RGB32);
        image.fill(Qt::blue);
        return image;
    }
};

} // namespace

class TestGifThumbnailService : public QObject
{
    Q_OBJECT

private slots:
    void loadsRequestedThumbnail();
    void deduplicatesPendingRequests();
    void clearDropsInFlightResults();
    void releaseDropsPendingResultAndAllowsRetry();
    void urgentUpgradeDoesNotDecodeTwice();
    void reusesCachedThumbnailWithoutStorageRead();
    void clearDropsCachedThumbnails();
    void pixelRatioScalesRequestAndCapsSize();
    void missingThumbnailBecomesPlaceholder();
    void persistentCacheSurvivesClearAndInvalidates();
    void persistentCacheSkipsPlaceholder();
};

void TestGifThumbnailService::loadsRequestedThumbnail()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath(QStringLiteral("a.gif"));
    QVERIFY(writeFile(path, tinyGif()));

    auto storage = std::make_shared<DesktopGifStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(16, 16));

    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);
    const QUrl url = QUrl::fromLocalFile(path);
    service.request(url);

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    const QList<QVariant> args = spy.takeFirst();
    QCOMPARE(args.at(0).toUrl(), url);

    const QImage image = args.at(1).value<QImage>();
    QVERIFY(!image.isNull());
    QVERIFY(image.width() <= 16);
    QVERIFY(image.height() <= 16);
}

void TestGifThumbnailService::deduplicatesPendingRequests()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath(QStringLiteral("a.gif"));
    QVERIFY(writeFile(path, tinyGif()));

    auto storage = std::make_shared<SlowStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(8, 8));

    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);
    const QUrl url = QUrl::fromLocalFile(path);
    service.request(url);
    service.request(url);

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QTest::qWait(100);
    QCOMPARE(spy.count(), 1);
}

void TestGifThumbnailService::clearDropsInFlightResults()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath(QStringLiteral("a.gif"));
    QVERIFY(writeFile(path, tinyGif()));

    auto storage = std::make_shared<SlowStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(8, 8));

    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);
    service.request(QUrl::fromLocalFile(path));
    service.clear();

    QTest::qWait(200);
    QCOMPARE(spy.count(), 0);
}

void TestGifThumbnailService::releaseDropsPendingResultAndAllowsRetry()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath(QStringLiteral("a.gif"));
    QVERIFY(writeFile(path, tinyGif()));

    auto storage = std::make_shared<SlowStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(8, 8));

    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);
    const QUrl url = QUrl::fromLocalFile(path);
    service.request(url);
    service.release(url);

    QTest::qWait(120);
    QCOMPARE(spy.count(), 0);

    // Releasing only cancels the in-flight request; a later request loads.
    service.request(url, true);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
}

void TestGifThumbnailService::urgentUpgradeDoesNotDecodeTwice()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath(QStringLiteral("a.gif"));
    QVERIFY(writeFile(path, tinyGif()));

    auto storage = std::make_shared<CountingStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(8, 8));
    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);

    const QUrl url = QUrl::fromLocalFile(path);
    service.request(url, false);
    service.request(url, true);

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QTest::qWait(120);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(storage->calls.load(), 1);
}

void TestGifThumbnailService::reusesCachedThumbnailWithoutStorageRead()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath(QStringLiteral("a.gif"));
    QVERIFY(writeFile(path, tinyGif()));

    auto storage = std::make_shared<CountingStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(8, 8));
    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);

    const QUrl url = QUrl::fromLocalFile(path);
    service.request(url);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QCOMPARE(storage->calls.load(), 1);

    // The delegate was destroyed (release) and scrolled back: the decoded
    // image comes from the in-memory LRU instead of reading the file again.
    service.release(url);
    spy.clear();
    service.request(url);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QCOMPARE(storage->calls.load(), 1);
}

void TestGifThumbnailService::clearDropsCachedThumbnails()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath(QStringLiteral("a.gif"));
    QVERIFY(writeFile(path, tinyGif()));

    auto storage = std::make_shared<CountingStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(8, 8));
    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);

    const QUrl url = QUrl::fromLocalFile(path);
    service.request(url);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);

    service.clear();
    spy.clear();
    service.request(url);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QCOMPARE(storage->calls.load(), 2);
}

void TestGifThumbnailService::pixelRatioScalesRequestAndCapsSize()
{
    auto storage = std::make_shared<SizeRecordingStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(100, 50));
    service.setPixelRatio(2.0);
    QCOMPARE(service.pixelRatio(), 2.0);

    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);
    const QUrl url(QStringLiteral("file:///thumbnails/a.gif"));

    service.request(url);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QCOMPARE(storage->last_size, QSize(200, 100));

    // A very high ratio still caps the long side at 512 px while preserving
    // the aspect ratio.
    spy.clear();
    service.setPixelRatio(10.0);
    service.request(url);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QCOMPARE(storage->last_size, QSize(512, 256));
}

void TestGifThumbnailService::missingThumbnailBecomesPlaceholder()
{
    auto storage = std::make_shared<NullStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(12, 9));

    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);
    service.request(QUrl(QStringLiteral("file:///does-not-exist.gif")));

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    const QImage image = spy.takeFirst().at(1).value<QImage>();
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(12, 9));
}

void TestGifThumbnailService::persistentCacheSurvivesClearAndInvalidates()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath(QStringLiteral("a.gif"));
    QVERIFY(writeFile(path, tinyGif()));

    QTemporaryDir cache_dir;
    QVERIFY(cache_dir.isValid());
    auto storage = std::make_shared<CountingStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(8, 8));
    service.setPersistentCache(
        std::make_shared<ThumbnailCache>(cache_dir.path(), 1024 * 1024));

    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);
    const QUrl url = QUrl::fromLocalFile(path);

    service.request(url, true, 1000, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QCOMPARE(storage->calls.load(), 1);
    QVERIFY(QFileInfo::exists(ThumbnailCache::filePath(
        cache_dir.path(), url, QSize(8, 8), 1000, 2000)));

    // clear() drops the in-memory cache for a folder switch, but the disk entry
    // should still satisfy the next request without touching storage.
    service.clear();
    spy.clear();
    service.request(url, true, 1000, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QCOMPARE(storage->calls.load(), 1);

    // A changed document revision must miss the cache and decode again.
    service.clear();
    spy.clear();
    service.request(url, true, 1001, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QCOMPARE(storage->calls.load(), 2);
}

void TestGifThumbnailService::persistentCacheSkipsPlaceholder()
{
    QTemporaryDir cache_dir;
    QVERIFY(cache_dir.isValid());

    auto storage = std::make_shared<NullStorage>();
    GifThumbnailService service(storage);
    service.setThumbnailSize(QSize(12, 9));
    service.setPersistentCache(
        std::make_shared<ThumbnailCache>(cache_dir.path(), 1024 * 1024));

    QSignalSpy spy(&service, &GifThumbnailService::thumbnailReady);
    const QUrl url(QStringLiteral("file:///does-not-exist.gif"));
    service.request(url, true, 123, 456);

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
    QVERIFY(!QFileInfo::exists(ThumbnailCache::filePath(
        cache_dir.path(), url, QSize(12, 9), 123, 456)));
}

QTEST_GUILESS_MAIN(TestGifThumbnailService)

#include "tst_gif_thumbnail_service.moc"
