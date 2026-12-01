#include <QtTest>

#include "desktop_gif_storage.h"
#include "gif_item.h"
#include "gif_loader_task.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>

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

QStringList writeGifs(QTemporaryDir &folder, int count)
{
    QStringList paths;
    for (int i = 0; i < count; ++i) {
        const QString path = folder.filePath(
            QStringLiteral("gif_%1.gif").arg(i, 3, 10, QLatin1Char('0')));
        if (!writeFile(path, tinyGif()))
            return {};
        paths.append(path);
    }
    return paths;
}

std::shared_ptr<GifStorage> desktopStorage()
{
    return std::make_shared<DesktopGifStorage>();
}

// DesktopGifStorage with a forced listing failure so the task's error
// forwarding can be tested without an unreadable directory.
class FailingStorage : public DesktopGifStorage
{
public:
    Listing listGifs(const QUrl &, const StopPredicate &) override
    {
        Listing listing;
        listing.error = QStringLiteral("Folder cannot be read.");
        return listing;
    }
};

QList<GifItem> itemsFor(const QStringList &paths)
{
    QList<GifItem> items;
    for (const QString &path : paths)
        items.append({QUrl::fromLocalFile(path), QFileInfo(path).fileName()});
    return items;
}

} // namespace

class TestGifLoaderTask : public QObject
{
    Q_OBJECT

private slots:
    void loadsFolderAndEmitsOrderedSignals();
    void discoveryFailureIsForwarded();
    void explicitFileListSkipsScan();
    void cancelDoesNotEmitFinished();
    void cancelIsIdempotent();
    void startAfterCancelDoesNothing();
    void destructorStopsRunningTask();
};

void TestGifLoaderTask::loadsFolderAndEmitsOrderedSignals()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(!writeGifs(folder, 3).isEmpty());

    GifLoaderTask task(GifLoadRequest::fromContainer(
        QUrl::fromLocalFile(folder.path()), QSize(8, 8), desktopStorage()));

    QStringList order;
    QSignalSpy discovered(&task, &GifLoaderTask::filesDiscovered);
    QSignalSpy loaded(&task, &GifLoaderTask::gifLoaded);
    QSignalSpy progress(&task, &GifLoaderTask::progress);
    QSignalSpy finished(&task, &GifLoaderTask::finished);

    connect(&task, &GifLoaderTask::filesDiscovered, this,
            [&order] { order << QStringLiteral("discovered"); });
    connect(&task, &GifLoaderTask::gifLoaded, this,
            [&order] { order << QStringLiteral("loaded"); });
    connect(&task, &GifLoaderTask::progress, this,
            [&order] { order << QStringLiteral("progress"); });
    connect(&task, &GifLoaderTask::finished, this,
            [&order] { order << QStringLiteral("finished"); });

    task.start();
    QVERIFY(finished.wait(5000));

    QCOMPARE(discovered.count(), 1);
    QCOMPARE(discovered.first().at(0).value<QList<GifItem>>().size(), 3);
    QCOMPARE(loaded.count(), 3);
    QCOMPARE(progress.count(), 3);
    QCOMPARE(progress.last().at(0).toInt(), 3);
    QCOMPARE(progress.last().at(1).toInt(), 3);
    QVERIFY(!task.isRunning());

    QCOMPARE(order.first(), QStringLiteral("discovered"));
    QCOMPARE(order.last(), QStringLiteral("finished"));
    QCOMPARE(order.count(QStringLiteral("loaded")), 3);
    QCOMPARE(order.count(QStringLiteral("progress")), 3);
}

void TestGifLoaderTask::discoveryFailureIsForwarded()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    GifLoaderTask task(GifLoadRequest::fromContainer(
        QUrl::fromLocalFile(folder.path()), QSize(8, 8),
        std::make_shared<FailingStorage>()));

    QSignalSpy failed(&task, &GifLoaderTask::discoveryFailed);
    QSignalSpy discovered(&task, &GifLoaderTask::filesDiscovered);
    QSignalSpy loaded(&task, &GifLoaderTask::gifLoaded);
    QSignalSpy finished(&task, &GifLoaderTask::finished);

    task.start();
    QVERIFY(finished.wait(5000));

    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.first().at(0).toString(),
             QStringLiteral("Folder cannot be read."));
    QCOMPARE(discovered.count(), 0);
    QCOMPARE(loaded.count(), 0);
    QVERIFY(!task.isRunning());
}

