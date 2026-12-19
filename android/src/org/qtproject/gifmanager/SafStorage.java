package org.qtproject.gifmanager;

import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.net.Uri;
import android.provider.DocumentsContract;

import java.io.ByteArrayOutputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Small SAF bridge used by AndroidGifStorage.
 *
 * The class deliberately exposes only primitive/String/byte[] values so the
 * C++ side can use straightforward JNI signatures. All methods are safe to
 * call from the loader thread.
 */
public final class SafStorage {
    private SafStorage() {
    }

    private static Uri childDocumentsUri(Uri uri) {
        try {
            final String documentId = DocumentsContract.isTreeUri(uri)
                    ? DocumentsContract.getTreeDocumentId(uri)
                    : DocumentsContract.getDocumentId(uri);
            try {
                return DocumentsContract.buildChildDocumentsUriUsingTree(uri, documentId);
            } catch (Exception ignored) {
                return DocumentsContract.buildChildDocumentsUri(
                        uri.getAuthority(), documentId);
            }
        } catch (Exception ignored) {
            return null;
        }
    }

    private static Uri treeUriForDocument(Uri documentUri) {
        if (DocumentsContract.isTreeUri(documentUri)) {
            return documentUri;
        }

        List<String> segments = documentUri.getPathSegments();
        if (segments.size() >= 2 && "tree".equals(segments.get(0))) {
            return DocumentsContract.buildTreeDocumentUri(
                    documentUri.getAuthority(), segments.get(1));
        }
        return null;
    }

    private static Uri documentUri(Uri tree, String documentId) {
        try {
            return DocumentsContract.buildDocumentUriUsingTree(tree, documentId);
        } catch (Exception ignored) {
            return DocumentsContract.buildDocumentUri(tree.getAuthority(), documentId);
        }
    }

    private static Uri parseUri(String value) {
        try {
            return Uri.parse(value);
        } catch (Exception ignored) {
            return null;
        }
    }

    public static String[] listGifs(Context context, String treeUri) {
        final ContentResolver resolver = context.getContentResolver();
        final Uri tree = parseUri(treeUri);
        final Uri children = tree != null ? childDocumentsUri(tree) : null;
        if (children == null) {
            return null;
        }

        final List<String[]> entries = new ArrayList<>();

        try (Cursor cursor = resolver.query(children, new String[]{
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_LAST_MODIFIED,
                DocumentsContract.Document.COLUMN_SIZE
        }, null, null, null)) {
            if (cursor == null) {
                return null;
            }

            final int idIndex = cursor.getColumnIndex(
                    DocumentsContract.Document.COLUMN_DOCUMENT_ID);
            final int nameIndex = cursor.getColumnIndex(
                    DocumentsContract.Document.COLUMN_DISPLAY_NAME);
            final int mimeIndex = cursor.getColumnIndex(
                    DocumentsContract.Document.COLUMN_MIME_TYPE);
            final int modifiedIndex = cursor.getColumnIndex(
                    DocumentsContract.Document.COLUMN_LAST_MODIFIED);
            final int sizeIndex = cursor.getColumnIndex(
                    DocumentsContract.Document.COLUMN_SIZE);
            if (idIndex < 0 || nameIndex < 0) {
                return null;
            }

            while (cursor.moveToNext()) {
                final String name = cursor.getString(nameIndex);
                final String mime = mimeIndex >= 0 ? cursor.getString(mimeIndex) : null;
                if (name == null
                        || !name.toLowerCase(Locale.ROOT).endsWith(".gif")
                        || DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
                    continue;
                }

                final String documentId = cursor.getString(idIndex);
                final Uri document = documentUri(tree, documentId);
                final long modified = modifiedIndex >= 0
                        && !cursor.isNull(modifiedIndex)
                        ? cursor.getLong(modifiedIndex) : 0L;
                final long size = sizeIndex >= 0 && !cursor.isNull(sizeIndex)
                        ? cursor.getLong(sizeIndex) : 0L;
                entries.add(new String[]{document.toString(), name,
                        Long.toString(modified), Long.toString(size)});
            }
        } catch (Exception e) {
            return null;
        }

        // The C++ backend sorts once for both platforms, so the cursor order can
        // be forwarded as-is. Each entry carries url, name, modified ms, size.
        final String[] result = new String[entries.size() * 4];
        for (int i = 0; i < entries.size(); ++i) {
            result[i * 4] = entries.get(i)[0];
            result[i * 4 + 1] = entries.get(i)[1];
            result[i * 4 + 2] = entries.get(i)[2];
            result[i * 4 + 3] = entries.get(i)[3];
        }
        return result;
    }

    /**
     * Checks that the URI has the shape of a SAF tree/document container
     * without querying the provider. Listing reports permission or IO errors
     * asynchronously; avoiding a second enumeration here halves the provider
     * work when opening a folder.
     */
    public static boolean isContainer(Context context, String treeUri) {
        final Uri tree = parseUri(treeUri);
        return tree != null && childDocumentsUri(tree) != null;
    }

    public static byte[] readFile(Context context, String documentUri) {
        final ContentResolver resolver = context.getContentResolver();

        try (InputStream input = resolver.openInputStream(Uri.parse(documentUri));
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            if (input == null) {
                return null;
            }

            final byte[] buffer = new byte[8192];
            int read;
            while ((read = input.read(buffer)) != -1) {
                output.write(buffer, 0, read);
            }
            return output.toByteArray();
        } catch (Exception ignored) {
            return null;
        }
    }

