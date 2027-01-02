# Gif Manager

A cross-platform GIF manager built with **Qt 6** and **QML**. Browse a folder of GIFs as a thumbnail grid, search, open a full-size viewer, rename, delete, copy, and share GIFs — on desktop and Android.

## Screenshots
<img width="682" height="748" alt="image" src="https://github.com/user-attachments/assets/50c10ad8-53bd-4b95-9cf9-f53b553c4f62" />

<img width="477" height="558" alt="image" src="https://github.com/user-attachments/assets/9edd595d-593f-4126-9421-21b0bccdb106" />

<img width="681" height="636" alt="image" src="https://github.com/user-attachments/assets/3d2c8d3e-4963-43b6-8275-67ab6d54ab5c" />



## Features

- **Thumbnail grid** with a responsive layout and lazy, on-demand thumbnail loading.
- **Animated grid previews** on desktop (Android keeps the grid static and animates only in the viewer).
- **Full-size viewer** with swipe navigation, adjacent-GIF prefetching, and an optional loading state while Android prepares playback.
- **Search** by file name with configurable debouncing.
- **File management**: rename, delete with confirmation, and keyboard-friendly dialogs.
- **Clipboard and sharing**: copy a GIF as a file/image on desktop, copy a document URI or open the Android share sheet on Android.
- **Settings**: default folder, thumbnail size, search debounce, and reset to defaults.
- **HiDPI support**: thumbnails are decoded for the current device pixel ratio (capped at 512 px on the long side).
- **Caching**: bounded in-memory thumbnail cache; Android additionally uses a persistent 128 MB disk thumbnail cache and a session playback cache.
- **Android Storage Access Framework** support via `content://` document URIs and persisted folder permissions.

## Requirements

### Desktop

- CMake 3.19+
- Qt 6.5 or newer with the following modules:
  - Core, Gui, Qml, Quick, Quick Controls 2, Quick Dialogs 2, Quick Layouts, Concurrent
  - Test (for the unit tests)
- A C++17-capable compiler

### Android

- Qt 6.5+ for Android
- JDK 17+
- Android SDK and NDK

## Build and Run

Configure and build the desktop application:

```bash
cmake -B build -DCMAKE_PREFIX_PATH=/path/to/Qt/6.x.x/gcc_64
cmake --build build
./build/gifmanager
```

The project can also be opened directly in Qt Creator.

Tests are built by default. To skip them, configure with `-DBUILD_TESTING=OFF`.

## Tests

```bash
ctest --test-dir build --output-on-failure
```

The test suite covers the model, thumbnail loading and caching, threaded loading, storage backends, playback preparation, settings, path utilities, and the desktop clipboard payload.

## Usage

- **Open a GIF**: click or tap a grid cell.
- **Context menu**: right-click on desktop or press and hold on Android.
- **Search**: type in the search field above the grid.
- **Navigate the viewer**: use the on-screen controls or swipe horizontally on Android; the Android back button closes the viewer.
- **Choose a folder**: use the toolbar button or pick a new folder in Settings.

## Project Layout

| Path | Description |
|---|---|
| `src/core/` | C++ backend: storage abstraction, model, loader, thumbnail service, caches, settings, clipboard and sharing |
| `qml/` | QML front-end: main window, grid delegate, viewer, menus and dialogs |
| `android/` | Android manifest and Java bridges for SAF storage, clipboard and sharing |
| `tests/` | Qt Test unit tests wired up through CTest |

## License

This project is licensed under the GNU General Public License v3.0 or later (GPL-3.0-or-later). See [LICENSE](LICENSE) for the full license text.

Qt 6 is used under the GPLv3 open-source license option.
