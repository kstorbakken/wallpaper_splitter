#include "outputservice.h"
#include "setlibrary.h"
#include "wallpaperpreview.h"
#include <QLockFile>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QSet>
#include <QSettings>
#include <KConfig>
#include <KConfigGroup>

#include <algorithm>
#include <utility>

namespace {
bool hasVisibleTransparency(const QImage &image) {
    if (!image.hasAlphaChannel()) return false;
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < argb.height(); ++y) {
        const auto *pixels = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x)
            if (qAlpha(pixels[x]) != 255) return true;
    }
    return false;
}

OutputFormat automaticFormat(const QImage &image, const QString &sourceName = {}) {
    // Preserve the lossless character of PNG inputs. Other opaque wallpaper
    // formats are normally photographic and benefit substantially from JPEG.
    if (QFileInfo(sourceName).suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) == 0
        || hasVisibleTransparency(image)) return OutputFormat::Png;
    return OutputFormat::Jpeg;
}

OutputFormat encodedFormat(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg"))
        return OutputFormat::Jpeg;
    if (suffix == QStringLiteral("png")) return OutputFormat::Png;
    return OutputFormat::Automatic;
}

QString extension(OutputFormat format) {
    return format == OutputFormat::Jpeg ? QStringLiteral("jpg") : QStringLiteral("png");
}

OperationResult writeImage(const QImage &image, const QString &path,
                           OutputFormat format, int jpegQuality) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not open %1 for writing: %2")
                                                .arg(path, file.errorString()));
    }
    const char *encoder = format == OutputFormat::Jpeg ? "JPEG" : "PNG";
    const int quality = format == OutputFormat::Jpeg ? qBound(1, jpegQuality, 100) : -1;
    if (!image.save(&file, encoder, quality)) {
        file.cancelWriting();
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not encode %1 as %2.")
                                                .arg(path, QString::fromLatin1(encoder)));
    }
    if (!file.commit()) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not finish writing %1: %2")
                                                .arg(path, file.errorString()));
    }
    return OperationResult::ok({path});
}

OperationResult copyImage(const QString &sourcePath, const QString &path) {
    QFile source(sourcePath);
    QSaveFile destination(path);
    if (!source.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly)) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not copy %1 to %2.")
                                                .arg(sourcePath, path));
    }
    while (!source.atEnd()) {
        const QByteArray block = source.read(1024 * 1024);
        if (block.isEmpty() || destination.write(block) != block.size()) {
            destination.cancelWriting();
            return OperationResult::failure(OperationError::FileSystem,
                                            QObject::tr("Could not copy %1 to %2.")
                                                    .arg(sourcePath, path));
        }
    }
    if (!destination.commit()) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not finish writing %1: %2")
                                                .arg(path, destination.errorString()));
    }
    return OperationResult::ok({path});
}

OperationResult writeJson(const QJsonObject &object, const QString &path) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not open %1 for writing: %2")
                                                .arg(path, file.errorString()));
    }
    if (file.write(QJsonDocument(object).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not write manifest %1: %2")
                                                .arg(path, file.errorString()));
    }
    return OperationResult::ok({}, path);
}

QString cropDigest(const QImage &image) {
    // Palette indexes omit colors and packed formats can contain unused row
    // padding. Hash their actual colors; preserve higher-precision pixel data.
    const QImage packed = image.depth() < 32 ? image.convertToFormat(QImage::Format_ARGB32) : image;
    const QByteArrayView pixels(reinterpret_cast<const char *>(packed.constBits()),
                                packed.sizeInBytes());
    return QString::fromLatin1(QCryptographicHash::hash(pixels, QCryptographicHash::Sha256)
                                       .toHex().left(16));
}

OperationResult expandNames(const QList<CropArtifact> &artifacts,
                            const QList<OutputFormat> &formats,
                            const QString &sourceName,
                            const QString &nameTemplate,
                            int revision,
                            QStringList *names) {
    if (nameTemplate.trimmed().isEmpty()) {
        return OperationResult::failure(OperationError::Arguments,
                                        QObject::tr("The filename template cannot be empty."));
    }
    if (nameTemplate.contains('/') || nameTemplate.contains('\\')) {
        return OperationResult::failure(OperationError::Arguments,
                                        QObject::tr("The filename template cannot contain path separators."));
    }

    static const QSet<QString> allowed{
            QStringLiteral("source"), QStringLiteral("screen"), QStringLiteral("number"),
            QStringLiteral("revision"), QStringLiteral("digest")};
    const QRegularExpression tokenExpression(QStringLiteral(R"(\{([^{}]+)\})"));
    auto matchIterator = tokenExpression.globalMatch(nameTemplate);
    while (matchIterator.hasNext()) {
        const QString token = matchIterator.next().captured(1);
        if (!allowed.contains(token)) {
            return OperationResult::failure(
                    OperationError::Arguments,
                    QObject::tr("Unknown filename field: {%1}").arg(token));
        }
    }
    QString withoutTokens = nameTemplate;
    withoutTokens.remove(tokenExpression);
    if (withoutTokens.contains('{') || withoutTokens.contains('}')) {
        return OperationResult::failure(OperationError::Arguments,
                                        QObject::tr("The filename template contains unmatched braces."));
    }

    const QString safeSource = OutputService::sanitizeFileComponent(
            QFileInfo(sourceName).completeBaseName().isEmpty()
                    ? QStringLiteral("wallpaper") : QFileInfo(sourceName).completeBaseName());
    const QString revisionSuffix = revision > 1
            ? QStringLiteral("-r%1").arg(revision) : QString();
    QSet<QString> uniqueNames;
    names->clear();
    for (const CropArtifact &artifact : artifacts) {
        QString name = nameTemplate;
        name.replace(QStringLiteral("{source}"), safeSource);
        name.replace(QStringLiteral("{screen}"), OutputService::sanitizeFileComponent(
                artifact.screen.name.isEmpty()
                        ? QObject::tr("screen-%1").arg(artifact.screen.number)
                        : artifact.screen.name));
        name.replace(QStringLiteral("{number}"), QString::number(artifact.screen.number));
        name.replace(QStringLiteral("{revision}"), revisionSuffix);
        name.replace(QStringLiteral("{digest}"), artifact.digest);
        if (revision > 1 && !nameTemplate.contains(QStringLiteral("{revision}"))) {
            name += revisionSuffix;
        }
        name = OutputService::sanitizeFileComponent(name);
        if (name.isEmpty()) {
            return OperationResult::failure(OperationError::Arguments,
                                            QObject::tr("The filename template produced an empty name."));
        }
        name += QStringLiteral(".") + extension(formats.at(names->size()));
        if (uniqueNames.contains(name)) {
            return OperationResult::failure(
                    OperationError::Arguments,
                    QObject::tr("The filename template produces the duplicate name %1.").arg(name));
        }
        uniqueNames.insert(name);
        names->append(name);
    }
    return OperationResult::ok();
}

