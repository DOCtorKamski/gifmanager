#include "android_gif_storage.h"
#include "jni_util.h"

#include <QDebug>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJniEnvironment>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace {

QString displayNameFor(const QUrl &url)
{
    return jni::string(
        jni::callStaticString(jni::SAF_STORAGE_CLASS, "displayName", url));
}

bool documentExists(const QUrl &url)
{
    return !displayNameFor(url).isEmpty();
}

bool childExists(const QUrl &url, const QString &display_name)
{
    return jni::callStaticBool(jni::SAF_STORAGE_CLASS, "childExists", url,
                               display_name);
}

bool listContent(const QUrl &container, QStringList *values)
{
    const QJniObject context = jni::androidContext();
    const QJniObject uri = QJniObject::fromString(container.toString());
    const QJniObject result = QJniObject::callStaticObjectMethod(
        jni::SAF_STORAGE_CLASS, "listGifs",
        "(Landroid/content/Context;Ljava/lang/String;)[Ljava/lang/String;",
        context.object(), uri.object());

    if (!result.isValid()) {
        // The Java helper returns null on failure and an empty array for an
        // empty folder; the caller turns this into a user-visible error.
        qWarning() << "SafStorage.listGifs failed for" << container.toString();
        return false;
    }

    QJniEnvironment env;
    auto array = static_cast<jobjectArray>(result.object());
    const jsize count = env->GetArrayLength(array);
    values->clear();
    values->reserve(count);

    for (jsize i = 0; i < count; ++i) {
        // fromLocalRef() adopts the local ref, so the element does not need a
        // manual DeleteLocalRef() and QJniObject::toString() handles Unicode
        // file names correctly.
        auto element = env->GetObjectArrayElement(array, i);
        if (!element) {
            values->append(QString());
            continue;
        }
        values->append(QJniObject::fromLocalRef(element).toString());
    }

    return true;
}

QByteArray byteArrayFrom(const QJniObject &value)
{
    if (!value.isValid())
        return {};

    QJniEnvironment env;
    auto array = static_cast<jbyteArray>(value.object());
    if (!array)
        return {};

    const jsize length = env->GetArrayLength(array);
    if (length <= 0)
        return {};

    QByteArray data;
    data.resize(length);
    env->GetByteArrayRegion(array, 0, length,
                            reinterpret_cast<jbyte *>(data.data()));
    return data;
}

QByteArray readContent(const QUrl &url)
{
    const QJniObject context = jni::androidContext();
    const QJniObject uri = QJniObject::fromString(url.toString());
    const QJniObject result = QJniObject::callStaticObjectMethod(
        jni::SAF_STORAGE_CLASS, "readFile",
        "(Landroid/content/Context;Ljava/lang/String;)[B",
        context.object(), uri.object());

    return byteArrayFrom(result);
}

QImage readThumbnailPixels(const QUrl &url, int max_dimension)
{
    const QJniObject context = jni::androidContext();
    const QJniObject uri = QJniObject::fromString(url.toString());
    const QJniObject result = QJniObject::callStaticObjectMethod(
        jni::SAF_STORAGE_CLASS, "readThumbnail",
        "(Landroid/content/Context;Ljava/lang/String;I)[I",
        context.object(), uri.object(), static_cast<jint>(max_dimension));
    if (!result.isValid())
        return {};

    QJniEnvironment env;
    auto array = static_cast<jintArray>(result.object());
    if (!array)
        return {};

    const jsize length = env->GetArrayLength(array);
    if (length < 2)
        return {};

    jint header[2] = {0, 0};
    env->GetIntArrayRegion(array, 0, 2, header);
    const int width = header[0];
    const int height = header[1];
    if (width <= 0 || height <= 0
        || qint64(length) < qint64(2) + qint64(width) * qint64(height)) {
        return {};
    }

    // Android's ARGB_8888 int layout (0xAARRGGBB in native byte order) matches
    // QImage::Format_ARGB32 on every Android ABI.
    QImage image(width, height, QImage::Format_ARGB32);
    if (image.isNull())
        return {};

    env->GetIntArrayRegion(array, 2, width * height,
                           reinterpret_cast<jint *>(image.bits()));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return {};
    }
    return image;
}