void TestGifLoaderTask::explicitFileListSkipsScan()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QStringList files = writeGifs(folder, 2);
    QVERIFY(files.size() == 2);

    GifLoaderTask task(GifLoadRequest::fromFiles(itemsFor(files), QSize(8, 8),
                                                 desktopStorage()));

    QSignalSpy discovered(&task, &GifLoaderTask::filesDiscovered);
    QSignalSpy loaded(&task, &GifLoaderTask::gifLoaded);
    QSignalSpy finished(&task, &GifLoaderTask::finished);

    task.start();
    QVERIFY(finished.wait(5000));

    QCOMPARE(discovered.count(), 0);
    QCOMPARE(loaded.count(), 2);

    // Thumbnails are produced in parallel, so the two gifLoaded signals may
    // arrive in either order. The test only needs both files to be loaded.
    QSet<QUrl> loaded_urls;
    for (const QList<QVariant> &args : loaded)
        loaded_urls.insert(args.at(0).toUrl());
    QCOMPARE(loaded_urls.size(), 2);
    QVERIFY(loaded_urls.contains(QUrl::fromLocalFile(files.at(0))));
    QVERIFY(loaded_urls.contains(QUrl::fromLocalFile(files.at(1))));
}

void TestGifLoaderTask::cancelDoesNotEmitFinished()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(!writeGifs(folder, 50).isEmpty());

    GifLoaderTask task(GifLoadRequest::fromContainer(
        QUrl::fromLocalFile(folder.path()), QSize(8, 8), desktopStorage()));

    QSignalSpy finished(&task, &GifLoaderTask::finished);
    QSignalSpy loaded(&task, &GifLoaderTask::gifLoaded);

    task.start();
    task.cancel();

    QVERIFY(!task.isRunning());

    QTest::qWait(50);

    QCOMPARE(finished.count(), 0);
    QCOMPARE(loaded.count(), 0);
}

void TestGifLoaderTask::cancelIsIdempotent()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(!writeGifs(folder, 50).isEmpty());

    GifLoaderTask task(GifLoadRequest::fromContainer(
        QUrl::fromLocalFile(folder.path()), QSize(8, 8), desktopStorage()));

    QSignalSpy finished(&task, &GifLoaderTask::finished);
    QSignalSpy loaded(&task, &GifLoaderTask::gifLoaded);

    task.start();
    task.cancel();
    task.cancel();

    QVERIFY(!task.isRunning());

    QTest::qWait(50);

    QCOMPARE(finished.count(), 0);
    QCOMPARE(loaded.count(), 0);
}

void TestGifLoaderTask::startAfterCancelDoesNothing()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(!writeGifs(folder, 5).isEmpty());

    GifLoaderTask task(GifLoadRequest::fromContainer(
        QUrl::fromLocalFile(folder.path()), QSize(8, 8), desktopStorage()));

    QSignalSpy finished(&task, &GifLoaderTask::finished);
    QSignalSpy loaded(&task, &GifLoaderTask::gifLoaded);

    task.cancel();
    task.start();

    QTest::qWait(50);

    QVERIFY(!task.isRunning());
    QCOMPARE(finished.count(), 0);
    QCOMPARE(loaded.count(), 0);
}

void TestGifLoaderTask::destructorStopsRunningTask()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(!writeGifs(folder, 20).isEmpty());

    {
        GifLoaderTask task(GifLoadRequest::fromContainer(
            QUrl::fromLocalFile(folder.path()), QSize(8, 8), desktopStorage()));
        QSignalSpy loaded(&task, &GifLoaderTask::gifLoaded);
        task.start();
        QVERIFY(loaded.wait(5000));
    }

    QVERIFY(true);
}

QTEST_GUILESS_MAIN(TestGifLoaderTask)

#include "tst_gif_loader_task.moc"
