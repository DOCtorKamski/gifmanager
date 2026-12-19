#ifndef GIF_ITEM_H
#define GIF_ITEM_H

#include <QMetaType>
#include <QString>
#include <QUrl>
#include <QtGlobal>

// A single GIF as seen by the application. `url` is the stable identity
// (file:// on desktop, content:// on Android) and `fileName` is the display
// name supplied by the storage backend. The optional metadata identifies the
// document revision so persistent thumbnails can be invalidated when a file
// changes.
struct GifItem
{
    QUrl url;
    QString fileName;
    qint64 lastModifiedMs = 0;
    qint64 fileSize = 0;
};

Q_DECLARE_METATYPE(GifItem)

#endif // GIF_ITEM_H
