#include "gif_model.h"
#include "thumbnail_provider.h"

#include <QByteArray>

GifModel::GifModel(ThumbnailProvider *provider, QObject *parent)
    : QAbstractListModel(parent)
    , thumbnail_provider(provider)
{
}

int GifModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    return items.size();
}

QVariant GifModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= items.size())
        return {};

    const Item &item = items.at(index.row());

    switch (role) {
    case FileNameRole:
        return item.file_name;
    case FileUrlRole:
        return item.url;
    case ThumbnailUrlRole:
        if (!item.thumbnail_ready || item.image_id.isEmpty())
            return QUrl();
        return QUrl(QStringLiteral("image://gifthumb/") + item.image_id);
    case ThumbnailReadyRole:
        return item.thumbnail_ready;
    default:
        return {};
    }
}

QHash<int, QByteArray> GifModel::roleNames() const
{
    QHash<int, QByteArray> roles;
    roles[FileNameRole] = "fileName";
    roles[FileUrlRole] = "fileUrl";
    roles[ThumbnailUrlRole] = "thumbnailUrl";
    roles[ThumbnailReadyRole] = "thumbnailReady";
    return roles;
}

void GifModel::resetFiles(const QList<GifItem> &gif_items)
{
    beginResetModel();

    // Thumbnail URLs must not be reused across reloads: QML caches decoded
    // thumbnails by URL, and a stale pixmap (for example from before a
    // thumbnail-size change) would otherwise be shown.
    ++generation;

    if (thumbnail_provider)
        thumbnail_provider->clear();

    items.clear();
    url_to_row.clear();
    items.reserve(gif_items.size());

    for (const GifItem &gif_item : gif_items) {
        Item item;
        item.url = gif_item.url;
        item.file_name = gif_item.fileName;
        item.last_modified_ms = gif_item.lastModifiedMs;
        item.file_size = gif_item.fileSize;
        url_to_row.insert(item.url, items.size());
        items.append(item);
    }

    endResetModel();
}

void GifModel::setThumbnail(const QUrl &url, const QImage &image)
{
    const auto it = url_to_row.constFind(url);
    if (it == url_to_row.constEnd())
        return;

    const int row = it.value();
    Item &item = items[row];

    const QString old_id = item.image_id;
    item.revision++;
    item.image_id = makeImageId(item);
    item.thumbnail_ready = true;

    if (thumbnail_provider)
        thumbnail_provider->setImage(item.image_id, image);
    if (!old_id.isEmpty() && thumbnail_provider)
        thumbnail_provider->removeImage(old_id);

    const QModelIndex model_index = index(row, 0);
    emit dataChanged(model_index, model_index,
                     {ThumbnailUrlRole, ThumbnailReadyRole});
}

bool GifModel::clearThumbnail(const QUrl &url)
{
    const auto it = url_to_row.constFind(url);
    if (it == url_to_row.constEnd())
        return false;

    Item &item = items[it.value()];
    if (!item.thumbnail_ready && item.image_id.isEmpty())
        return false;

    const QString old_id = item.image_id;
    item.image_id.clear();
    item.thumbnail_ready = false;

    if (!old_id.isEmpty() && thumbnail_provider)
        thumbnail_provider->removeImage(old_id);

    const QModelIndex model_index = index(it.value(), 0);
    emit dataChanged(model_index, model_index,
                     {ThumbnailUrlRole, ThumbnailReadyRole});
    return true;
}

bool GifModel::removeFile(const QUrl &url)
{
    const auto it = url_to_row.constFind(url);
    if (it == url_to_row.constEnd())
        return false;

    const int row = it.value();

    if (thumbnail_provider && !items.at(row).image_id.isEmpty())
        thumbnail_provider->removeImage(items.at(row).image_id);

    beginRemoveRows(QModelIndex(), row, row);
    items.removeAt(row);
    endRemoveRows();

    rebuildUrlIndex();
    return true;
}

bool GifModel::contains(const QUrl &url) const
{
    return url_to_row.contains(url);
}

bool GifModel::gifItem(const QUrl &url, GifItem *item) const
{
    if (!item)
        return false;
    const auto it = url_to_row.constFind(url);
    if (it == url_to_row.constEnd())
        return false;

    const Item &entry = items.at(it.value());
    item->url = entry.url;
    item->fileName = entry.file_name;
    item->lastModifiedMs = entry.last_modified_ms;
    item->fileSize = entry.file_size;
    return true;
}

QString GifModel::makeImageId(const Item &item) const
{
    const QString encoded = QString::fromLatin1(
        item.url.toString().toUtf8().toBase64(QByteArray::Base64UrlEncoding
                                              | QByteArray::OmitTrailingEquals));
    return encoded + QLatin1Char('/') + QString::number(item.revision)
           + QLatin1Char('/') + QString::number(generation);
}

void GifModel::rebuildUrlIndex()
{
    url_to_row.clear();
    for (int i = 0; i < items.size(); ++i)
        url_to_row.insert(items.at(i).url, i);
}