bool anyExists(const QString &directory, const QStringList &names) {
    const QDir dir(directory);
    return std::any_of(names.cbegin(), names.cend(), [&](const QString &name) {
        return QFileInfo::exists(dir.filePath(name));
    });
}

OperationResult exportArtifacts(const QList<CropArtifact> &artifacts,
                                const QString &sourceName,
                                const ExportOptions &options) {
    if (options.directory.isEmpty()) {
        return OperationResult::failure(OperationError::Arguments,
                                        QObject::tr("No export directory was selected."));
    }
    QList<OutputFormat> formats;
    for (const CropArtifact &artifact : artifacts) {
        OutputFormat format = options.format;
        if (format == OutputFormat::Automatic) {
            format = encodedFormat(artifact.encodedPath);
            if (format == OutputFormat::Automatic)
                format = automaticFormat(artifact.image, sourceName);
        }
        formats.append(format);
    }
    QStringList names;
    OperationResult result = expandNames(artifacts, formats, sourceName,
                                         options.fileNameTemplate, 0, &names);
    if (!result.success) return result;
    if (!QDir().mkpath(options.directory)) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not create export directory %1.")
                                                .arg(options.directory));
    }
    const bool collision = anyExists(options.directory, names);
    if (collision && (options.collisionPolicy == CollisionPolicy::Ask
                      || options.collisionPolicy == CollisionPolicy::Fail)) {
        return OperationResult::failure(OperationError::Collision,
                                        QObject::tr("One or more export files already exist."));
    }
    if (collision && options.collisionPolicy == CollisionPolicy::Revision) {
        int revision = 2;
        do {
            result = expandNames(artifacts, formats, sourceName,
                                 options.fileNameTemplate, revision++, &names);
            if (!result.success) return result;
        } while (anyExists(options.directory, names));
    }

    QStringList paths;
    const QDir directory(options.directory);
    for (int index = 0; index < artifacts.size(); ++index) {
        const QString path = directory.filePath(names.at(index));
        const CropArtifact &artifact = artifacts.at(index);
        const bool canCopy = options.format == OutputFormat::Automatic
                && !artifact.encodedPath.isEmpty()
                && encodedFormat(artifact.encodedPath) == formats.at(index);
        result = canCopy ? copyImage(artifact.encodedPath, path)
                         : writeImage(artifact.image, path, formats.at(index), options.jpegQuality);
        if (!result.success) return OperationResult::failure(result.error, result.message, paths);
        paths.append(path);
    }
    return OperationResult::ok(paths);
}

QJsonObject rectangleJson(const QRect &rectangle) {
    return {{QStringLiteral("x"), rectangle.x()},
            {QStringLiteral("y"), rectangle.y()},
            {QStringLiteral("width"), rectangle.width()},
            {QStringLiteral("height"), rectangle.height()}};
}

QJsonObject sizeJson(const QSize &size) {
    return {{QStringLiteral("width"), size.width()},
            {QStringLiteral("height"), size.height()}};
}

