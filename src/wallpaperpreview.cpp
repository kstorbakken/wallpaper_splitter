#include "wallpaperpreview.h"
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

QString WallpaperPreview::lockPath() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation))
            .filePath("wallpaper-splitter/preview.lock");
}

WallpaperPreview::WallpaperPreview(PlasmaApplicator &applicator)
    : applicator(applicator), lock(lockPath()) {
    lock.setStaleLockTime(0);
}

WallpaperPreview::~WallpaperPreview() {
    if (active() && !finish().success) directory->setAutoRemove(false);
}

OperationResult WallpaperPreview::start(const QImage &image, const QList<ScreenCrop> &screens) {
    if (active()) return OperationResult::failure(OperationError::Arguments,
                                                  QObject::tr("A preview is already active."));
    QList<CropArtifact> artifacts;
    const auto result = OutputService::createCrops(image, screens, &artifacts);
    return result.success ? showCrops(artifacts) : result;
}

OperationResult WallpaperPreview::showCrops(const QList<CropArtifact> &artifacts) {
    if (active() && snapshot.size() != artifacts.size()) {
        return OperationResult::failure(OperationError::Plasma,
                                        QObject::tr("The number of monitors changed during the preview."));
    }
    if (!active()) directory.emplace();
    if (!directory->isValid()) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not create temporary preview files."));
    }
    // New filenames make Plasma reload the wallpaper on each update.
    QTemporaryDir next(QDir(directory->path()).filePath(QStringLiteral("preview-XXXXXX")));
    if (!next.isValid()) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not create temporary preview files."));
    }
    const ExportOptions options{next.path(), QStringLiteral("preview-{number}"),
                                CollisionPolicy::Fail, OutputFormat::Png};
    const auto exported = OutputService::exportCrops(artifacts, QStringLiteral("preview"), options);
    if (!exported.success) return exported;

    if (!active()) {
        QDir().mkpath(QFileInfo(lockPath()).absolutePath());
        if (!lock.tryLock()) return OperationResult::failure(OperationError::Collision,
                                                            QObject::tr("Another wallpaper operation is in progress."));
        const auto captured = applicator.captureWallpaper(&snapshot);
        if (!captured.success || snapshot.size() != artifacts.size()) {
            snapshot = {};
            lock.unlock();
            return captured.success ? OperationResult::failure(OperationError::Plasma,
                       QObject::tr("Plasma could not save the previous wallpaper for every monitor.")) : captured;
        }
    }
    QList<ScreenCrop> screens;
    for (const auto &artifact : artifacts) screens.append(artifact.screen);
    const auto applied = applicator.apply(screens, exported.paths);
    // Keep both sets of files if Plasma partially applied an update and restoration fails.
    next.setAutoRemove(false);
    if (!applied.success) {
        const auto restored = finish();
        if (!restored.success) return OperationResult::failure(OperationError::Plasma,
                applied.message + '\n' + restored.message);
        return applied;
    }
    if (!displayedDirectory.isEmpty()) QDir(displayedDirectory).removeRecursively();
    displayedDirectory = next.path();
    return applied;
}

OperationResult WallpaperPreview::finish() {
    if (!active()) return OperationResult::ok();
    const auto result = applicator.restoreWallpaper(snapshot);
    if (result.success) {
        snapshot = {};
        directory.reset();
        displayedDirectory.clear();
        lock.unlock();
    }
    return result;
}
