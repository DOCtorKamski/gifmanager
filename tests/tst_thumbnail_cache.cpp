#include <QtTest>

#include "thumbnail_cache.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUrl>

namespace {

bool setModifiedTime(const QString &path, const QDateTime &time)
{
    QFile file(path);
    return file.open(QIODevice::ReadWrite)
           && file.setFileTime(time, QFileDevice::FileModificationTime);
}

QImage sampleImage()
{
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::blue);
    return image;
}

} // namespace

class TestThumbnailCache : public QObject
{
    Q_OBJECT

private slots:
    void storeAndLoadRoundTrip();
    void invalidatesOnMetadataOrSizeChange();
    void corruptEntryIsRejectedAndRemoved();
    void prunesOldestEntryOverBudget();
    void loadRefreshesLruOrder();
    void skipsNullImage();
    void clearRemovesCachedFiles();
};

void TestThumbnailCache::storeAndLoadRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    ThumbnailCache cache(dir.path(), 1024 * 1024);
    const QUrl source(QStringLiteral("content://provider/document/a.gif"));
    const QSize size(24, 24);
    const QImage image = sampleImage();

    QVERIFY(cache.store(source, size, 100, 200, image));
    QVERIFY(QFileInfo::exists(
        ThumbnailCache::filePath(dir.path(), source, size, 100, 200)));

    QImage loaded;
    QVERIFY(cache.load(source, size, 100, 200, &loaded));
    QCOMPARE(loaded.size(), image.size());
    QCOMPARE(loaded.pixelColor(2, 2), image.pixelColor(2, 2));
}

void TestThumbnailCache::invalidatesOnMetadataOrSizeChange()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    ThumbnailCache cache(dir.path(), 1024 * 1024);
    const QUrl source(QStringLiteral("content://provider/document/a.gif"));
    const QSize size(24, 24);
    QVERIFY(cache.store(source, size, 100, 200, sampleImage()));

    QImage loaded;
    QVERIFY(cache.load(source, size, 100, 200, &loaded));
    QVERIFY(!cache.load(source, size, 101, 200, &loaded));
    QVERIFY(!cache.load(source, size, 100, 201, &loaded));
    QVERIFY(!cache.load(source, QSize(12, 12), 100, 200, &loaded));
}

void TestThumbnailCache::corruptEntryIsRejectedAndRemoved()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    ThumbnailCache cache(dir.path(), 1024 * 1024);
    const QUrl source(QStringLiteral("content://provider/document/a.gif"));
    const QSize size(24, 24);
    QVERIFY(cache.store(source, size, 100, 200, sampleImage()));

    const QString path =
        ThumbnailCache::filePath(dir.path(), source, size, 100, 200);
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write("not a png"), 9);
    }

    QImage loaded;
    QVERIFY(!cache.load(source, size, 100, 200, &loaded));
    QVERIFY(!QFileInfo::exists(path));
}

void TestThumbnailCache::prunesOldestEntryOverBudget()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QUrl first(QStringLiteral("content://provider/document/first.gif"));
    const QUrl second(QStringLiteral("content://provider/document/second.gif"));
    const QUrl third(QStringLiteral("content://provider/document/third.gif"));
    const QSize size(24, 24);
    const QImage image = sampleImage();

    {
        ThumbnailCache warm(dir.path(), 10 * 1024 * 1024);
        QVERIFY(warm.store(first, size, 10, 100, image));
    }

    const QString first_path =
        ThumbnailCache::filePath(dir.path(), first, size, 10, 100);
    const QString second_path =
        ThumbnailCache::filePath(dir.path(), second, size, 10, 100);
    const QString third_path =
        ThumbnailCache::filePath(dir.path(), third, size, 10, 100);
    const qint64 entry_bytes = QFileInfo(first_path).size();
    QVERIFY(entry_bytes > 0);

    ThumbnailCache cache(dir.path(), entry_bytes * 2);
    QVERIFY(cache.store(second, size, 10, 100, image));

    const QDateTime now = QDateTime::currentDateTime();
    QVERIFY(setModifiedTime(first_path, now.addSecs(-120)));
    QVERIFY(setModifiedTime(second_path, now.addSecs(-60)));

    QVERIFY(cache.store(third, size, 10, 100, image));

    QVERIFY(!QFileInfo::exists(first_path));
    QVERIFY(QFileInfo::exists(second_path));
    QVERIFY(QFileInfo::exists(third_path));
}

void TestThumbnailCache::loadRefreshesLruOrder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QUrl first(QStringLiteral("content://provider/document/first.gif"));
    const QUrl second(QStringLiteral("content://provider/document/second.gif"));
    const QUrl third(QStringLiteral("content://provider/document/third.gif"));
    const QSize size(24, 24);
    const QImage image = sampleImage();

    {
        ThumbnailCache warm(dir.path(), 10 * 1024 * 1024);
        QVERIFY(warm.store(first, size, 10, 100, image));
        QVERIFY(warm.store(second, size, 10, 100, image));
    }

    const QString first_path =
        ThumbnailCache::filePath(dir.path(), first, size, 10, 100);
    const QString second_path =
        ThumbnailCache::filePath(dir.path(), second, size, 10, 100);
    const QString third_path =
        ThumbnailCache::filePath(dir.path(), third, size, 10, 100);
    const qint64 entry_bytes = QFileInfo(first_path).size();
    QVERIFY(entry_bytes > 0);

    const QDateTime now = QDateTime::currentDateTime();
    QVERIFY(setModifiedTime(first_path, now.addSecs(-120)));
    QVERIFY(setModifiedTime(second_path, now.addSecs(-60)));

    ThumbnailCache cache(dir.path(), entry_bytes * 2);
    QImage loaded;
    QVERIFY(cache.load(first, size, 10, 100, &loaded));

    QVERIFY(cache.store(third, size, 10, 100, image));

    QVERIFY(QFileInfo::exists(first_path));
    QVERIFY(!QFileInfo::exists(second_path));
    QVERIFY(QFileInfo::exists(third_path));
}

void TestThumbnailCache::skipsNullImage()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    ThumbnailCache cache(dir.path(), 1024 * 1024);
    const QUrl source(QStringLiteral("content://provider/document/a.gif"));
    const QSize size(24, 24);

    QVERIFY(!cache.store(source, size, 100, 200, QImage()));
    QVERIFY(!QFileInfo::exists(
        ThumbnailCache::filePath(dir.path(), source, size, 100, 200)));
}

void TestThumbnailCache::clearRemovesCachedFiles()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    ThumbnailCache cache(dir.path(), 1024 * 1024);
    const QUrl source(QStringLiteral("content://provider/document/a.gif"));
    const QSize size(24, 24);
    QVERIFY(cache.store(source, size, 100, 200, sampleImage()));

    const QString path =
        ThumbnailCache::filePath(dir.path(), source, size, 100, 200);
    QVERIFY(QFileInfo::exists(path));

    cache.clear();

    QVERIFY(!QFileInfo::exists(path));
}

QTEST_GUILESS_MAIN(TestThumbnailCache)

#include "tst_thumbnail_cache.moc"
