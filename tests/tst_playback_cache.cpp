#include <QtTest>

#include "playback_cache.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUrl>

namespace {
bool setModifiedTime(const QString &path, const QDateTime &time)
{
    QFile file(path);
    return file.open(QIODevice::ReadWrite)
           && file.setFileTime(time, QFileDevice::FileModificationTime);
}
}

class TestPlaybackCache : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    void filePathIsStableAndUnique();
    void emptyCacheReturnsNoUrl();
    void storeWritesFileAndReturnsUrl();
    void storeKeepsExistingCopy();
    void storeRejectsEmptyData();
    void commitStoresStreamedCopy();
    void commitRejectsMissingFile();
    void prunesOldestFileOverBudget();
    void cachedAccessRefreshesLruOrder();
    void pruningIgnoresTemporaryFiles();
    void clearRemovesCachedFiles();
};

void TestPlaybackCache::initTestCase()
{
    // Keep the cache inside a throwaway directory instead of the real user
    // cache location.
    QStandardPaths::setTestModeEnabled(true);
}

void TestPlaybackCache::init()
{
    PlaybackCache cache;
    cache.clear();
}

void TestPlaybackCache::filePathIsStableAndUnique()
{
    const QUrl first(QStringLiteral("content://provider/tree/a/document/a%3Aone.gif"));
    const QUrl second(QStringLiteral("content://provider/tree/a/document/a%3Atwo.gif"));

    QCOMPARE(PlaybackCache::filePath(first), PlaybackCache::filePath(first));
    QVERIFY(PlaybackCache::filePath(first) != PlaybackCache::filePath(second));

    const QFileInfo path(PlaybackCache::filePath(first));
    QCOMPARE(path.absolutePath(), PlaybackCache::directory());
    QCOMPARE(path.suffix(), QStringLiteral("gif"));
}

void TestPlaybackCache::emptyCacheReturnsNoUrl()
{
    PlaybackCache cache;
    QVERIFY(cache.cachedUrl(QUrl(QStringLiteral("content://provider/document/missing.gif")))
                .isEmpty());
}

void TestPlaybackCache::storeWritesFileAndReturnsUrl()
{
    PlaybackCache cache;
    const QUrl source(QStringLiteral("content://provider/tree/a/document/a%3Aone.gif"));
    const QByteArray data = QByteArray::fromHex("474946383961");

    const QUrl stored = cache.store(source, data);
    QVERIFY(!stored.isEmpty());
    QVERIFY(stored.isLocalFile());
    QCOMPARE(stored, QUrl::fromLocalFile(PlaybackCache::filePath(source)));
    QCOMPARE(cache.cachedUrl(source), stored);

    QFile file(stored.toLocalFile());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), data);
}

void TestPlaybackCache::storeKeepsExistingCopy()
{
    PlaybackCache cache;
    const QUrl source(QStringLiteral("content://provider/tree/a/document/a%3Aone.gif"));

    const QUrl first = cache.store(source, QByteArrayLiteral("first"));
    QVERIFY(!first.isEmpty());
    const QUrl second = cache.store(source, QByteArrayLiteral("second"));

    QCOMPARE(second, first);

    QFile file(second.toLocalFile());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArrayLiteral("first"));
}

void TestPlaybackCache::storeRejectsEmptyData()
{
    PlaybackCache cache;
    const QUrl source(QStringLiteral("content://provider/tree/a/document/a%3Aone.gif"));

    QVERIFY(cache.store(source, QByteArray()).isEmpty());
    QVERIFY(cache.cachedUrl(source).isEmpty());
}

void TestPlaybackCache::commitStoresStreamedCopy()
{
    PlaybackCache cache;
    const QUrl source(QStringLiteral("content://provider/tree/a/document/a%3Aone.gif"));
    const QString temp = cache.tempPath(source);
    QVERIFY(!temp.isEmpty());
    QVERIFY(temp != PlaybackCache::filePath(source));

    const QByteArray data = QByteArray::fromHex("474946383961");
    {
        QFile file(temp);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), data.size());
    }

    const QUrl stored = cache.commit(source, temp);
    QVERIFY(!stored.isEmpty());
    QCOMPARE(stored, cache.cachedUrl(source));
    QVERIFY(!QFileInfo::exists(temp));

    QFile file(stored.toLocalFile());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), data);
}

void TestPlaybackCache::commitRejectsMissingFile()
{
    PlaybackCache cache;
    const QUrl source(QStringLiteral("content://provider/tree/a/document/missing.gif"));
    const QString temp = cache.tempPath(source);
    QVERIFY(!temp.isEmpty());

    QVERIFY(cache.commit(source, temp).isEmpty());
    QVERIFY(cache.cachedUrl(source).isEmpty());
}

