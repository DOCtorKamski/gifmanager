#include <QtTest>

#include "desktop_gif_storage.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUrl>

namespace {

bool writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write(contents) == contents.size();
}

QUrl localUrl(const QString &path)
{
    return QUrl::fromLocalFile(path);
}

} // namespace

class TestDesktopGifStorage : public QObject
{
    Q_OBJECT

private slots:
    void validateMissingFileReturnsError();
    void removeFileDeletesExistingFile();
    void planRenamePreservesExtension();
    void planRenameSameNameIsNoOp();
    void planRenameDottedNameIsNoOp();
    void planRenameRejectsEmptyName();
    void planRenameRejectsInvalidCharacters();
    void planRenameRejectsExistingTarget();
    void renameFileMovesFile();
    void listGifsIncludesFileMetadata();
    void playbackUrlReturnsSameUrl();
};

void TestDesktopGifStorage::validateMissingFileReturnsError()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    DesktopGifStorage storage;
    const QString error = storage.validateFile(
        localUrl(folder.filePath(QStringLiteral("missing.gif"))));
    QVERIFY(!error.isEmpty());
}

void TestDesktopGifStorage::removeFileDeletesExistingFile()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    const QString path = folder.filePath(QStringLiteral("photo.gif"));
    QVERIFY(writeFile(path, "data"));

    DesktopGifStorage storage;
    QVERIFY(storage.validateFile(localUrl(path)).isEmpty());
    QVERIFY(storage.removeFile(localUrl(path)).isEmpty());
    QVERIFY(!QFile::exists(path));
}

void TestDesktopGifStorage::planRenamePreservesExtension()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    const QString path = folder.filePath(QStringLiteral("photo.gif"));
    QVERIFY(writeFile(path, "data"));

    DesktopGifStorage storage;
    const GifStorage::RenamePlan plan =
        storage.planRename(localUrl(path), QStringLiteral("renamed"));

    QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
    QVERIFY(plan.changed);
    QCOMPARE(plan.new_display_name, QStringLiteral("renamed.gif"));
}

void TestDesktopGifStorage::planRenameSameNameIsNoOp()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    const QString path = folder.filePath(QStringLiteral("photo.gif"));
    QVERIFY(writeFile(path, "data"));

    DesktopGifStorage storage;
    const GifStorage::RenamePlan plan =
        storage.planRename(localUrl(path), QStringLiteral("photo"));

    QVERIFY(plan.error.isEmpty());
    QVERIFY(!plan.changed);
    QVERIFY(plan.new_display_name.isEmpty());
}

void TestDesktopGifStorage::planRenameDottedNameIsNoOp()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    // The rename dialog prefills the complete base name, so confirming it
    // unchanged must not try to rename the file to a different name.
    const QString path = folder.filePath(QStringLiteral("cat.funny.gif"));
    QVERIFY(writeFile(path, "data"));

    DesktopGifStorage storage;
    const GifStorage::RenamePlan plan =
        storage.planRename(localUrl(path), QStringLiteral("cat.funny"));

    QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
    QVERIFY(!plan.changed);
    QVERIFY(plan.new_display_name.isEmpty());
}

void TestDesktopGifStorage::planRenameRejectsEmptyName()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    const QString path = folder.filePath(QStringLiteral("photo.gif"));
    QVERIFY(writeFile(path, "data"));

    DesktopGifStorage storage;
    const GifStorage::RenamePlan plan =
        storage.planRename(localUrl(path), QStringLiteral("   "));

    QVERIFY(!plan.error.isEmpty());
    QVERIFY(!plan.changed);
}

void TestDesktopGifStorage::planRenameRejectsInvalidCharacters()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    const QString path = folder.filePath(QStringLiteral("photo.gif"));
    QVERIFY(writeFile(path, "data"));

    DesktopGifStorage storage;
    const GifStorage::RenamePlan plan =
        storage.planRename(localUrl(path), QStringLiteral("bad/name"));

    QVERIFY(!plan.error.isEmpty());
    QVERIFY(!plan.changed);
}

void TestDesktopGifStorage::planRenameRejectsExistingTarget()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    const QString path = folder.filePath(QStringLiteral("photo.gif"));
    const QString existing = folder.filePath(QStringLiteral("existing.gif"));
    QVERIFY(writeFile(path, "data"));
    QVERIFY(writeFile(existing, "data"));

    DesktopGifStorage storage;
    const GifStorage::RenamePlan plan =
        storage.planRename(localUrl(path), QStringLiteral("existing"));

    QVERIFY(!plan.error.isEmpty());
    QVERIFY(!plan.changed);
}

void TestDesktopGifStorage::renameFileMovesFile()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    const QString path = folder.filePath(QStringLiteral("photo.gif"));
    const QString new_path = folder.filePath(QStringLiteral("renamed.gif"));
    QVERIFY(writeFile(path, "data"));

    DesktopGifStorage storage;
    QVERIFY(storage.renameFile(localUrl(path),
                               QStringLiteral("renamed.gif")).isEmpty());
    QVERIFY(!QFile::exists(path));
    QVERIFY(QFile::exists(new_path));
}

void TestDesktopGifStorage::playbackUrlReturnsSameUrl()
{
    DesktopGifStorage storage;
    const QUrl url = localUrl(QStringLiteral("/tmp/photo.gif"));
    QCOMPARE(storage.playbackUrl(url), url);
    QCOMPARE(storage.playbackUrl(QUrl(QStringLiteral("http://x/y.gif"))),
             QUrl(QStringLiteral("http://x/y.gif")));
}

void TestDesktopGifStorage::listGifsIncludesFileMetadata()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath(QStringLiteral("photo.gif"));
    QVERIFY(writeFile(path, QByteArrayLiteral("data")));
    const QFileInfo info(path);

    DesktopGifStorage storage;
    const GifStorage::Listing listing =
        storage.listGifs(QUrl::fromLocalFile(folder.path()));
    QVERIFY(listing.error.isEmpty());
    QCOMPARE(listing.items.size(), 1);
    const GifItem &item = listing.items.at(0);
    QCOMPARE(item.fileName, QStringLiteral("photo.gif"));
    QCOMPARE(item.fileSize, qint64(info.size()));
    QCOMPARE(item.lastModifiedMs,
             info.lastModified().toMSecsSinceEpoch());
}

QTEST_GUILESS_MAIN(TestDesktopGifStorage)

#include "tst_desktop_gif_storage.moc"