QJsonObject managedManifest(const QString &setId, const QString &createdAt,
                            const QString &status, const QString &error,
                            const QString &sourceName, const QString &sourcePath,
                            const QSize &originalSize, const QSize &renderedSize,
                            const QSize &panoramaSize,
                            const QList<CropArtifact> &artifacts,
                            const QStringList &relativePaths) {
    QJsonArray crops;
    for (int index = 0; index < artifacts.size(); ++index) {
        const CropArtifact &artifact = artifacts.at(index);
        crops.append(QJsonObject{
                {QStringLiteral("screenName"), artifact.screen.name},
                {QStringLiteral("screenNumber"), artifact.screen.number},
                {QStringLiteral("desktopGeometry"), rectangleJson(artifact.screen.desktopGeometry)},
                {QStringLiteral("cropRectangle"), rectangleJson(artifact.screen.cropRect)},
                {QStringLiteral("digest"), artifact.digest},
                {QStringLiteral("path"), relativePaths.at(index)}});
    }
    QJsonObject manifest{
            {QStringLiteral("schemaVersion"), 1},
            {QStringLiteral("id"), setId},
            {QStringLiteral("createdAt"), createdAt},
            {QStringLiteral("status"), status},
            {QStringLiteral("sourceName"), sourceName},
            {QStringLiteral("originalSize"), sizeJson(originalSize)},
            {QStringLiteral("renderedSize"), sizeJson(renderedSize)},
            {QStringLiteral("panoramaSize"), panoramaSize.isEmpty() ? QJsonValue::Null : QJsonValue(sizeJson(panoramaSize))},
            {QStringLiteral("crops"), crops}};
    if (!sourcePath.isEmpty()) manifest.insert(QStringLiteral("sourcePath"), sourcePath);
    if (!error.isEmpty()) manifest.insert(QStringLiteral("error"), error);
    return manifest;
}

QString idFromBytes(const QByteArray &identity) {
    return QStringLiteral("set-") + QString::fromLatin1(
        QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex().left(32));
}

QString managedSetId(const QSize &originalSize, const QSize &renderedSize,
                     const QList<CropArtifact> &artifacts) {
    QJsonArray crops;
    for (const CropArtifact &artifact : artifacts) {
        crops.append(QJsonObject{
                {QStringLiteral("screenNumber"), artifact.screen.number},
                {QStringLiteral("desktopGeometry"), rectangleJson(artifact.screen.desktopGeometry)},
                {QStringLiteral("cropRectangle"), rectangleJson(artifact.screen.cropRect)},
                {QStringLiteral("digest"), artifact.digest}});
    }
    const QJsonObject identity{
            {QStringLiteral("originalSize"), sizeJson(originalSize)},
            {QStringLiteral("renderedSize"), sizeJson(renderedSize)},
            {QStringLiteral("crops"), crops}};
    return idFromBytes(QJsonDocument(identity).toJson(QJsonDocument::Compact));
}

QJsonObject readManagedManifest(const QDir &root, const QString &id) {
    QFile file(root.filePath(id + QStringLiteral("/manifest.json")));
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
}

OperationResult OperationResult::ok(QStringList paths, const QString &manifestPath) {
    return {true, OperationError::None, {}, std::move(paths), manifestPath};
}

OperationResult OperationResult::failure(OperationError error, const QString &message,
                                         QStringList paths, const QString &manifestPath) {
    return {false, error, message, std::move(paths), manifestPath};
}

OperationResult OutputService::createCrops(const QImage &image,
                                           const QList<ScreenCrop> &screens,
                                           QList<CropArtifact> *artifacts) {
    if (artifacts == nullptr) {
        return OperationResult::failure(OperationError::Arguments,
                                        QObject::tr("No crop output was provided."));
    }
    artifacts->clear();
    if (screens.isEmpty()) {
        return OperationResult::failure(OperationError::ImageLayout,
                                        QObject::tr("No screens are available to crop."));
    }
    if (image.isNull()) {
        return OperationResult::failure(OperationError::ImageLayout,
                                        QObject::tr("The source image could not be loaded."));
    }

    QRect cropBounds;
    for (const ScreenCrop &screen : screens) {
        if (!screen.cropRect.isValid()) {
            return OperationResult::failure(OperationError::ImageLayout,
                                            QObject::tr("Screen %1 has an invalid crop rectangle.")
                                                    .arg(screen.number));
        }
        cropBounds = cropBounds.isNull() ? screen.cropRect : cropBounds.united(screen.cropRect);
    }
    if (cropBounds.width() > image.width() || cropBounds.height() > image.height()) {
        return OperationResult::failure(OperationError::ImageLayout,
                                        QObject::tr("The combined screen layout is larger than the image."));
    }

    QPoint correction;
    if (cropBounds.left() < image.rect().left()) correction.setX(image.rect().left() - cropBounds.left());
    else if (cropBounds.right() > image.rect().right()) correction.setX(image.rect().right() - cropBounds.right());
    if (cropBounds.top() < image.rect().top()) correction.setY(image.rect().top() - cropBounds.top());
    else if (cropBounds.bottom() > image.rect().bottom()) correction.setY(image.rect().bottom() - cropBounds.bottom());

    for (ScreenCrop screen : screens) {
        screen.cropRect.translate(correction);
        if (!image.rect().contains(screen.cropRect)) {
            return OperationResult::failure(OperationError::ImageLayout,
                                            QObject::tr("The crop for screen %1 is outside the image.")
                                                    .arg(screen.number));
        }
        QImage crop = image.copy(screen.cropRect);
        artifacts->append({screen, crop, cropDigest(crop), {}});
    }
    return OperationResult::ok();
}

OperationResult OutputService::exportCrops(const QImage &image,
                                           const QList<ScreenCrop> &screens,
                                           const QString &sourceName,
                                           const ExportOptions &options) {
    QList<CropArtifact> artifacts;
    OperationResult result = createCrops(image, screens, &artifacts);
    if (!result.success) return result;
    return exportArtifacts(artifacts, sourceName, options);
}

OperationResult OutputService::exportCrops(const QList<CropArtifact> &artifacts,
                                           const QString &sourceName,
                                           const ExportOptions &options) {
    if (artifacts.isEmpty()) {
        return OperationResult::failure(OperationError::ImageLayout,
                                        QObject::tr("No screens are available to crop."));
    }
    return exportArtifacts(artifacts, sourceName, options);
}