    /**
     * Decodes the first frame of a GIF at a reduced sample size and returns
     * ARGB pixels directly: [width, height, pixels...]. Returning raw pixels
     * avoids the PNG encode/decode round-trip that dominated thumbnail cost.
     */
    public static int[] readThumbnail(Context context, String documentUri,
                                      int maxDimension) {
        if (maxDimension <= 0) {
            return null;
        }

        final ContentResolver resolver = context.getContentResolver();
        final Uri uri = parseUri(documentUri);
        if (uri == null) {
            return null;
        }

        final BitmapFactory.Options bounds = new BitmapFactory.Options();
        bounds.inJustDecodeBounds = true;
        try (InputStream input = resolver.openInputStream(uri)) {
            if (input == null) {
                return null;
            }
            BitmapFactory.decodeStream(input, null, bounds);
        } catch (Exception ignored) {
            return null;
        }

        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) {
            return null;
        }

        final BitmapFactory.Options options = new BitmapFactory.Options();
        options.inSampleSize = sampleSizeFor(bounds.outWidth, bounds.outHeight,
                maxDimension);
        options.inPreferredConfig = Bitmap.Config.ARGB_8888;

        Bitmap bitmap = null;
        try (InputStream input = resolver.openInputStream(uri)) {
            if (input == null) {
                return null;
            }
            bitmap = BitmapFactory.decodeStream(input, null, options);
        } catch (Exception ignored) {
            bitmap = null;
        }

        if (bitmap == null) {
            return null;
        }

        try {
            final int width = bitmap.getWidth();
            final int height = bitmap.getHeight();
            if (width <= 0 || height <= 0) {
                return null;
            }
            final int[] pixels = new int[2 + width * height];
            pixels[0] = width;
            pixels[1] = height;
            bitmap.getPixels(pixels, 2, width, 0, 0, width, height);
            return pixels;
        } catch (Exception ignored) {
            return null;
        } finally {
            bitmap.recycle();
        }
    }

    /**
     * Streams a SAF document into a local file without materialising the whole
     * GIF in a Java byte array or copying it over JNI.
     */
    public static boolean copyDocumentToFile(Context context, String documentUri,
                                             String destinationPath) {
        if (destinationPath == null || destinationPath.isEmpty()) {
            return false;
        }

        final ContentResolver resolver = context.getContentResolver();
        final Uri uri = parseUri(documentUri);
        if (uri == null) {
            return false;
        }

        try (InputStream input = resolver.openInputStream(uri);
             FileOutputStream output = new FileOutputStream(destinationPath)) {
            if (input == null) {
                return false;
            }

            final byte[] buffer = new byte[64 * 1024];
            int read;
            while ((read = input.read(buffer)) != -1) {
                output.write(buffer, 0, read);
            }
            output.flush();
            return true;
        } catch (Exception ignored) {
            return false;
        }
    }

    private static int sampleSizeFor(int width, int height, int maxDimension) {
        final int largest = Math.max(width, height);
        int sample = 1;
        while (largest / (sample * 2) >= maxDimension) {
            sample *= 2;
        }
        return sample;
    }

    public static String displayName(Context context, String documentUri) {
        final ContentResolver resolver = context.getContentResolver();

        try (Cursor cursor = resolver.query(Uri.parse(documentUri), new String[]{
                DocumentsContract.Document.COLUMN_DISPLAY_NAME
        }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                return cursor.getString(0);
            }
        } catch (Exception ignored) {
        }
        return null;
    }

    public static boolean childExists(Context context, String documentUri,
                                      String displayName) {
        final Uri document = parseUri(documentUri);
        final Uri tree = document != null ? treeUriForDocument(document) : null;
        if (tree == null) {
            return false;
        }

        final ContentResolver resolver = context.getContentResolver();
        final Uri children = childDocumentsUri(tree);
        if (children == null) {
            return false;
        }

        try (Cursor cursor = resolver.query(children, new String[]{
                DocumentsContract.Document.COLUMN_DISPLAY_NAME
        }, null, null, null)) {
            if (cursor == null) {
                return false;
            }

            while (cursor.moveToNext()) {
                final String name = cursor.getString(0);
                if (name != null && name.equalsIgnoreCase(displayName)) {
                    return true;
                }
            }
        } catch (Exception ignored) {
        }
        return false;
    }

    public static boolean deleteDocument(Context context, String documentUri) {
        try {
            return DocumentsContract.deleteDocument(
                    context.getContentResolver(), Uri.parse(documentUri));
        } catch (Exception ignored) {
            return false;
        }
    }

    public static boolean renameDocument(Context context, String documentUri,
                                         String displayName) {
        try {
            return DocumentsContract.renameDocument(
                    context.getContentResolver(), Uri.parse(documentUri),
                    displayName) != null;
        } catch (Exception ignored) {
            return false;
        }
    }

    public static boolean takePersistablePermission(Context context, String treeUri) {
        try {
            context.getContentResolver().takePersistableUriPermission(
                    Uri.parse(treeUri),
                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                            | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            return true;
        } catch (Exception ignored) {
            return false;
        }
    }
}