bool copyDocumentToFile(const QUrl &url, const QString &path)
{
    const QJniObject context = jni::androidContext();
    const QJniObject uri = QJniObject::fromString(url.toString());
    const QJniObject destination = QJniObject::fromString(path);
    return QJniObject::callStaticMethod<jboolean>(
        jni::SAF_STORAGE_CLASS, "copyDocumentToFile",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Z",
        context.object(), uri.object(), destination.object());
}

QImage readThumbnailFallback(const QUrl &url, const QSize &size)
{
    const QByteArray data = readContent(url);
    if (data.isEmpty())
        return {};

    QBuffer buffer;
    buffer.setData(data);
    if (!buffer.open(QIODevice::ReadOnly))
        return {};

    QImageReader reader(&buffer);
    reader.setScaledSize(size);
    const QImage image = reader.read();
    if (image.isNull())
        return {};

    return image.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

} // namespace

AndroidGifStorage::AndroidGifStorage()
{
    // Remove the previous session's copies off the GUI thread.
    playback_cache.clearAsync();
}

bool AndroidGifStorage::exists(const QUrl &container) const
{
    if (container.isLocalFile())
        return desktop.exists(container);
    if (container.scheme() != QLatin1String("content"))
        return false;

    // The native folder dialog grants persistable access; taking it again is
    // harmless and also covers URIs restored from settings after a restart.
    jni::callStaticBool(jni::SAF_STORAGE_CLASS, "takePersistablePermission",
                        container);

    // Listing reports unreadable/revoked folders asynchronously, so this only
    // validates the URI shape instead of enumerating the provider twice.
    return jni::callStaticBool(jni::SAF_STORAGE_CLASS, "isContainer", container);
}

GifStorage::Listing AndroidGifStorage::listGifs(const QUrl &container,
                                                const StopPredicate &shouldStop)
{
    if (container.isLocalFile())
        return desktop.listGifs(container, shouldStop);

    Listing listing;
    if (container.scheme() != QLatin1String("content")) {
        listing.error = tr("Unsupported location.");
        return listing;
    }

    QStringList values;
    if (!listContent(container, &values)) {
        listing.error = tr("Folder cannot be read: %1").arg(container.toString());
        return listing;
    }

    listing.items.reserve(values.size() / 4);

    for (qsizetype i = 0; i + 3 < values.size(); i += 4) {
        if (shouldStop && shouldStop())
            break;

        GifItem item;
        item.url = QUrl(values.at(i));
        if (item.url.isEmpty())
            continue;
        item.fileName = values.at(i + 1);
        item.lastModifiedMs = values.at(i + 2).toLongLong();
        item.fileSize = values.at(i + 3).toLongLong();
        listing.items.append(item);
    }

    std::sort(listing.items.begin(), listing.items.end(),
              [](const GifItem &lhs, const GifItem &rhs) {
                  return lhs.fileName < rhs.fileName;
              });

    return listing;
}

QImage AndroidGifStorage::readThumbnail(const QUrl &url, const QSize &size)
{
    if (url.isLocalFile())
        return desktop.readThumbnail(url, size);
    if (url.scheme() != QLatin1String("content"))
        return {};

    // The Java bridge decodes the first frame at a reduced sample size and
    // returns raw ARGB pixels, so loading never transfers or decodes the whole
    // GIF and needs no PNG round-trip.
    const int max_dimension = std::max(size.width(), size.height());
    const QImage image = readThumbnailPixels(url, max_dimension);
    if (!image.isNull())
        return image.scaled(size, Qt::KeepAspectRatio,
                            Qt::SmoothTransformation);

    // Android's decoder can reject some GIFs that Qt handles; keep a fallback
    // for those, even though it has to read the whole document.
    return readThumbnailFallback(url, size);
}