OperationResult OutputService::exportCrops(const QStringList &cropPaths,
                                           const QList<ScreenCrop> &screens,
                                           const QString &sourceName,
                                           const ExportOptions &options) {
    if (cropPaths.isEmpty() || cropPaths.size() != screens.size()) {
        return OperationResult::failure(OperationError::ImageLayout,
                                        QObject::tr("The saved set has an incomplete crop mapping."));
    }
    QList<CropArtifact> artifacts;
    for (int index = 0; index < cropPaths.size(); ++index) {
        const QImage crop(cropPaths.at(index));
        if (crop.isNull() || crop.size() != screens.at(index).cropRect.size()) {
            return OperationResult::failure(
                    OperationError::FileSystem,
                    QObject::tr("A generated image is missing, unreadable, or has changed dimensions."));
        }
        artifacts.append({screens.at(index), crop, cropDigest(crop), cropPaths.at(index)});
    }
    return exportArtifacts(artifacts, sourceName, options);
}

QString OutputService::defaultManagedRoot() {
    const QString fallback = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
            .filePath(QStringLiteral("wallpaper-splitter/sets"));
    QSettings settings(QSettings::NativeFormat, QSettings::UserScope,
                       QStringLiteral("wallpaper-splitter"), QStringLiteral("settings"));
    const QString configured = settings.value(QStringLiteral("folders/library")).toString().trimmed();
    return configured.isEmpty() || !QFileInfo(configured).isAbsolute() ? fallback : configured;
}

OperationResult OutputService::applyManaged(const QImage &image,
                                            const QSize &originalSize,
                                            const QList<ScreenCrop> &screens,
                                            const QString &sourceName,
                                            const QString &sourcePath,
                                            PlasmaApplicator &applicator,
                                            const QString &managedRoot, const QSize &panoramaSize) {
    QDir().mkpath(QFileInfo(WallpaperPreview::lockPath()).absolutePath());
    QLockFile previewLock(WallpaperPreview::lockPath());
    previewLock.setStaleLockTime(0);
    if (!previewLock.tryLock()) return OperationResult::failure(OperationError::Collision,
            QObject::tr("End the current preview before applying a wallpaper."));
    return writeManaged(image, originalSize, screens, sourceName, sourcePath, &applicator,
                        managedRoot, OutputFormat::Automatic, 90, panoramaSize);
}

OperationResult OutputService::saveManaged(const QImage &image, const QSize &originalSize,
                                           const QList<ScreenCrop> &screens, const QString &sourceName,
                                           const QString &sourcePath, const QString &managedRoot,
                                           OutputFormat format, int jpegQuality, const QSize &panoramaSize) {
    return writeManaged(image, originalSize, screens, sourceName, sourcePath, nullptr,
                        managedRoot, format, jpegQuality, panoramaSize);
}

OperationResult OutputService::replaceManaged(const WallpaperSet &set, const QImage &image, const QSize &originalSize,
                                               const QList<ScreenCrop> &screens, const QString &sourcePath,
                                               OutputFormat format, int jpegQuality, const QSize &panoramaSize) {
    const QString sourceName = sourcePath.isEmpty() ? set.manifest.value("sourceName").toString(set.name)
                                                    : QFileInfo(sourcePath).fileName();
    return writeManaged(image, originalSize, screens, sourceName, sourcePath, nullptr,
                        QFileInfo(set.directory).absolutePath(), format, jpegQuality, panoramaSize, &set);
}