void TestPlaybackCache::prunesOldestFileOverBudget()
{
    PlaybackCache cache(12);
    const QUrl first(QStringLiteral("content://provider/document/first.gif"));
    const QUrl second(QStringLiteral("content://provider/document/second.gif"));
    const QUrl third(QStringLiteral("content://provider/document/third.gif"));

    QVERIFY(!cache.store(first, QByteArrayLiteral("12345")).isEmpty());
    QVERIFY(!cache.store(second, QByteArrayLiteral("67890")).isEmpty());

    const QDateTime now = QDateTime::currentDateTime();
    QVERIFY(setModifiedTime(PlaybackCache::filePath(first), now.addSecs(-120)));
    QVERIFY(setModifiedTime(PlaybackCache::filePath(second), now.addSecs(-60)));

    QVERIFY(!cache.store(third, QByteArrayLiteral("abcde")).isEmpty());

    QVERIFY(!QFileInfo::exists(PlaybackCache::filePath(first)));
    QVERIFY(QFileInfo::exists(PlaybackCache::filePath(second)));
    QVERIFY(QFileInfo::exists(PlaybackCache::filePath(third)));
}

void TestPlaybackCache::cachedAccessRefreshesLruOrder()
{
    PlaybackCache cache(12);
    const QUrl first(QStringLiteral("content://provider/document/first.gif"));
    const QUrl second(QStringLiteral("content://provider/document/second.gif"));
    const QUrl third(QStringLiteral("content://provider/document/third.gif"));

    QVERIFY(!cache.store(first, QByteArrayLiteral("12345")).isEmpty());
    QVERIFY(!cache.store(second, QByteArrayLiteral("67890")).isEmpty());

    const QDateTime now = QDateTime::currentDateTime();
    QVERIFY(setModifiedTime(PlaybackCache::filePath(first), now.addSecs(-120)));
    QVERIFY(setModifiedTime(PlaybackCache::filePath(second), now.addSecs(-60)));

    QVERIFY(!cache.cachedUrl(first).isEmpty());

    QVERIFY(!cache.store(third, QByteArrayLiteral("abcde")).isEmpty());

    QVERIFY(QFileInfo::exists(PlaybackCache::filePath(first)));
    QVERIFY(!QFileInfo::exists(PlaybackCache::filePath(second)));
    QVERIFY(QFileInfo::exists(PlaybackCache::filePath(third)));
}

void TestPlaybackCache::pruningIgnoresTemporaryFiles()
{
    PlaybackCache cache(12);
    const QUrl first(QStringLiteral("content://provider/document/first.gif"));
    const QUrl second(QStringLiteral("content://provider/document/second.gif"));
    const QUrl third(QStringLiteral("content://provider/document/third.gif"));
    const QUrl pending(QStringLiteral("content://provider/document/pending.gif"));

    QVERIFY(!cache.store(first, QByteArrayLiteral("12345")).isEmpty());
    QVERIFY(!cache.store(second, QByteArrayLiteral("67890")).isEmpty());

    const QString temp = cache.tempPath(pending);
    QVERIFY(!temp.isEmpty());
    {
        QFile file(temp);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(QByteArray(100, 'x')), 100);
    }

    const QDateTime now = QDateTime::currentDateTime();
    QVERIFY(setModifiedTime(PlaybackCache::filePath(first), now.addSecs(-120)));
    QVERIFY(setModifiedTime(PlaybackCache::filePath(second), now.addSecs(-60)));

    QVERIFY(!cache.store(third, QByteArrayLiteral("abcde")).isEmpty());

    QVERIFY(!QFileInfo::exists(PlaybackCache::filePath(first)));
    QVERIFY(QFileInfo::exists(PlaybackCache::filePath(second)));
    QVERIFY(QFileInfo::exists(PlaybackCache::filePath(third)));
    QVERIFY(QFileInfo::exists(temp));
}

void TestPlaybackCache::clearRemovesCachedFiles()
{
    PlaybackCache cache;
    const QUrl source(QStringLiteral("content://provider/tree/a/document/a%3Aone.gif"));
    const QUrl stored = cache.store(source, QByteArrayLiteral("data"));
    QVERIFY(!stored.isEmpty());

    cache.clear();

    QVERIFY(cache.cachedUrl(source).isEmpty());
    QVERIFY(!QFileInfo::exists(stored.toLocalFile()));
}

QTEST_GUILESS_MAIN(TestPlaybackCache)

#include "tst_playback_cache.moc"