QUrl AndroidGifStorage::playbackUrl(const QUrl &url)
{
    if (url.isLocalFile())
        return desktop.playbackUrl(url);
    if (url.scheme() != QLatin1String("content"))
        return url;

    const QUrl cached = playback_cache.cachedUrl(url);
    if (!cached.isEmpty())
        return cached;

    // The viewer prepares playback on a worker thread. The document is
    // streamed straight into a temporary cache file instead of being copied
    // into a Java byte array and over JNI, keeping memory flat for large GIFs.
    const QString temp_path = playback_cache.tempPath(url);
    if (!temp_path.isEmpty()) {
        if (copyDocumentToFile(url, temp_path)) {
            const QUrl stored = playback_cache.commit(url, temp_path);
            if (!stored.isEmpty())
                return stored;
        } else {
            QFile::remove(temp_path);
        }
        qWarning() << "Streaming playback copy failed for" << url.toString();
    }

    // Fall back to the byte-array copy so playback still works if the
    // streaming JNI path fails. Returning the content:// URL would leave
    // AnimatedImage unable to open the document.
    const QByteArray data = readContent(url);
    if (data.isEmpty())
        return url;
    const QUrl stored = playback_cache.store(url, data);
    return stored.isEmpty() ? url : stored;
}

QString AndroidGifStorage::validateFile(const QUrl &url) const
{
    if (url.isLocalFile())
        return desktop.validateFile(url);
    if (url.scheme() != QLatin1String("content"))
        return tr("Unsupported location.");
    if (!documentExists(url))
        return tr("File does not exist.");
    return {};
}

GifStorage::RenamePlan AndroidGifStorage::planRename(
    const QUrl &url, const QString &new_base_name) const
{
    if (url.isLocalFile())
        return desktop.planRename(url, new_base_name);
    if (url.scheme() != QLatin1String("content")) {
        RenamePlan plan;
        plan.error = tr("Unsupported location.");
        return plan;
    }

    RenamePlan plan;
    const QString old_display_name = displayNameFor(url);
    if (old_display_name.isEmpty()) {
        plan.error = tr("File does not exist.");
        return plan;
    }

    const QFileInfo file_info(old_display_name);
    // completeBaseName() keeps inner dots: the rename plan must treat
    // "cat.funny.gif" as "cat.funny", matching the dialog prefill.
    const QString old_name = file_info.completeBaseName();
    const QString trimmed_name = new_base_name.trimmed();

    if (trimmed_name.isEmpty()) {
        plan.error = tr("Name cannot be empty.");
        return plan;
    }
    if (trimmed_name == old_name)
        return plan;

    if (trimmed_name.contains(QRegularExpression("[/\\\\:*?\"<>|]"))) {
        plan.error = tr("Name contains invalid characters.");
        return plan;
    }

    const QString extension = file_info.suffix();
    const QString new_display_name =
        extension.isEmpty() ? trimmed_name
                            : trimmed_name + QLatin1Char('.') + extension;

    if (childExists(url, new_display_name)) {
        plan.error = tr("A file with this name already exists.");
        return plan;
    }

    plan.new_display_name = new_display_name;
    plan.changed = true;
    return plan;
}

QString AndroidGifStorage::removeFile(const QUrl &url)
{
    if (url.isLocalFile())
        return desktop.removeFile(url);
    if (url.scheme() != QLatin1String("content"))
        return tr("Unsupported location.");

    const QString display_name = displayNameFor(url);
    const bool removed = jni::callStaticBool(
        jni::SAF_STORAGE_CLASS, "deleteDocument", url);

    if (!removed) {
        return tr("Failed to delete file: %1")
            .arg(display_name.isEmpty() ? url.toString() : display_name);
    }
    return {};
}

QString AndroidGifStorage::renameFile(const QUrl &url,
                                      const QString &new_display_name)
{
    if (url.isLocalFile())
        return desktop.renameFile(url, new_display_name);
    if (url.scheme() != QLatin1String("content"))
        return tr("Unsupported location.");

    const bool renamed = jni::callStaticBool(
        jni::SAF_STORAGE_CLASS, "renameDocument", url, new_display_name);

    if (!renamed)
        return tr("Failed to rename file.");
    return {};
}