OperationResult OutputService::writeManaged(const QImage &image, const QSize &originalSize,
                                            const QList<ScreenCrop> &screens, const QString &sourceName,
                                            const QString &sourcePath, PlasmaApplicator *applicator,
                                            const QString &managedRoot, OutputFormat requestedFormat,
                                            int jpegQuality, const QSize &panoramaSize, const WallpaperSet *replacement) {
    QList<CropArtifact> artifacts;
    OperationResult result = createCrops(image, screens, &artifacts);
    if (!result.success) return result;

    const QString contentId = managedSetId(originalSize, image.size(), artifacts);
    const QString setsRoot = managedRoot.isEmpty() ? defaultManagedRoot() : managedRoot;
    if (!QDir().mkpath(setsRoot))
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not create the wallpaper library."));
    QLockFile lock(QDir(setsRoot).filePath(".operation.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) return OperationResult::failure(OperationError::Collision,
        QObject::tr("A library operation is in progress. Try again shortly."));
    const QDir root(setsRoot);
    QString setId = contentId;
    QJsonObject previous;
    QSet<QString> oldFiles;
    if (replacement) {
        QSet<int> numbers;
        QList<QRect> geometries;
        for (const auto &artifact : artifacts) {
            const auto &screen = artifact.screen;
            if (screen.number < 1 || numbers.contains(screen.number)
                || !screen.desktopGeometry.isValid() || geometries.contains(screen.desktopGeometry)) {
                return OperationResult::failure(OperationError::ImageLayout,
                    QObject::tr("The updated crops must map to distinct monitors."));
            }
            numbers.insert(screen.number);
            geometries.append(screen.desktopGeometry);
        }
        setId = replacement->id;
        WallpaperSet current;
        result = SetLibrary(setsRoot).load(setId, &current);
        if (!result.success) return result;
        previous = current.manifest;
        if (previous.value("contentId").toString(setId) != replacement->manifest.value("contentId").toString(setId)) {
            return OperationResult::failure(OperationError::Collision,
                QObject::tr("This set was updated after you opened it. Reopen it from the library to replace it."));
        }
        for (const auto &path : current.paths + current.retiredPaths) {
            const QString name = QFileInfo(path).fileName();
            if (!SetLibrary::isManagedCropFileName(name)) {
                return OperationResult::failure(OperationError::FileSystem,
                    QObject::tr("The original set contains a crop with an unrecognized filename."));
            }
            oldFiles.insert(name);
        }
    } else {
        // An in-place update may have kept the original content's identifier.
        // A normal save must never replace that entry with its former contents.
        for (int revision = 1; ; ++revision) {
            previous = readManagedManifest(root, setId);
            if (previous.isEmpty() || previous.value("contentId").toString(setId) == contentId) break;
            setId = idFromBytes(contentId.toLatin1() + '-' + QByteArray::number(revision));
        }
    }
    const QString setDirectory = root.filePath(setId);
    if (!QDir().mkpath(setDirectory)) {
        return OperationResult::failure(OperationError::FileSystem,
                                        QObject::tr("Could not create managed set directory %1.")
                                                .arg(setDirectory));
    }

    const QString manifestPath = QDir(setDirectory).filePath(QStringLiteral("manifest.json"));
    const QJsonArray previousCrops = previous.value(QStringLiteral("crops")).toArray();

    QStringList paths;
    QStringList relativePaths;
    QStringList newFiles;
    auto discardUnpublishedFiles = qScopeGuard([&newFiles] {
        for (const auto &path : newFiles) QFile::remove(path);
    });
    for (int index = 0; index < artifacts.size(); ++index) {
        const CropArtifact &artifact = artifacts.at(index);
        OutputFormat format = requestedFormat == OutputFormat::Automatic
                ? automaticFormat(artifact.image, sourceName) : requestedFormat;
        QString relative;
        if (index < previousCrops.size()) {
            const QString candidate = previousCrops.at(index).toObject()
                                              .value(QStringLiteral("path")).toString();
            const QString candidatePath = QDir(setDirectory).filePath(candidate);
            const QString expectedPrefix = QStringLiteral("screen-%1-%2.")
                    .arg(artifact.screen.number).arg(artifact.digest);
            if (candidate.startsWith(expectedPrefix)
                && !candidate.contains('/') && !candidate.contains('\\')
                && QFileInfo::exists(candidatePath)
                && !QFileInfo(candidatePath).isSymLink()
                && encodedFormat(candidatePath) != OutputFormat::Automatic) {
                relative = candidate;
                format = encodedFormat(candidatePath);
            }
        }
        const bool existingCrop = !relative.isEmpty();
        if (!existingCrop) relative = QStringLiteral("screen-%1-%2.%3")
                .arg(artifact.screen.number).arg(artifact.digest, extension(format));
        const QString path = QDir(setDirectory).filePath(relative);
        const QFileInfo file(path);
        if (replacement && (file.isSymLink() || (file.exists() && !oldFiles.contains(relative)))) {
            return OperationResult::failure(OperationError::Collision,
                QObject::tr("A crop filename is occupied by an unrelated file: %1").arg(path));
        }
        // A save-only operation can find crops that Plasma is already displaying.
        const bool reuse = existingCrop || (replacement && oldFiles.contains(relative));
        const bool newlyCreated = replacement && !file.exists();
        if (applicator || !reuse || QImage(path).size() != artifact.image.size()) {
            result = writeImage(artifact.image, path, format, jpegQuality);
            if (!result.success) return OperationResult::failure(result.error, result.message, paths);
            if (newlyCreated) newFiles.append(path);
        }
        relativePaths.append(relative);
        paths.append(path);
    }

    const QString createdAt = previous.value("createdAt").toString(
            QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    auto manifest = managedManifest(setId, createdAt, QStringLiteral("prepared"), {},
                                    sourceName, sourcePath, originalSize, image.size(), panoramaSize,
                                    artifacts, relativePaths);
    manifest.insert("contentId", contentId);
    if (replacement) {
        manifest.insert("name", previous.value("name").toString(previous.value("sourceName").toString(setId)));
    } else if (previous.contains("name")) {
        manifest.insert("name", previous.value("name"));
    }
    if (replacement || previous.contains("retiredCrops")) {
        QSet<QString> retired;
        for (const auto &value : previous.value("retiredCrops").toArray()) retired.insert(value.toString());
        // Preserve files that a desktop or lock screen may still be using.
        for (const auto &value : previousCrops) {
            const QString relative = value.toObject().value("path").toString();
            if (SetLibrary::isManagedCropFileName(relative)) retired.insert(relative);
        }
        for (const auto &relative : relativePaths) retired.remove(relative);
        QStringList previousFiles(retired.cbegin(), retired.cend());
        previousFiles.sort();
        if (!previousFiles.isEmpty()) manifest.insert("retiredCrops", QJsonArray::fromStringList(previousFiles));
    }
    if (!applicator && !replacement) {
        for (const auto &key : {"status", "lastAppliedAt", "error"})
            if (previous.contains(key)) manifest.insert(key, previous.value(key));
    }
    result = writeJson(manifest, manifestPath);
    if (!result.success) return OperationResult::failure(result.error, result.message, paths, manifestPath);
    discardUnpublishedFiles.dismiss();

    QList<ScreenCrop> correctedScreens;
    for (const CropArtifact &artifact : artifacts) correctedScreens.append(artifact.screen);
    if (!applicator) return OperationResult::ok(paths, manifestPath);
    OperationResult applyResult = applicator->apply(correctedScreens, paths);
    const QString status = applyResult.success ? QStringLiteral("applied") : QStringLiteral("failed");
    manifest.insert("status", status);
    manifest.insert("lastAppliedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    if (!applyResult.success) manifest.insert("error", applyResult.message);
    const OperationResult manifestResult = writeJson(manifest, manifestPath);
    if (!manifestResult.success) {
        return OperationResult::failure(manifestResult.error, manifestResult.message, paths, manifestPath);
    }
    if (!applyResult.success) {
        return OperationResult::failure(OperationError::Plasma, applyResult.message, paths, manifestPath);
    }
    return OperationResult::ok(paths, manifestPath);
}

QString OutputService::sanitizeFileComponent(const QString &value) {
    QString sanitized = value.trimmed();
    sanitized.replace(QRegularExpression(QStringLiteral(R"([\x00-\x1f<>:"/\\|?*])")),
                      QStringLiteral("_"));
    sanitized.replace(QRegularExpression(QStringLiteral(R"(\s+)")), QStringLiteral(" "));
    while (sanitized.endsWith('.') || sanitized.endsWith(' ')) sanitized.chop(1);
    return sanitized;
}

OperationResult OutputService::validateFileNameTemplate(const QString &fileNameTemplate) {
    QList<CropArtifact> artifacts{
            {{QStringLiteral("DP-1"), 1, QRect(0, 0, 1, 1), QRect(0, 0, 1, 1)},
             QImage(1, 1, QImage::Format_RGB32), QStringLiteral("0123456789abcdef"), {}},
            {{QStringLiteral("HDMI-1"), 2, QRect(1, 0, 1, 1), QRect(1, 0, 1, 1)},
             QImage(1, 1, QImage::Format_RGB32), QStringLiteral("fedcba9876543210"), {}}};
    const QList<OutputFormat> formats(artifacts.size(), OutputFormat::Jpeg);
    QStringList names;
    return expandNames(artifacts, formats, QStringLiteral("wallpaper.jpg"),
                       fileNameTemplate, 0, &names);
}

QString OutputService::collisionPolicyName(CollisionPolicy policy) {
    switch (policy) {
        case CollisionPolicy::Ask: return QStringLiteral("ask");
        case CollisionPolicy::Fail: return QStringLiteral("fail");
        case CollisionPolicy::Replace: return QStringLiteral("replace");
        case CollisionPolicy::Revision: return QStringLiteral("revision");
    }
    return QStringLiteral("ask");
}

bool OutputService::parseCollisionPolicy(const QString &value, CollisionPolicy *policy) {
    if (policy == nullptr) return false;
    const QString normalized = value.toLower();
    if (normalized == QStringLiteral("ask")) *policy = CollisionPolicy::Ask;
    else if (normalized == QStringLiteral("fail")) *policy = CollisionPolicy::Fail;
    else if (normalized == QStringLiteral("replace")) *policy = CollisionPolicy::Replace;
    else if (normalized == QStringLiteral("revision")) *policy = CollisionPolicy::Revision;
    else return false;
    return true;
}

QString OutputService::outputFormatName(OutputFormat format) {
    switch (format) {
        case OutputFormat::Automatic: return QStringLiteral("automatic");
        case OutputFormat::Jpeg: return QStringLiteral("jpeg");
        case OutputFormat::Png: return QStringLiteral("png");
    }
    return QStringLiteral("automatic");
}

bool OutputService::parseOutputFormat(const QString &value, OutputFormat *format) {
    if (format == nullptr) return false;
    const QString normalized = value.toLower();
    if (normalized == QStringLiteral("automatic") || normalized == QStringLiteral("auto"))
        *format = OutputFormat::Automatic;
    else if (normalized == QStringLiteral("jpeg") || normalized == QStringLiteral("jpg"))
        *format = OutputFormat::Jpeg;
    else if (normalized == QStringLiteral("png")) *format = OutputFormat::Png;
    else return false;
    return true;
}

QString DBusPlasmaApplicator::buildScript(const QList<ScreenCrop> &screens,
                                          const QStringList &paths) {
    QJsonArray crops;
    for (int index = 0; index < screens.size(); ++index) {
        const QRect geometry = screens.at(index).desktopGeometry;
        crops.append(QJsonObject{{QStringLiteral("path"), paths.value(index)},
                                 {QStringLiteral("x"), geometry.x()},
                                 {QStringLiteral("y"), geometry.y()},
                                 {QStringLiteral("width"), geometry.width()},
                                 {QStringLiteral("height"), geometry.height()}});
    }
    const QString cropArray = QString::fromUtf8(QJsonDocument(crops).toJson(QJsonDocument::Compact));
    return QStringLiteral(R"(
const crops = %1;
const activeScreens = screenCount;
let applied = 0;
let unmatchedDesktops = 0;
function sameGeometry(crop, geometry) {
    return crop.x === geometry.x && crop.y === geometry.y
        && crop.width === geometry.width && crop.height === geometry.height;
}
const targets = [];
for (const desktop of desktopsForActivity(currentActivity())) {
    // Plasma 6.8 retains screen IDs for inactive desktops. Querying their
    // geometry falls back to the primary screen, creating a false crop match.
    if (desktop.screen < 0 || desktop.screen >= activeScreens) continue;
    const geometry = screenGeometry(desktop.screen);
    const crop = crops.find(candidate => sameGeometry(candidate, geometry));
    if (crop === undefined) {
        unmatchedDesktops++;
        continue;
    }
    targets.push({desktop, crop});
}
// Validate the entire activity before changing any desktop.
const matchedDesktops = targets.length;
const uniqueCrops = new Set(targets.map(target => target.crop)).size;
if (activeScreens === crops.length && unmatchedDesktops === 0
    && matchedDesktops === crops.length && uniqueCrops === crops.length) {
  for (const {desktop, crop} of targets) {
    desktop.wallpaperPlugin = 'org.kde.image';
    desktop.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General'];
    desktop.writeConfig('Image', crop.path);
    applied++;
  }
}
print('WALLPAPER_SPLITTER_RESULT ' + JSON.stringify({applied, expected: crops.length,
    activeScreens, matchedDesktops, uniqueCrops, unmatchedDesktops}));
)").arg(cropArray);
}

OperationResult DBusPlasmaApplicator::apply(const QList<ScreenCrop> &screens,
                                            const QStringList &paths) {
    if (screens.size() != paths.size() || screens.isEmpty()) {
        return OperationResult::failure(OperationError::Arguments,
                                        QObject::tr("The screen and crop counts do not match."));
    }
    QDBusMessage message = QDBusMessage::createMethodCall(
            QStringLiteral("org.kde.plasmashell"), QStringLiteral("/PlasmaShell"),
            QStringLiteral("org.kde.PlasmaShell"), QStringLiteral("evaluateScript"));
    QString script = buildScript(screens, paths);
    if (!previewActivity.isEmpty()) {
        const QString activity = QString::fromUtf8(QJsonDocument(QJsonArray{previewActivity}).toJson(QJsonDocument::Compact));
        script.prepend(QStringLiteral("if (currentActivity() !== (%1)[0]) throw new Error('The active activity changed. Start preview again.');\n").arg(activity));
    }
    message.setArguments({script});
    const QDBusMessage reply = QDBusConnection::sessionBus().call(message);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        return OperationResult::failure(OperationError::Plasma,
                                        QObject::tr("Plasma could not apply the wallpaper: %1")
                                                .arg(reply.errorMessage()));
    }
    const QString output = reply.arguments().isEmpty()
            ? QString() : reply.arguments().constFirst().toString();
    const QRegularExpression resultExpression(
            QStringLiteral(R"(WALLPAPER_SPLITTER_RESULT (\{[^\r\n]+\}))"));
    const QRegularExpressionMatch match = resultExpression.match(output);
    if (!match.hasMatch()) {
        return OperationResult::failure(
                OperationError::Plasma,
                QObject::tr("Plasma did not confirm that the wallpaper was applied."));
    }
    const QJsonObject summary = QJsonDocument::fromJson(match.captured(1).toUtf8()).object();
    const int applied = summary.value(QStringLiteral("applied")).toInt(-1);
    const int expected = summary.value(QStringLiteral("expected")).toInt(-1);
    const int unmatched = summary.value(QStringLiteral("unmatchedDesktops")).toInt(-1);
    if (applied != expected || unmatched != 0) {
        return OperationResult::failure(
                OperationError::Plasma,
                QObject::tr("Plasma applied %1 of %2 crops. Found %3 active screen(s), "
                            "%4 matching desktop(s), %5 distinct crop match(es), "
                            "and %6 desktop(s) with unmatched geometry.")
                        .arg(applied).arg(expected)
                        .arg(summary.value(QStringLiteral("activeScreens")).toInt(-1))
                        .arg(summary.value(QStringLiteral("matchedDesktops")).toInt(-1))
                        .arg(summary.value(QStringLiteral("uniqueCrops")).toInt(-1))
                        .arg(unmatched));
    }
    return OperationResult::ok(paths);
}

OperationResult DBusPlasmaApplicator::wallpaperReferences() {
    // Read live containments first; persisted config also covers stopped activities
    // and disconnected monitors. Keep references even for inactive plugins.
    QDBusMessage message = QDBusMessage::createMethodCall(
            QStringLiteral("org.kde.plasmashell"), QStringLiteral("/PlasmaShell"),
            QStringLiteral("org.kde.PlasmaShell"), QStringLiteral("evaluateScript"));
    message.setArguments({QStringLiteral(R"(
const references = [];
for (const desktop of desktops()) {
    desktop.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General'];
    references.push(desktop.readConfig('Image', ''));
    desktop.currentConfigGroup = ['Wallpaper', 'org.kde.slideshow', 'General'];
    references.push(desktop.readConfig('Image', ''));
    for (const path of desktop.readConfig('SlidePaths', [])) references.push(path);
}
print('WALLPAPER_SPLITTER_REFERENCES ' + JSON.stringify(references));
)")});
    const auto reply = QDBusConnection::sessionBus().call(message);
    const QString output = reply.arguments().isEmpty() ? QString() : reply.arguments().first().toString();
    const auto match = QRegularExpression(
            QStringLiteral(R"(WALLPAPER_SPLITTER_REFERENCES (\[[^\r\n]*\]))")).match(output);
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(match.captured(1).toUtf8(), &parseError);
    if (reply.type() == QDBusMessage::ErrorMessage || !match.hasMatch()
        || parseError.error != QJsonParseError::NoError || !document.isArray())
        return OperationResult::failure(OperationError::Plasma,
            QObject::tr("Could not verify Plasma wallpaper references. The set was not deleted."));
    QStringList paths;
    for (const auto &value : document.array()) {
        if (!value.isString())
            return OperationResult::failure(OperationError::Plasma,
                    QObject::tr("Plasma returned an unknown wallpaper reference."));
        if (!value.toString().isEmpty()) paths.append(value.toString());
    }
    const QString configPath = QStandardPaths::locate(QStandardPaths::GenericConfigLocation,
                                                      "plasma-org.kde.plasma.desktop-appletsrc");
    QFile configFile(configPath);
    if (configPath.isEmpty() || !configFile.open(QIODevice::ReadOnly))
        return OperationResult::failure(OperationError::Plasma,
                QObject::tr("Could not read saved Plasma wallpaper references. The set was not deleted."));
    KConfig config(configPath, KConfig::SimpleConfig);
    const auto collect = [&paths](const auto &self, const KConfigGroup &group) -> void {
        for (const auto &key : group.keyList()) {
            if (key == "Image") paths.append(group.readPathEntry(key, QString()));
            if (key == "SlidePaths") paths.append(group.readPathEntry(key, QStringList()));
        }
        for (const auto &name : group.groupList()) self(self, group.group(name));
    };
    for (const auto &name : config.groupList()) collect(collect, config.group(name));
    return OperationResult::ok(paths);
}

QString DBusPlasmaApplicator::captureScript() {
    // Only Image is changed by buildScript. Other plugin configuration is left intact.
    return QStringLiteral(R"(
const saved = [];
for (const desktop of desktopsForActivity(currentActivity())) {
    if (desktop.screen < 0 || desktop.screen >= screenCount) continue;
    const plugin = desktop.wallpaperPlugin;
    desktop.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General'];
    saved.push({id: desktop.id, plugin, activity: currentActivity(), image: desktop.readConfig('Image', '')});
}
print('WALLPAPER_SPLITTER_SNAPSHOT ' + JSON.stringify(saved));
)");
}

QString DBusPlasmaApplicator::restoreScript(const QJsonArray &snapshot) {
    return QStringLiteral(R"(
const saved = %1;
const all = desktops();
let restored = 0;
for (const entry of saved) {
    const desktop = all.find(candidate => candidate.id === entry.id);
    if (desktop === undefined) continue;
    desktop.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General'];
    desktop.writeConfig('Image', entry.image);
    desktop.wallpaperPlugin = entry.plugin;
    restored++;
}
print('WALLPAPER_SPLITTER_RESTORED ' + restored);
)").arg(QString::fromUtf8(QJsonDocument(snapshot).toJson(QJsonDocument::Compact)));
}

namespace {
OperationResult evaluatePreviewScript(const QString &script, const QString &marker, QString *output) {
    auto message = QDBusMessage::createMethodCall(
            QStringLiteral("org.kde.plasmashell"), QStringLiteral("/PlasmaShell"),
            QStringLiteral("org.kde.PlasmaShell"), QStringLiteral("evaluateScript"));
    message.setArguments({script});
    const auto reply = QDBusConnection::sessionBus().call(message);
    const QString text = reply.arguments().isEmpty() ? QString() : reply.arguments().first().toString();
    const int start = text.indexOf(marker);
    if (reply.type() == QDBusMessage::ErrorMessage || start < 0)
        return OperationResult::failure(OperationError::Plasma,
                QObject::tr("Plasma could not confirm the preview operation. %1").arg(reply.errorMessage()));
    *output = text.mid(start + marker.size()).section('\n', 0, 0).trimmed();
    return OperationResult::ok();
}
}

OperationResult DBusPlasmaApplicator::captureWallpaper(QJsonArray *snapshot) {
    QString output;
    auto result = evaluatePreviewScript(captureScript(), "WALLPAPER_SPLITTER_SNAPSHOT ", &output);
    if (!result.success) return result;
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(output.toUtf8(), &error);
    if (!snapshot || error.error != QJsonParseError::NoError || !document.isArray() || document.array().isEmpty())
        return OperationResult::failure(OperationError::Plasma, QObject::tr("Could not save the previous wallpaper."));
    for (const auto &value : document.array()) {
        const auto entry = value.toObject();
        if (!entry.value("id").isDouble() || !entry.value("plugin").isString()
            || entry.value("plugin").toString().isEmpty() || !entry.value("image").isString()
            || !entry.value("activity").isString() || entry.value("activity").toString().isEmpty())
            return OperationResult::failure(OperationError::Plasma, QObject::tr("Plasma returned invalid wallpaper state."));
    }
    *snapshot = document.array();
    previewActivity = snapshot->first().toObject().value("activity").toString();
    return OperationResult::ok();
}

OperationResult DBusPlasmaApplicator::restoreWallpaper(const QJsonArray &snapshot) {
    QString output;
    auto result = evaluatePreviewScript(restoreScript(snapshot), "WALLPAPER_SPLITTER_RESTORED ", &output);
    if (!result.success) return result;
    bool valid = false;
    if (output.toInt(&valid) != snapshot.size() || !valid)
        return OperationResult::failure(OperationError::Plasma,
                QObject::tr("Some desktops could not be restored. Reconnect any removed monitors and try ending the preview again."));
    previewActivity.clear();
    return OperationResult::ok();
}
