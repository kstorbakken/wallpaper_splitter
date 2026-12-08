#include <KConfig>
#include <KConfigGroup>
#include <QColor>
#include <QComboBox>
#include <QTimer>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <limits>
#include <cmath>
#include <QDialogButtonBox>
#include <QDir>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QImage>
#include <QImageReader>
#include <QGraphicsScene>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QJsonDocument>
#include <QJsonArray>
#include <QHeaderView>
#include "wallpapersetlist.h"
#include <QMenu>
#include <QMessageBox>
#include <QJsonObject>
#include <QJSEngine>
#include <QQuickView>
#include <algorithm>
#include <QSettings>
#include <QSaveFile>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSplitter>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

#include "centeredtextitem.h"
#include "graphicsview.h"
#include "resizableimageitem.h"
#include "screensitem.h"
#include "wallpapersplitter.h"
#include "appsettings.h"
#include "outputservice.h"
#include "settingsdialog.h"
#include "setlibrary.h"
#include "setlibrarydialog.h"
#include "slideshow.h"
#include "monitorlayout.h"
#include "monitorsdialog.h"
#include "batchsplitter.h"
#include "wallpaperpreview.h"

namespace {
class FakePlasmaApplicator final : public PlasmaApplicator {
public:
    explicit FakePlasmaApplicator(bool succeeds) : succeeds(succeeds) {}

    OperationResult apply(const QList<ScreenCrop> &screens,
                          const QStringList &paths) override {
        called = true;
        receivedScreens = screens;
        receivedPaths = paths;
        return succeeds ? OperationResult::ok(paths)
                        : OperationResult::failure(OperationError::Plasma,
                                                   QStringLiteral("simulated failure"));
    }

    OperationResult wallpaperReferences() override { return references; }
    OperationResult captureWallpaper(QJsonArray *snapshot) override {
        ++captures;
        if (!captureSucceeds) return OperationResult::failure(OperationError::Plasma, "capture failed");
        *snapshot = {};
        for (int i = 0; i < desktopCount; ++i) {
            snapshot->append(QJsonObject{{"id", 42 + i}, {"plugin", "org.kde.slideshow"}, {"image", "old.png"}});
        }
        return OperationResult::ok();
    }
    OperationResult restoreWallpaper(const QJsonArray &snapshot) override {
        ++restores;
        restoredState = snapshot;
        return restoreSucceeds ? OperationResult::ok()
            : OperationResult::failure(OperationError::Plasma, "restore failed");
    }
    bool captureSucceeds{true};
    bool restoreSucceeds{true};
    int captures{0};
    int restores{0};
    int desktopCount{1};
    QJsonArray restoredState;
    OperationResult references = OperationResult::failure(OperationError::Plasma, "unavailable");
    bool succeeds;
    bool called{false};
    QList<ScreenCrop> receivedScreens;
    QStringList receivedPaths;
};

QJsonObject currentLockScreenSlide(const KConfigGroup &wallpaper) {
    const QUrl stateUrl(wallpaper.readEntry("LiveState", QString()));
    const QSettings state(stateUrl.toLocalFile(), QSettings::IniFormat);
    return QJsonDocument::fromJson(state.value("CurrentSlide").toString().toUtf8()).object();
}
}

class SplitImageTest : public QObject {
    Q_OBJECT

private slots:
    void batchFolderAndLayoutModes();
    void batchDialogUsesRememberedDefaults();
    void customLibrarySavesWithoutApplying();
    void editorApplyMenuSavesAndAppliesToLockScreen();
    void previewRestoresAndCleansTemporaryFiles();
    void previewHandlesFailuresAndBlocksApply();
    void previewScriptsRestoreDesktopIdentityAndPlugin();
    void preservesRectangleOrderAndPixels();
    void changesPathsWhenCropContentChanges();
    void cropDigestsTrackPaletteAndIgnorePadding();
    void movesTranslatedLayoutInsideSource();
    void resizeStretchesAndKeepsOppositeCorner();
    void resizeKeepsAspectRatioWithShift();
    void resizeStopsAtOppositeCorner();
    void resizeCannotExposeMonitorLayout();
    void screenControlsAcceptMoveAndScaleButtons();
    void middleButtonPansPreview_data();
    void middleButtonPansPreview();
    void emptyStateRemainsCenteredWhenWindowResizes();
    void imageRemainsFullyVisibleAcrossWindowResizes();
    void footerControlsStayGroupedWhenWindowWidens();
    void monitorLabelRemainsCenteredAtDifferentZoomLevels();
    void validatesFilenameTemplates();
    void selectsAutomaticOutputFormats();
    void handlesSetWideExportCollisions();
    void persistsOutputSettings();
    void outputSettingsDialogHasRoomyDefaultSize();
    void migratesLegacySettingsToNeutralNamespace();
    void writesManagedManifestAndRetainsFailures();
    void reusesIdenticalManagedSet();
    void plasmaScriptUsesDesktopGeometry();
    void plasmaScriptValidatesActiveDesktops_data();
    void plasmaScriptValidatesActiveDesktops();
    void commandLineExportsAndRejectsConflicts();
    void libraryReappliesAndPreservesMetadata();
    void libraryRejectsUnsafeDeletion();
    void libraryAppliesLockScreenAcrossDisplays();
    void lockScreenCrossfadesPublishedCrops();
    void libraryHandlesBrokenSets();
    void libraryDialogShowsSets();
    void libraryRecropsFromSource_data();
    void libraryRecropsFromSource();
    void replacingSetHandlesConflictsAndKeepsPreviousFiles();
    void physicalLayoutCompensatesForPixelDensity();
    void physicalMeasurementsHandleRotationAndInvalidData();
    void physicalMeasurementsPersistSeparately();
    void physicalDialogEditsDimensionsAndAlignment();
    void physicalDialogDragsMonitorPositions();
    void physicalDialogSavesAndRestoresLayout();
    void physicalDialogCalibratesAndRestoresWallpaper();
    void physicalLayoutFitsSmallImages();
    void commandLineUsesPhysicalMeasurements();
    void largestLayoutFit_data();
    void largestLayoutFit();
    void largestFitButtonUsesImageEdges();
    void stretchSpansOriginalImageAcrossScreens();
    void commandLineLargestFit();
    void panoramaPreservesProportionsAndContinuity();
    void panoramaActionRestoresOriginalAndSwitchesBack();
    void layoutButtonsToggleBackToLoadedState();
    void panoramaPreviewKeepsThreeMonitorsSeparate();
};


void SplitImageTest::batchDialogUsesRememberedDefaults() {
    const auto previous = AppSettings::load();
    auto preferences = previous;
    preferences.batchLayout = BatchLayout::Stretch;
    preferences.batchToLibrary = true;
    preferences.batchCollisionPolicy = CollisionPolicy::Replace;
    AppSettings::save(preferences);
    WallpaperSplitter splitter;
    int layoutIndex = -1;
    int targetIndex = -1;
    int collisionPolicy = -1;
    bool collisionsDisabled = false;
    QTimer::singleShot(0, &splitter, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        auto *mode = dialog->findChild<QComboBox *>("batchLayout");
        auto *target = dialog->findChild<QComboBox *>("batchDestination");
        auto *collision = dialog->findChild<QComboBox *>("batchCollisionPolicy");
        if (mode && target && collision) {
            layoutIndex = mode->currentIndex();
            targetIndex = target->currentIndex();
            collisionPolicy = collision->currentData().toInt();
            collisionsDisabled = !collision->isEnabled();
        }
        dialog->reject();
    });
    const bool invoked = QMetaObject::invokeMethod(&splitter, "splitFolder", Qt::DirectConnection);
    AppSettings::save(previous);
    QVERIFY(invoked);
    QCOMPARE(layoutIndex, int(BatchLayout::Stretch));
    QCOMPARE(targetIndex, 1);
    QCOMPARE(collisionPolicy, int(CollisionPolicy::Replace));
    QVERIFY(collisionsDisabled);
}

void SplitImageTest::batchFolderAndLayoutModes() {
    QTemporaryDir folder;
    QImage source(40, 40, QImage::Format_RGB32);
    source.fill(Qt::red);
    QVERIFY(source.save(folder.filePath("one.PNG")));
    QVERIFY(source.save(folder.filePath("two.jpg")));
    QDir(folder.path()).mkdir("nested");
    QVERIFY(source.save(folder.filePath("nested/ignored.png")));
    QFile text(folder.filePath("notes.txt"));
    QVERIFY(text.open(QIODevice::WriteOnly));
    text.write("not an image");
    text.close();
    QCOMPARE(BatchSplitter::imagesInFolder(folder.path()).size(), 2);
    const QList<MonitorInfo> monitors{
        {"a", "DP-1", QRect(-20, 0, 20, 10), {}, {}},
        {"b", "DP-2", QRect(0, 0, 20, 10), {}, {}}};
    for (const auto mode : {BatchLayout::Centered, BatchLayout::Stretch, BatchLayout::Panorama}) {
        QImage rendered;
        QList<ScreenCrop> screens;
        QVERIFY(BatchSplitter::prepare(source, monitors, {}, mode, &rendered, &screens).success);
        QCOMPARE(screens.size(), 2);
        QCOMPARE(screens[0].desktopGeometry, monitors[0].desktopGeometry);
        QCOMPARE(screens[0].cropRect.size(), QSize(20, 10));
        QCOMPARE(screens[1].cropRect.x() - screens[0].cropRect.x(), 20);
        QCOMPARE(rendered.size(), mode == BatchLayout::Centered ? QSize(40, 40) : QSize(40, 10));
        if (mode == BatchLayout::Centered) QCOMPARE(screens[0].cropRect.y(), 15);
        QList<CropArtifact> crops;
        QVERIFY(OutputService::createCrops(rendered, screens, &crops).success);
        QCOMPARE(crops[1].image.pixelColor(5, 5), QColor(Qt::red));
    }
    QImage rendered;
    QList<ScreenCrop> screens;
    QVERIFY(!BatchSplitter::prepare({}, monitors, {}, BatchLayout::Centered, &rendered, &screens).success);
    QVERIFY(!BatchSplitter::prepare(source, {}, {}, BatchLayout::Centered, &rendered, &screens).success);
}

void SplitImageTest::customLibrarySavesWithoutApplying() {
    QTemporaryDir folder;
    const auto previous = AppSettings::load();
    auto preferences = previous;
    preferences.libraryDirectory = folder.filePath("custom-library");
    AppSettings::save(preferences);
    QCOMPARE(OutputService::defaultManagedRoot(), preferences.libraryDirectory);
    QImage image(20, 10, QImage::Format_RGB32);
    image.fill(Qt::green);
    const QList<ScreenCrop> screens{{"DP-1", 1, image.rect(), image.rect()}};
    const auto result = OutputService::saveManaged(image, image.size(), screens, "example.jpg", "/example.jpg",
                                                   {}, OutputFormat::Png);
    // Restore settings before any assertion can return from this test.
    const auto sets = SetLibrary().sets();
    AppSettings::save(previous);
    QVERIFY2(result.success, qPrintable(result.message));
    QCOMPARE(sets.size(), 1);
    QCOMPARE(sets[0].manifest.value("status").toString(), "prepared");
    QVERIFY(result.paths[0].endsWith(".png"));
    QVERIFY(result.paths[0].startsWith(preferences.libraryDirectory + '/'));
    QVERIFY(SetLibrary(folder.filePath("other-library")).sets().isEmpty());
}

void SplitImageTest::editorApplyMenuSavesAndAppliesToLockScreen() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto configHome = qgetenv("XDG_CONFIG_HOME");
    const auto dataHome = qgetenv("XDG_DATA_HOME");
    const auto restoreEnvironment = qScopeGuard([&] {
        if (configHome.isNull()) qunsetenv("XDG_CONFIG_HOME");
        else qputenv("XDG_CONFIG_HOME", configHome);
        if (dataHome.isNull()) qunsetenv("XDG_DATA_HOME");
        else qputenv("XDG_DATA_HOME", dataHome);
    });
    QVERIFY(qputenv("XDG_CONFIG_HOME", QFile::encodeName(folder.path())));
    QVERIFY(qputenv("XDG_DATA_HOME", QFile::encodeName(folder.filePath("data"))));

    const auto previous = AppSettings::load();
    const auto restore = qScopeGuard([&] { AppSettings::save(previous); });
    auto preferences = previous;
    preferences.libraryDirectory = folder.filePath("sets");
    preferences.closeAfterApply = true;
    preferences.outputFormat = OutputFormat::Png;
    AppSettings::save(preferences);

    WallpaperSplitter splitter;
    splitter.show();
    auto *apply = splitter.findChild<QPushButton *>("applyButton");
    QVERIFY(apply && apply->menu());
    QVERIFY(!apply->isEnabled());
    QImage image(320, 200, QImage::Format_RGB32);
    image.fill(Qt::cyan);
    splitter.addImage(image);
    QVERIFY(apply->isEnabled());
    auto *menu = apply->menu();
    const auto actions = menu->actions();
    QCOMPARE(actions.size(), 3);
    QCOMPARE(actions.at(0)->text(), "Apply to Desktop");
    QCOMPARE(actions.at(1)->text(), "Apply to Lock Screen");
    QCOMPARE(actions.at(2)->text(), "Save to Library");

    QSignalSpy menuOpened(menu, &QMenu::aboutToShow);
    QTimer::singleShot(0, menu, &QMenu::hide);
    QTest::mouseClick(apply, Qt::LeftButton, Qt::NoModifier, QPoint(5, apply->height() / 2));
    QTRY_COMPARE(menuOpened.size(), 1);
    QTRY_VERIFY(!menu->isVisible());
    QTimer::singleShot(0, menu, &QMenu::hide);
    QTest::keyClick(&splitter, Qt::Key_Return);
    QTRY_COMPARE(menuOpened.size(), 2);
    QTRY_VERIFY(!menu->isVisible());
    SetLibrary library(preferences.libraryDirectory);
    QVERIFY(library.sets().isEmpty());

    QString confirmation;
    QTimer::singleShot(0, &splitter, [&] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            confirmation = message->windowTitle();
            message->accept();
        }
    });
    actions.at(2)->trigger();

    QCOMPARE(confirmation, "Saved to Library");
    QVERIFY(splitter.isVisible());
    const auto sets = library.sets();
    QCOMPARE(sets.size(), 1);
    const auto &set = sets.first();
    QCOMPARE(set.manifest.value("status").toString(), "prepared");
    QVERIFY(!set.manifest.contains("lastAppliedAt"));
    const QImage crop(set.paths.first());
    QCOMPARE(crop.size(), set.screens.first().cropRect.size());
    QCOMPARE(crop.pixelColor(crop.rect().center()), QColor(Qt::cyan));

    image.fill(Qt::blue);
    splitter.addImage(image);
    QString lockError;
    QTimer dismissError;
    dismissError.setSingleShot(true);
    connect(&dismissError, &QTimer::timeout, &splitter, [&] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            lockError = message->text();
            message->accept();
        }
    });
    dismissError.start(0);
    actions.at(1)->trigger();
    QVERIFY2(splitter.result() == QDialog::Accepted, qPrintable(lockError));
    QCOMPARE(library.sets().size(), 2);

    const KConfig config("kscreenlockerrc", KConfig::NoGlobals);
    const auto greeter = config.group("Greeter");
    const auto plugin = greeter.readEntry("WallpaperPlugin", QString());
    QCOMPARE(plugin, "io.github.kstorbakken.wallpaper_splitter.lockscreen");
    const auto wallpaper = greeter.group("Wallpaper").group(plugin).group("General");
    const auto crops = currentLockScreenSlide(wallpaper).value("crops").toArray();
    QCOMPARE(crops.size(), QGuiApplication::screens().size());
    for (const auto &entry : crops) {
        const QImage lockCrop(QUrl(entry.toObject().value("url").toString()).toLocalFile());
        QVERIFY(!lockCrop.isNull());
        QCOMPARE(lockCrop.pixelColor(lockCrop.rect().center()), QColor(Qt::blue));
    }
}

void SplitImageTest::previewRestoresAndCleansTemporaryFiles() {
    QImage image(20, 10, QImage::Format_RGB32);
    image.fill(Qt::blue);
    const QList<ScreenCrop> screens{{"DP-1", 1, image.rect(), image.rect()}};
    FakePlasmaApplicator plasma(true);
    QString path;
    {
        WallpaperPreview preview(plasma);
        const auto result = preview.start(image, screens);
        QVERIFY2(result.success, qPrintable(result.message));
        QVERIFY(preview.active());
        QCOMPARE(plasma.receivedPaths.size(), 1);
        path = plasma.receivedPaths[0];
        QVERIFY(QFileInfo::exists(path));
        QCOMPARE(QImage(path), image);
        QVERIFY(!QFileInfo::exists(QDir(QFileInfo(path).absolutePath()).filePath("manifest.json")));
        QVERIFY(preview.finish().success);
        QVERIFY(!preview.active());
        QCOMPARE(plasma.restoredState[0].toObject().value("plugin").toString(), "org.kde.slideshow");
        QVERIFY(!QFileInfo::exists(path));
        QVERIFY(preview.finish().success);
        QCOMPARE(plasma.restores, 1);
    }
    {
        WallpaperPreview preview(plasma);
        QVERIFY(preview.start(image, screens).success);
        path = plasma.receivedPaths[0];
    }
    QCOMPARE(plasma.restores, 2);
    QVERIFY(!QFileInfo::exists(path));
}

void SplitImageTest::previewHandlesFailuresAndBlocksApply() {
    QTemporaryDir library;
    QImage image(20, 10, QImage::Format_RGB32);
    image.fill(Qt::blue);
    const QList<ScreenCrop> screens{{"DP-1", 1, image.rect(), image.rect()}};
    FakePlasmaApplicator plasma(true);
    {
        plasma.captureSucceeds = false;
        WallpaperPreview preview(plasma);
        QVERIFY(!preview.start(image, screens).success);
        QVERIFY(!plasma.called);
        QVERIFY(!preview.active());
    }
    plasma.captureSucceeds = true;
    {
        plasma.succeeds = false;
        WallpaperPreview preview(plasma);
        QVERIFY(!preview.start(image, screens).success);
        QCOMPARE(plasma.restores, 1);
        QVERIFY(!preview.active());
    }
    plasma.succeeds = true;
    {
        WallpaperPreview preview(plasma);
        QVERIFY(preview.start(image, screens).success);
        FakePlasmaApplicator other(true);
        const auto blocked = OutputService::applyManaged(image, image.size(), screens, "test.png", {}, other, library.path());
        QCOMPARE(blocked.error, OperationError::Collision);
        QVERIFY(!other.called);
        plasma.restoreSucceeds = false;
        QVERIFY(!preview.finish().success);
        QVERIFY(preview.active());
        QVERIFY(QFileInfo::exists(plasma.receivedPaths[0]));
        plasma.restoreSucceeds = true;
        QVERIFY(preview.finish().success);
        QVERIFY(OutputService::applyManaged(image, image.size(), screens, "test.png", {}, other, library.path()).success);
        QVERIFY(other.called);
    }
}

void SplitImageTest::previewScriptsRestoreDesktopIdentityAndPlugin() {
    QJSEngine engine;
    QVERIFY(!engine.evaluate(R"(
var output = '';
var screenCount = 2;
var entries = [
    {id: 8, screen: 1, wallpaperPlugin: 'org.kde.slideshow', image: 'before-right.png'},
    {id: 2, screen: 0, wallpaperPlugin: 'org.kde.image', image: 'before-left.png'},
    {id: 99, screen: -1, wallpaperPlugin: 'other', image: 'inactive.png'}];
for (const desktop of entries) {
    desktop.readConfig = function(key, fallback) { return this.image; };
    desktop.writeConfig = function(key, value) { this.image = value; };
}
function currentActivity() { return 'original'; }
function desktopsForActivity(activity) { return entries; }
function desktops() { return entries.slice().reverse(); }
function print(message) { output = message; }
)").isError());
    auto result = engine.evaluate(DBusPlasmaApplicator::captureScript());
    QVERIFY2(!result.isError(), qPrintable(result.toString()));
    const auto text = engine.globalObject().property("output").toString();
    const auto snapshot = QJsonDocument::fromJson(text.mid(text.indexOf('[')).toUtf8()).array();
    QCOMPARE(snapshot.size(), 2);
    engine.evaluate("entries[0].image = 'preview.png'; entries[1].image = 'preview.png'; entries[0].wallpaperPlugin = 'org.kde.image';");
    result = engine.evaluate(DBusPlasmaApplicator::restoreScript(snapshot));
    QVERIFY2(!result.isError(), qPrintable(result.toString()));
    QCOMPARE(engine.evaluate("entries[0].image").toString(), "before-right.png");
    QCOMPARE(engine.evaluate("entries[0].wallpaperPlugin").toString(), "org.kde.slideshow");
    QCOMPARE(engine.evaluate("entries[1].image").toString(), "before-left.png");
    QCOMPARE(engine.evaluate("entries[2].image").toString(), "inactive.png");
    QCOMPARE(engine.globalObject().property("output").toString(), "WALLPAPER_SPLITTER_RESTORED 2");
}

void SplitImageTest::preservesRectangleOrderAndPixels() {
    QImage source(30, 10, QImage::Format_RGB32);
    source.fill(Qt::black);
    for (int x = 0; x < 10; ++x) {
        for (int y = 0; y < source.height(); ++y) {
            source.setPixelColor(x, y, Qt::red);
            source.setPixelColor(x + 10, y, Qt::green);
            source.setPixelColor(x + 20, y, Qt::blue);
        }
    }

    QTemporaryDir outputDirectory;
    QVERIFY(outputDirectory.isValid());

    // Deliberately request middle, left, right to prove output order follows
    // the supplied screen list rather than geometry sorting.
    const QList<QRect> screens{
            QRect(10, 0, 10, 10),
            QRect(0, 0, 10, 10),
            QRect(20, 0, 10, 10),
    };
    const QStringList paths = WallpaperSplitter::splitImage(
            source, screens, outputDirectory.path(), "example.image.jpg");

    QCOMPARE(paths.size(), 3);
    const QList<QColor> expected{Qt::green, Qt::red, Qt::blue};
    for (int index = 0; index < paths.size(); ++index) {
        const QString fileName = QFileInfo(paths.at(index)).fileName();
        QVERIFY(QRegularExpression(
                QStringLiteral("^example\\.image-%1-[0-9a-f]{16}\\.png$")
                        .arg(index + 1)).match(fileName).hasMatch());
        QCOMPARE(QFileInfo(paths.at(index)).absolutePath(), outputDirectory.path());
        const QImage crop(paths.at(index));
        QCOMPARE(crop.size(), QSize(10, 10));
        QCOMPARE(crop.pixelColor(5, 5), expected.at(index));
    }
}

void SplitImageTest::changesPathsWhenCropContentChanges() {
    QImage firstSource(20, 10, QImage::Format_RGB32);
    firstSource.fill(Qt::red);
    QImage secondSource(20, 10, QImage::Format_RGB32);
    secondSource.fill(Qt::blue);

    QTemporaryDir outputDirectory;
    QVERIFY(outputDirectory.isValid());
    const QList<QRect> screens{QRect(0, 0, 10, 10), QRect(10, 0, 10, 10)};

    const QStringList firstPaths = WallpaperSplitter::splitImage(
            firstSource, screens, outputDirectory.path());
    const QStringList repeatedPaths = WallpaperSplitter::splitImage(
            firstSource, screens, outputDirectory.path());
    const QStringList secondPaths = WallpaperSplitter::splitImage(
            secondSource, screens, outputDirectory.path());

    QCOMPARE(firstPaths, repeatedPaths);
    QCOMPARE(firstPaths.size(), secondPaths.size());
    for (int index = 0; index < firstPaths.size(); ++index) {
        QVERIFY(firstPaths.at(index) != secondPaths.at(index));
        QVERIFY(QFileInfo::exists(firstPaths.at(index)));
        QVERIFY(QFileInfo::exists(secondPaths.at(index)));
    }
}

void SplitImageTest::cropDigestsTrackPaletteAndIgnorePadding() {
    const auto digest = [&](const QImage &image) {
        QList<CropArtifact> crops;
        const QList<ScreenCrop> screens{{"DP-1", 1, image.rect(), image.rect()}};
        const auto result = OutputService::createCrops(image, screens, &crops);
        return result.success ? crops.first().digest : QString();
    };
    QImage indexed(4, 2, QImage::Format_Indexed8);
    indexed.setColorTable({qRgb(255, 0, 0)});
    indexed.fill(0);
    const auto red = digest(indexed);
    QVERIFY(!red.isEmpty());
    QCOMPARE(digest(indexed), red);
    indexed.setColor(0, qRgb(0, 0, 255));
    QVERIFY(digest(indexed) != red);

    // Identical RGB pixels with different unused bytes at the end of each row.
    const uchar first[] = {255, 0, 0, 0, 255, 0, 0, 0};
    const uchar second[] = {255, 0, 0, 255, 255, 0, 0, 255};
    const QImage a(first, 1, 2, 4, QImage::Format_RGB888);
    const QImage b(second, 1, 2, 4, QImage::Format_RGB888);
    QVERIFY(!digest(a).isEmpty());
    QCOMPARE(digest(a), digest(b));
}

void SplitImageTest::movesTranslatedLayoutInsideSource() {
    QImage source(30, 10, QImage::Format_RGB32);
    source.fill(Qt::black);
    for (int x = 0; x < 10; ++x) {
        for (int y = 0; y < source.height(); ++y) {
            source.setPixelColor(x, y, Qt::red);
            source.setPixelColor(x + 10, y, Qt::green);
            source.setPixelColor(x + 20, y, Qt::blue);
        }
    }

    QTemporaryDir outputDirectory;
    QVERIFY(outputDirectory.isValid());

    // The complete layout has the same size as the source but is translated
    // beyond its bottom-right edge, matching the live 5760x1080 failure.
    const QList<QRect> translatedScreens{
            QRect(5, 5, 10, 10),
            QRect(15, 5, 10, 10),
            QRect(25, 5, 10, 10),
    };
    const QStringList paths = WallpaperSplitter::splitImage(
            source, translatedScreens, outputDirectory.path());

    QCOMPARE(paths.size(), 3);
    const QList<QColor> expected{Qt::red, Qt::green, Qt::blue};
    for (int index = 0; index < paths.size(); ++index) {
        const QImage crop(paths.at(index));
        QCOMPARE(crop.size(), QSize(10, 10));
        QCOMPARE(crop.pixelColor(5, 5), expected.at(index));
    }
}

void SplitImageTest::resizeStretchesAndKeepsOppositeCorner() {
    QImage source(100, 50, QImage::Format_RGB32);
    source.fill(Qt::red);
    QGraphicsScene scene;
    auto *image = new ResizableImageItem(source);
    scene.addItem(image);

    const QPointF fixedCorner = image->mapToScene(image->boundingRect().bottomRight());
    image->beginResize(ResizableImageItem::Corner::TopLeft);
    image->resizeTo(QPointF(-100, -25));

    QCOMPARE(image->image().size(), QSize(200, 75));
    QCOMPARE(image->mapToScene(image->boundingRect().bottomRight()), fixedCorner);
}

void SplitImageTest::resizeKeepsAspectRatioWithShift() {
    QImage source(100, 50, QImage::Format_RGB32);
    source.fill(Qt::red);
    QGraphicsScene scene;
    auto *image = new ResizableImageItem(source);
    scene.addItem(image);

    image->beginResize(ResizableImageItem::Corner::TopLeft);
    image->resizeTo(QPointF(-100, -25), true);

    QCOMPARE(image->image().size(), QSize(200, 100));
}

void SplitImageTest::resizeStopsAtOppositeCorner() {
    QImage source(100, 50, QImage::Format_RGB32);
    source.fill(Qt::red);
    QGraphicsScene scene;
    auto *image = new ResizableImageItem(source);
    scene.addItem(image);

    const QPointF fixedCorner = image->mapToScene(image->boundingRect().bottomRight());
    image->beginResize(ResizableImageItem::Corner::TopLeft);
    image->resizeTo(fixedCorner + QPointF(50, 25));

    QCOMPARE(image->image().size(), QSize(1, 1));
    QCOMPARE(image->mapToScene(image->boundingRect().bottomRight()), fixedCorner);
}

void SplitImageTest::resizeCannotExposeMonitorLayout() {
    QImage source(100, 50, QImage::Format_RGB32);
    source.fill(Qt::red);
    QGraphicsScene scene;
    auto *image = new ResizableImageItem(source);
    scene.addItem(image);
    auto *screens = new ScreensItem(image);
    image->setScreenGroup(screens);

    const QSize requiredSize = screens->mapRectToParent(screens->layoutBounds()).size().toSize();
    image->beginResize(ResizableImageItem::Corner::TopLeft);
    image->resizeTo(image->mapToScene(image->boundingRect().bottomRight()));

    QVERIFY(image->image().width() >= requiredSize.width());
    QVERIFY(image->image().height() >= requiredSize.height());
    QVERIFY(image->boundingRect().contains(screens->mapRectToParent(screens->layoutBounds())));
}

void SplitImageTest::screenControlsAcceptMoveAndScaleButtons() {
    QImage source(100, 50, QImage::Format_RGB32);
    QGraphicsScene scene;
    auto *image = new ResizableImageItem(source);
    scene.addItem(image);
    auto *screens = new ScreensItem(image);

    QVERIFY(screens->acceptedMouseButtons().testFlag(Qt::LeftButton));
    QVERIFY(screens->acceptedMouseButtons().testFlag(Qt::RightButton));
}

void SplitImageTest::middleButtonPansPreview_data() {
    QTest::addColumn<qreal>("zoom");
    QTest::newRow("zoomed-out") << qreal(0.5);
    QTest::newRow("native") << qreal(1);
    QTest::newRow("zoomed-in") << qreal(2);
}

void SplitImageTest::middleButtonPansPreview() {
    QFETCH(qreal, zoom);
    QGraphicsScene scene;
    // A translated scene catches accidental use of scene coordinates as deltas.
    auto *item = scene.addRect(QRectF(-2000, -1000, 4000, 3000));
    item->setFlag(QGraphicsItem::ItemIsMovable);
    GraphicsView view;
    view.setScene(&scene);
    view.resize(400, 300);
    view.scale(zoom, zoom);
    view.show();
    QApplication::processEvents();
    view.centerOn(100, 200);

    QWidget *viewport = view.viewport();
    const QPoint start = viewport->rect().center();
    const QPointF scenePoint = view.mapToScene(start);
    const auto originalTransform = view.transform();
    const auto originalAnchor = view.transformationAnchor();
    const auto originalCursor = view.cursor().shape();
    auto move = [&](const QPoint &position, Qt::MouseButtons buttons) {
        QMouseEvent event(QEvent::MouseMove, QPointF(position),
                          QPointF(viewport->mapToGlobal(position)),
                          Qt::NoButton, buttons, Qt::NoModifier);
        QApplication::sendEvent(viewport, &event);
    };

    QTest::mousePress(viewport, Qt::MiddleButton, Qt::NoModifier, start);
    QCOMPARE(view.cursor().shape(), Qt::ClosedHandCursor);
    const QPoint first = start + QPoint(35, -20);
    move(first, Qt::MiddleButton);
    QCOMPARE(view.mapFromScene(scenePoint), first);
    const QPoint second = first + QPoint(-10, 30);
    move(second, Qt::MiddleButton);
    QCOMPARE(view.mapFromScene(scenePoint), second);
    QCOMPARE(item->pos(), QPointF());
    QCOMPARE(view.transform(), originalTransform);
    QCOMPARE(view.transformationAnchor(), originalAnchor);

    // Hitting the scene edge must not create a dead zone when reversing.
    view.horizontalScrollBar()->setValue(view.horizontalScrollBar()->minimum());
    move(second + QPoint(10, 0), Qt::MiddleButton);
    QCOMPARE(view.horizontalScrollBar()->value(), view.horizontalScrollBar()->minimum());
    move(second + QPoint(5, 0), Qt::MiddleButton);
    QCOMPARE(view.horizontalScrollBar()->value(), view.horizontalScrollBar()->minimum() + 5);

    QTest::mouseRelease(viewport, Qt::MiddleButton, Qt::NoModifier, second + QPoint(5, 0));
    QCOMPARE(view.cursor().shape(), originalCursor);
    const QPointF centerAfterRelease = view.mapToScene(start);
    move(start, Qt::NoButton);
    QCOMPARE(view.mapToScene(start), centerAfterRelease);
}

void SplitImageTest::emptyStateRemainsCenteredWhenWindowResizes() {
    WallpaperSplitter splitter;
    splitter.resize(400, 300);
    splitter.show();
    QApplication::processEvents();

    auto *view = splitter.findChild<QGraphicsView *>();
    QVERIFY(view != nullptr);
    auto *label = qgraphicsitem_cast<QGraphicsTextItem *>(view->scene()->items().constFirst());
    QVERIFY(label != nullptr);

    splitter.resize(800, 600);
    QApplication::processEvents();

    const QPoint labelCenter = view->mapFromScene(label->sceneBoundingRect().center());
    const QPoint viewportCenter = view->viewport()->rect().center();
    QVERIFY(qAbs(labelCenter.x() - viewportCenter.x()) <= 1);
    QVERIFY(qAbs(labelCenter.y() - viewportCenter.y()) <= 1);
}

void SplitImageTest::imageRemainsFullyVisibleAcrossWindowResizes() {
    WallpaperSplitter splitter;
    QImage image(1920, 1200, QImage::Format_RGB32);
    image.fill(Qt::black);
    splitter.addImage(image);
    splitter.show();

    auto *view = splitter.findChild<QGraphicsView *>();
    QVERIFY(view != nullptr);

    const QList<QSize> windowSizes{
            QSize(420, 340), QSize(530, 417), QSize(650, 480), QSize(900, 650)};
    for (const QSize &windowSize : windowSizes) {
        splitter.resize(windowSize);
        QApplication::processEvents();

        QVERIFY(!view->horizontalScrollBar()->isVisible());
        QVERIFY(!view->verticalScrollBar()->isVisible());

        const QRect mappedSceneBounds =
                view->mapFromScene(view->scene()->itemsBoundingRect()).boundingRect();
        const QRect viewportBounds = view->viewport()->rect().adjusted(-1, -1, 1, 1);
        QVERIFY2(viewportBounds.contains(mappedSceneBounds),
                 qPrintable(QStringLiteral("Scene %1,%2 %3x%4 is outside viewport %5x%6 at window %7x%8")
                                    .arg(mappedSceneBounds.x())
                                    .arg(mappedSceneBounds.y())
                                    .arg(mappedSceneBounds.width())
                                    .arg(mappedSceneBounds.height())
                                    .arg(view->viewport()->width())
                                    .arg(view->viewport()->height())
                                    .arg(windowSize.width())
                                    .arg(windowSize.height())));
    }
}

void SplitImageTest::footerControlsStayGroupedWhenWindowWidens() {
    WallpaperSplitter splitter;
    splitter.resize(1200, 700);
    splitter.show();
    QApplication::processEvents();

    auto *openBox = splitter.findChild<QDialogButtonBox *>(QStringLiteral("buttonBoxOpen"));
    auto *settings = splitter.findChild<QPushButton *>(QStringLiteral("settingsButton"));
    auto *apply = splitter.findChild<QPushButton *>(QStringLiteral("applyButton"));
    QVERIFY(openBox != nullptr);
    QVERIFY(settings != nullptr);
    QVERIFY(apply != nullptr);

    const auto *openButton = openBox->button(QDialogButtonBox::Open);
    QVERIFY(openButton != nullptr);
    QVERIFY(openBox->width() <= openBox->sizeHint().width());
    auto *library = splitter.findChild<QPushButton *>(QStringLiteral("libraryButton"));

    auto *view = splitter.findChild<QGraphicsView *>();
    auto *exportButton = splitter.findChild<QPushButton *>(QStringLiteral("exportButton"));
    QVERIFY(library && view && exportButton);
    QVERIFY(library->geometry().left() - openBox->geometry().right() <= 12);
    QVERIFY(settings->geometry().left() - library->geometry().right() <= 12);
    QVERIFY(openBox->geometry().top() > view->geometry().bottom());
    QVERIFY(apply->geometry().top() > view->geometry().bottom());
    QVERIFY(exportButton->geometry().right() < apply->geometry().left());
    QVERIFY(apply->geometry().left() - exportButton->geometry().right() <= 12);
    QVERIFY(settings->menu() != nullptr);
    QVERIFY(apply->menu() != nullptr);
    QVERIFY(apply->isDefault());
    QVERIFY(openButton->geometry().left() <= 1);
    QVERIFY(splitter.width() - apply->geometry().right() <= 20);
}

void SplitImageTest::monitorLabelRemainsCenteredAtDifferentZoomLevels() {
    QGraphicsScene scene;
    auto *group = new QGraphicsItemGroup();
    scene.addItem(group);
    auto *screen = new QGraphicsRectItem(QRectF(0, 0, 1920, 1080));
    group->addToGroup(screen);
    auto *label = new CenteredTextItem(QStringLiteral("PHL 241E1"),
                                       screen->rect().center());
    label->setDefaultTextColor(Qt::black);
    group->addToGroup(label);

    QGraphicsView view(&scene);
    view.setBackgroundBrush(Qt::white);
    view.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view.show();

    for (const QSize &viewSize : {QSize(400, 260), QSize(600, 400), QSize(1000, 700)}) {
        view.resize(viewSize);
        view.fitInView(screen->sceneBoundingRect(), Qt::KeepAspectRatio);
        QApplication::processEvents();

        const QRectF screenInView = screen->deviceTransform(view.viewportTransform())
                                           .mapRect(screen->boundingRect());
        const QRectF labelInView = label->deviceTransform(view.viewportTransform())
                                          .mapRect(label->boundingRect());
        QVERIFY(qAbs(screenInView.center().x() - labelInView.center().x()) <= 1.0);
        QVERIFY(qAbs(screenInView.center().y() - labelInView.center().y()) <= 1.0);

        QImage rendered(view.viewport()->size(), QImage::Format_RGB32);
        rendered.fill(Qt::white);
        QPainter painter(&rendered);
        view.viewport()->render(&painter);
        painter.end();

        const QRect sample = labelInView.toAlignedRect().intersected(rendered.rect());
        int firstTextRow = sample.bottom();
        int lastTextRow = sample.top();
        for (int y = sample.top(); y <= sample.bottom(); ++y) {
            for (int x = sample.left(); x <= sample.right(); ++x) {
                if (qGray(rendered.pixel(x, y)) < 128) {
                    firstTextRow = qMin(firstTextRow, y);
                    lastTextRow = qMax(lastTextRow, y);
                }
            }
        }
        QVERIFY2(lastTextRow - firstTextRow >= 6,
                 "The monitor label was clipped vertically");
    }
}

void SplitImageTest::validatesFilenameTemplates() {
    QVERIFY(OutputService::validateFileNameTemplate(
            QStringLiteral("{source}-{screen}-{number}-{revision}-{digest}")).success);
    QCOMPARE(OutputService::sanitizeFileComponent(QStringLiteral("DP/1:*?")),
             QStringLiteral("DP_1___"));
    QVERIFY(!OutputService::validateFileNameTemplate(QString()).success);
    QVERIFY(!OutputService::validateFileNameTemplate(QStringLiteral("../{source}")).success);
    QVERIFY(!OutputService::validateFileNameTemplate(QStringLiteral("{unknown}-{number}")).success);
    QVERIFY(!OutputService::validateFileNameTemplate(QStringLiteral("{source}")).success);
}

void SplitImageTest::selectsAutomaticOutputFormats() {
    QTemporaryDir output;
    QVERIFY(output.isValid());
    const QList<ScreenCrop> screen{{"screen", 1, QRect(0, 0, 20, 10), QRect(0, 0, 20, 10)}};
    ExportOptions options{output.path(), "opaque", CollisionPolicy::Fail};

    QImage opaque(20, 10, QImage::Format_RGB32);
    opaque.fill(Qt::blue);
    auto result = OutputService::exportCrops(opaque, screen, "source.jpg", options);
    QVERIFY2(result.success, qPrintable(result.message));
    QVERIFY(result.paths.first().endsWith(".jpg"));
    QCOMPARE(QImageReader(result.paths.first()).format().toLower(), QByteArray("jpeg"));

    options.fileNameTemplate = "opaque-png";
    result = OutputService::exportCrops(opaque, screen, "source.PNG", options);
    QVERIFY2(result.success, qPrintable(result.message));
    QCOMPARE(QImageReader(result.paths.first()).format().toLower(), QByteArray("png"));
    QCOMPARE(QImage(result.paths.first()).pixelColor(1, 1), QColor(Qt::blue));

    QImage transparent(20, 10, QImage::Format_ARGB32);
    transparent.fill(Qt::transparent);
    options.fileNameTemplate = "transparent";
    result = OutputService::exportCrops(transparent, screen, "source.webp", options);
    QVERIFY2(result.success, qPrintable(result.message));
    QVERIFY(result.paths.first().endsWith(".png"));
    QCOMPARE(QImageReader(result.paths.first()).format().toLower(), QByteArray("png"));
    QCOMPARE(QImage(result.paths.first()).pixelColor(1, 1).alpha(), 0);

    options.fileNameTemplate = "lossless";
    options.format = OutputFormat::Png;
    result = OutputService::exportCrops(opaque, screen, "source.jpg", options);
    QVERIFY2(result.success, qPrintable(result.message));
    QVERIFY(result.paths.first().endsWith(".png"));
    QCOMPARE(QImage(result.paths.first()).pixelColor(1, 1), QColor(Qt::blue));
}

void SplitImageTest::handlesSetWideExportCollisions() {
    QImage source(20, 10, QImage::Format_RGB32);
    source.fill(Qt::blue);
    const QList<ScreenCrop> screens{
            {QStringLiteral("DP-1"), 1, QRect(0, 0, 10, 10), QRect(0, 0, 10, 10)},
            {QStringLiteral("HDMI-1"), 2, QRect(10, 0, 10, 10), QRect(10, 0, 10, 10)}};
    QTemporaryDir output;
    QVERIFY(output.isValid());
    ExportOptions options{output.path(), QStringLiteral("{source}-{number}"),
                          CollisionPolicy::Fail};

    OperationResult result = OutputService::exportCrops(source, screens,
                                                        QStringLiteral("lake.jpg"), options);
    QVERIFY2(result.success, qPrintable(result.message));
    QCOMPARE(QFileInfo(result.paths.at(0)).fileName(), QStringLiteral("lake-1.jpg"));
    result = OutputService::exportCrops(source, screens, QStringLiteral("lake.jpg"), options);
    QCOMPARE(result.error, OperationError::Collision);
    options.collisionPolicy = CollisionPolicy::Ask;
    result = OutputService::exportCrops(source, screens, QStringLiteral("lake.jpg"), options);
    QCOMPARE(result.error, OperationError::Collision);

    options.collisionPolicy = CollisionPolicy::Replace;
    QVERIFY(OutputService::exportCrops(source, screens, QStringLiteral("lake.jpg"), options).success);
    QFile unrelated(output.filePath(QStringLiteral("notes.txt")));
    QVERIFY(unrelated.open(QIODevice::WriteOnly));
    unrelated.write("keep");
    unrelated.close();

    options.collisionPolicy = CollisionPolicy::Revision;
    result = OutputService::exportCrops(source, screens, QStringLiteral("lake.jpg"), options);
    QVERIFY2(result.success, qPrintable(result.message));
    QCOMPARE(QFileInfo(result.paths.at(0)).fileName(), QStringLiteral("lake-1-r2.jpg"));
    QVERIFY(QFileInfo::exists(output.filePath(QStringLiteral("notes.txt"))));

    options.fileNameTemplate = QStringLiteral("{source}{revision}-{number}");
    result = OutputService::exportCrops(source, screens, QStringLiteral("lake.jpg"), options);
    QVERIFY2(result.success, qPrintable(result.message));
    QCOMPARE(QFileInfo(result.paths.at(0)).fileName(), QStringLiteral("lake-r2-1.jpg"));
}

void SplitImageTest::persistsOutputSettings() {
    QTemporaryDir settingsDirectory;
    QVERIFY(settingsDirectory.isValid());
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope,
                       settingsDirectory.path());
    AppSettings::reset();
    const UserPreferences defaults = AppSettings::load();
    QVERIFY(defaults.closeAfterApply);
    QCOMPARE(defaults.fileNameTemplate, QStringLiteral("{source}-{number}"));
    QCOMPARE(defaults.collisionPolicy, CollisionPolicy::Ask);
    QCOMPARE(defaults.outputFormat, OutputFormat::Automatic);
    QCOMPARE(defaults.jpegQuality, 90);
    QCOMPARE(defaults.previewSeconds, 15);
    QCOMPARE(defaults.batchLayout, BatchLayout::Centered);
    QVERIFY(!defaults.batchToLibrary);
    QCOMPARE(defaults.batchCollisionPolicy, CollisionPolicy::Revision);
    const UserPreferences original = AppSettings::load();
    UserPreferences expected;
    expected.closeAfterApply = false;
    expected.inputDirectory = QStringLiteral("/tmp/input-wallpapers");
    expected.exportDirectory = QStringLiteral("/tmp/export-wallpapers");
    expected.libraryDirectory = QStringLiteral("/tmp/custom-wallpaper-library");
    expected.previewSeconds = 42;
    expected.batchLayout = BatchLayout::Panorama;
    expected.batchToLibrary = true;
    expected.batchCollisionPolicy = CollisionPolicy::Fail;
    expected.fileNameTemplate = QStringLiteral("{screen}-{number}{revision}");
    expected.collisionPolicy = CollisionPolicy::Revision;
    expected.outputFormat = OutputFormat::Png;
    expected.jpegQuality = 91;
    AppSettings::save(expected);

    const UserPreferences actual = AppSettings::load();
    QVERIFY(!actual.closeAfterApply);
    QCOMPARE(actual.inputDirectory, expected.inputDirectory);
    QCOMPARE(actual.exportDirectory, expected.exportDirectory);
    QCOMPARE(actual.libraryDirectory, expected.libraryDirectory);
    QCOMPARE(actual.previewSeconds, 42);
    QCOMPARE(actual.batchLayout, BatchLayout::Panorama);
    QVERIFY(actual.batchToLibrary);
    QCOMPARE(actual.batchCollisionPolicy, CollisionPolicy::Fail);
    SettingsDialog dialog(actual);
    QCOMPARE(dialog.preferences().batchLayout, actual.batchLayout);
    QCOMPARE(dialog.preferences().batchToLibrary, actual.batchToLibrary);
    QCOMPARE(dialog.preferences().batchCollisionPolicy, actual.batchCollisionPolicy);
    QCOMPARE(dialog.preferences().previewSeconds, 42);
    QCOMPARE(actual.fileNameTemplate, expected.fileNameTemplate);
    QCOMPARE(actual.collisionPolicy, expected.collisionPolicy);
    QCOMPARE(actual.outputFormat, expected.outputFormat);
    QCOMPARE(actual.jpegQuality, expected.jpegQuality);
    AppSettings::reset();
    QVERIFY(AppSettings::load().closeAfterApply);
    QCOMPARE(AppSettings::load().batchLayout, BatchLayout::Centered);
    QVERIFY(!AppSettings::load().batchToLibrary);
    QCOMPARE(AppSettings::load().batchCollisionPolicy, CollisionPolicy::Revision);
    AppSettings::save(original);
}

void SplitImageTest::outputSettingsDialogHasRoomyDefaultSize() {
    SettingsDialog dialog(UserPreferences{});
    QCOMPARE(dialog.size(), QSize(650, 430));
    QCOMPARE(dialog.minimumSize(), QSize(560, 360));
}

void SplitImageTest::migratesLegacySettingsToNeutralNamespace() {
    QTemporaryDir settingsDirectory;
    QVERIFY(settingsDirectory.isValid());
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope,
                       settingsDirectory.path());

    QSettings current(QSettings::NativeFormat, QSettings::UserScope,
                      QStringLiteral("wallpaper-splitter"), QStringLiteral("settings"));
    current.clear();
    QSettings legacy(QSettings::NativeFormat, QSettings::UserScope,
                     QStringLiteral("kstorbakken"), QStringLiteral("Wallpaper Splitter"));
    legacy.clear();
    legacy.setValue(QStringLiteral("folders/input"), QStringLiteral("/legacy/input"));
    legacy.setValue(QStringLiteral("folders/export"), QStringLiteral("/legacy/export"));
    legacy.setValue(QStringLiteral("output/fileNameTemplate"), QStringLiteral("{screen}-{number}"));
    legacy.setValue(QStringLiteral("output/collisionPolicy"), QStringLiteral("revision"));
    legacy.sync();

    const UserPreferences migrated = AppSettings::load();
    QCOMPARE(migrated.inputDirectory, QStringLiteral("/legacy/input"));
    QCOMPARE(migrated.exportDirectory, QStringLiteral("/legacy/export"));
    QCOMPARE(migrated.fileNameTemplate, QStringLiteral("{screen}-{number}"));
    QCOMPARE(migrated.collisionPolicy, CollisionPolicy::Revision);
    QVERIFY(current.fileName().endsWith(QStringLiteral("wallpaper-splitter/settings.conf")));

    AppSettings::reset();
    legacy.clear();
}

void SplitImageTest::writesManagedManifestAndRetainsFailures() {
    QImage source(20, 10, QImage::Format_RGB32);
    source.fill(Qt::green);
    const QList<ScreenCrop> screens{
            {QStringLiteral("DP-1"), 1, QRect(-10, 0, 10, 10), QRect(0, 0, 10, 10)},
            {QStringLiteral("HDMI-1"), 2, QRect(0, 0, 10, 10), QRect(10, 0, 10, 10)}};
    QTemporaryDir managedRoot;
    QVERIFY(managedRoot.isValid());

    FakePlasmaApplicator success(true);
    OperationResult result = OutputService::applyManaged(
            source, source.size(), screens, QStringLiteral("forest.jpg"),
            QStringLiteral("/pictures/forest.jpg"), success, managedRoot.path());
    QVERIFY2(result.success, qPrintable(result.message));
    QVERIFY(success.called);
    QVERIFY(result.paths.at(0).endsWith(QStringLiteral(".jpg")));
    QVERIFY(QFileInfo::exists(result.manifestPath));
    QFile manifestFile(result.manifestPath);
    QVERIFY(manifestFile.open(QIODevice::ReadOnly));
    QJsonObject manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    QCOMPARE(manifest.value(QStringLiteral("schemaVersion")).toInt(), 1);
    QCOMPARE(manifest.value(QStringLiteral("status")).toString(), QStringLiteral("applied"));
    QCOMPARE(manifest.value(QStringLiteral("sourcePath")).toString(),
             QStringLiteral("/pictures/forest.jpg"));
    QCOMPARE(manifest.value(QStringLiteral("crops")).toArray().size(), 2);
    manifestFile.close();

    FakePlasmaApplicator failure(false);
    result = OutputService::applyManaged(
            source, source.size(), screens, QStringLiteral("forest.jpg"), {}, failure,
            managedRoot.path());
    QVERIFY(!result.success);
    QCOMPARE(result.error, OperationError::Plasma);
    QVERIFY(QFileInfo::exists(result.manifestPath));
    manifestFile.setFileName(result.manifestPath);
    QVERIFY(manifestFile.open(QIODevice::ReadOnly));
    manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    QCOMPARE(manifest.value(QStringLiteral("status")).toString(), QStringLiteral("failed"));
    QCOMPARE(manifest.value(QStringLiteral("error")).toString(),
             QStringLiteral("simulated failure"));
    for (const QString &path : result.paths) QVERIFY(QFileInfo::exists(path));
}

void SplitImageTest::reusesIdenticalManagedSet() {
    QImage source(20, 10, QImage::Format_RGB32);
    source.fill(Qt::green);
    const QList<ScreenCrop> screens{
            {QStringLiteral("DP-1"), 1, QRect(-10, 0, 10, 10), QRect(0, 0, 10, 10)},
            {QStringLiteral("HDMI-1"), 2, QRect(0, 0, 10, 10), QRect(10, 0, 10, 10)}};
    QTemporaryDir managedRoot;
    QVERIFY(managedRoot.isValid());

    FakePlasmaApplicator applicator(true);
    const OperationResult first = OutputService::applyManaged(
            source, source.size(), screens, QStringLiteral("forest.jpg"),
            QStringLiteral("/pictures/forest.jpg"), applicator, managedRoot.path());
    QVERIFY2(first.success, qPrintable(first.message));
    QFile originalCrop(first.paths.first());
    QVERIFY(originalCrop.open(QIODevice::ReadOnly));
    const QByteArray originalBytes = originalCrop.readAll();
    originalCrop.close();
    const auto saved = OutputService::saveManaged(source, source.size(), screens, "forest.jpg", {},
                                                 managedRoot.path(), OutputFormat::Jpeg, 1);
    QVERIFY2(saved.success, qPrintable(saved.message));
    QCOMPARE(saved.paths, first.paths);
    QVERIFY(originalCrop.open(QIODevice::ReadOnly));
    QCOMPARE(originalCrop.readAll(), originalBytes);
    originalCrop.close();
    const OperationResult repeated = OutputService::applyManaged(
            source, source.size(), screens, QStringLiteral("forest.jpg"),
            QStringLiteral("/pictures/forest.jpg"), applicator, managedRoot.path());
    QVERIFY2(repeated.success, qPrintable(repeated.message));

    QCOMPARE(repeated.manifestPath, first.manifestPath);
    QCOMPARE(repeated.paths, first.paths);
    QCOMPARE(QDir(managedRoot.path()).entryList(
                     QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);

    source.fill(Qt::blue);
    const OperationResult changed = OutputService::applyManaged(
            source, source.size(), screens, QStringLiteral("forest.png"),
            QStringLiteral("/pictures/forest.png"), applicator, managedRoot.path());
    QVERIFY2(changed.success, qPrintable(changed.message));
    QVERIFY(changed.manifestPath != first.manifestPath);
    QCOMPARE(QDir(managedRoot.path()).entryList(
                     QDir::Dirs | QDir::NoDotAndDotDot).size(), 2);
}

void SplitImageTest::plasmaScriptUsesDesktopGeometry() {
    const QList<ScreenCrop> screens{
            {QStringLiteral("DP-1"), 1, QRect(-1920, 0, 1920, 1080), QRect(0, 0, 1, 1)},
            {QStringLiteral("HDMI-1"), 2, QRect(0, -200, 2560, 1440), QRect(1, 0, 1, 1)}};
    const QString script = DBusPlasmaApplicator::buildScript(
            screens, {QStringLiteral("/tmp/left.png"), QStringLiteral("/tmp/right.png")});
    QVERIFY(script.contains(QStringLiteral("\"x\":-1920")));
    QVERIFY(script.contains(QStringLiteral("\"y\":-200")));
    QVERIFY(script.contains(QStringLiteral("sameGeometry")));
    QVERIFY(script.contains(QStringLiteral("/tmp/right.png")));
    QVERIFY(script.contains(QStringLiteral("WALLPAPER_SPLITTER_RESULT")));
}

void SplitImageTest::plasmaScriptValidatesActiveDesktops_data() {
    QTest::addColumn<QList<int>>("desktopScreens");
    QTest::addColumn<int>("activeScreens");
    QTest::addColumn<bool>("geometryMismatch");
    QTest::addColumn<int>("expectedApplied");

    QTest::newRow("active-desktops") << QList<int>{1, 0, 2} << 3 << false << 3;
    QTest::newRow("plasma-6.8-disabled-fourth-output")
            << QList<int>{1, 3, 0, 2} << 3 << false << 3;
    QTest::newRow("legacy-inactive-desktop") << QList<int>{1, -1, 0, 2} << 3 << false << 3;
    QTest::newRow("missing-desktop") << QList<int>{1, 0} << 3 << false << 0;
    QTest::newRow("no-desktops") << QList<int>{} << 3 << false << 0;
    QTest::newRow("duplicate-active-desktop") << QList<int>{1, 0, 0, 2} << 3 << false << 0;
    QTest::newRow("unmatched-geometry") << QList<int>{1, 0, 2} << 3 << true << 0;
    QTest::newRow("new-output-without-crop-or-desktop")
            << QList<int>{1, 0, 2} << 4 << false << 0;
}

void SplitImageTest::plasmaScriptValidatesActiveDesktops() {
    QFETCH(QList<int>, desktopScreens);
    QFETCH(int, activeScreens);
    QFETCH(bool, geometryMismatch);
    QFETCH(int, expectedApplied);

    // The user's Plasma IDs/geometry, deliberately in a different order
    // from both the crop list and desktop enumeration.
    const QList<ScreenCrop> screens{
        {"DP-3", 1, QRect(3840, 0, 1920, 1080), {}},
        {"HDMI-A-1", 2, QRect(0, 0, 1920, 1080), {}},
        {"DP-1", 3, QRect(1920, 0, 1920, 1080), {}}};
    const QStringList paths{"/tmp/right.png", "/tmp/left.png", "/tmp/middle.png"};
    const QList<int> desktopIds{189, 298, 352, 353};
    QJsonArray desktops;
    for (int i = 0; i < desktopScreens.size(); ++i)
        desktops.append(QJsonObject{{"id", desktopIds[i]}, {"screen", desktopScreens[i]}});

    QJSEngine engine;
    engine.globalObject().setProperty("screenCount", activeScreens);
    engine.globalObject().setProperty("geometryMismatch", geometryMismatch);
    const auto setup = engine.evaluate(QStringLiteral(R"(
var writes = [];
var geometryQueries = [];
var output = "";
var desktopList = %1;
for (var desktop of desktopList) {
    desktop.wallpaperPlugin = "original.plugin";
    desktop.currentConfigGroup = ["Original"];
    desktop.writeConfig = function(key, value) {
        writes.push({id: this.id, key: key, path: value,
                     plugin: this.wallpaperPlugin, group: this.currentConfigGroup});
    };
}
function currentActivity() { return "current"; }
function desktopsForActivity(activity) {
    if (activity !== "current") throw new Error("Wrong activity");
    return desktopList;
}
function screenGeometry(screen) {
    geometryQueries.push(screen);
    // Reproduce Plasma's fallback to primary geometry for an absent screen.
    var x = screen === 1 ? 0 : screen === 2 ? 3840 : 1920;
    return {x: x, y: geometryMismatch && screen === 2 ? 100 : 0,
            width: 1920, height: 1080};
}
function print(message) { output += message; }
)").arg(QString::fromUtf8(QJsonDocument(desktops).toJson(QJsonDocument::Compact))));
    QVERIFY2(!setup.isError(), qPrintable(setup.toString()));

    const auto result = engine.evaluate(DBusPlasmaApplicator::buildScript(screens, paths));
    QVERIFY2(!result.isError(), qPrintable(result.toString()));
    const auto writes = engine.globalObject().property("writes");
    QCOMPARE(writes.property("length").toInt(), expectedApplied);
    const QString output = engine.globalObject().property("output").toString();
    QVERIFY(output.startsWith("WALLPAPER_SPLITTER_RESULT "));
    const auto summary = QJsonDocument::fromJson(output.mid(output.indexOf('{')).toUtf8()).object();
    QCOMPARE(summary.value("applied").toInt(-1), expectedApplied);
    QCOMPARE(summary.value("expected").toInt(-1), 3);
    QCOMPARE(summary.value("activeScreens").toInt(-1), activeScreens);
    const int validDesktops = std::count_if(desktopScreens.cbegin(), desktopScreens.cend(),
        [activeScreens](int screen) { return screen >= 0 && screen < activeScreens; });
    QCOMPARE(summary.value("matchedDesktops").toInt(-1), validDesktops - int(geometryMismatch));
    QCOMPARE(summary.value("unmatchedDesktops").toInt(-1), int(geometryMismatch));
    const int expectedUnique = desktopScreens.isEmpty() ? 0
            : (geometryMismatch || desktopScreens.size() == 2) ? 2 : 3;
    QCOMPARE(summary.value("uniqueCrops").toInt(-1), expectedUnique);

    const auto queries = engine.globalObject().property("geometryQueries");
    QCOMPARE(queries.property("length").toInt(), validDesktops);
    for (int i = 0; i < queries.property("length").toInt(); ++i) {
        const int screen = queries.property(i).toInt();
        QVERIFY(screen >= 0 && screen < activeScreens);
    }

    const auto actualDesktops = engine.globalObject().property("desktopList");
    int writeIndex = 0;
    for (int i = 0; i < desktopScreens.size(); ++i) {
        const bool shouldApply = expectedApplied > 0
                && desktopScreens[i] >= 0 && desktopScreens[i] < activeScreens;
        const auto desktop = actualDesktops.property(i);
        QCOMPARE(desktop.property("wallpaperPlugin").toString(),
                 shouldApply ? QStringLiteral("org.kde.image") : QStringLiteral("original.plugin"));
        if (!shouldApply) {
            QCOMPARE(desktop.property("currentConfigGroup").toVariant().toStringList(),
                     QStringList{"Original"});
            continue;
        }
        const auto write = writes.property(writeIndex++);
        QCOMPARE(write.property("id").toInt(), desktopIds[i]);
        QCOMPARE(write.property("key").toString(), QStringLiteral("Image"));
        const QString expectedPath = desktopScreens[i] == 0 ? "/tmp/middle.png"
                : desktopScreens[i] == 1 ? "/tmp/left.png" : "/tmp/right.png";
        QCOMPARE(write.property("path").toString(), expectedPath);
        QCOMPARE(write.property("group").toVariant().toStringList(),
                 (QStringList{"Wallpaper", "org.kde.image", "General"}));
    }
}

void SplitImageTest::commandLineExportsAndRejectsConflicts() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString sourcePath = temporary.filePath(QStringLiteral("cli-source.png"));
    QImage source(1200, 900, QImage::Format_RGB32);
    source.fill(Qt::cyan);
    QVERIFY(source.save(sourcePath));
    const QString destination = temporary.filePath(QStringLiteral("output"));
    const QString executable = QCoreApplication::applicationDirPath()
            + QStringLiteral("/wallpaper_splitter");

    QProcess process;
    process.setProgram(executable);
    process.setArguments({QStringLiteral("--destination"), destination,
                          QStringLiteral("--filename-template"), QStringLiteral("{source}-{number}"),
                          QStringLiteral("--collision"), QStringLiteral("replace"), sourcePath});
    process.start();
    QVERIFY(process.waitForFinished());
    QCOMPARE(process.exitCode(), 0);
    QVERIFY2(!process.readAllStandardOutput().isEmpty(),
             qPrintable(QString::fromUtf8(process.readAllStandardError())));
    QVERIFY(QFileInfo::exists(QDir(destination).filePath(QStringLiteral("cli-source-1.png"))));

    process.setArguments({QStringLiteral("--apply"), QStringLiteral("--destination"), destination,
                          sourcePath});
    process.start();
    QVERIFY(process.waitForFinished());
    QCOMPARE(process.exitCode(), 2);
}

void SplitImageTest::libraryReappliesAndPreservesMetadata() {
    QTemporaryDir root;
    QImage image(20, 10, QImage::Format_RGB32);
    image.fill(Qt::red);
    const QList<ScreenCrop> screens{{"left", 1, QRect(-10, 0, 10, 10), QRect(0, 0, 10, 10)},
                                   {"right", 2, QRect(0, 0, 10, 10), QRect(10, 0, 10, 10)}};
    FakePlasmaApplicator plasma(true);
    QVERIFY(OutputService::applyManaged(image, image.size(), screens, "red.png", "/missing/red.png",
                                        plasma, root.path()).success);
    SetLibrary library(root.path());
    auto set = library.sets().first();
    const auto createdAt = set.manifest.value("createdAt");
    QVERIFY(library.rename(set.id, "Evening").success);
    QVERIFY(!library.rename(set.id, "  ").success);
    QVERIFY(OutputService::applyManaged(image, image.size(), screens, "red.png", "/missing/red.png",
                                        plasma, root.path()).success);
    set = library.sets().first();
    QCOMPARE(set.name, "Evening");
    QCOMPARE(set.manifest.value("createdAt"), createdAt);
    QTemporaryDir exportDirectory;
    ExportOptions exportOptions{exportDirectory.path(), "{source}-{number}", CollisionPolicy::Ask};
    auto exported = library.exportSet(set.id, exportOptions);
    QVERIFY2(exported.success, qPrintable(exported.message));
    QCOMPARE(exported.paths.size(), 2);
    QCOMPARE(QFileInfo(exported.paths[0]).fileName(), "red-1.png");
    QCOMPARE(QImage(exported.paths[0]).pixelColor(5, 5), QColor(Qt::red));
    QFile managedCrop(set.paths[0]);
    QFile exportedCrop(exported.paths[0]);
    QVERIFY(managedCrop.open(QIODevice::ReadOnly));
    QVERIFY(exportedCrop.open(QIODevice::ReadOnly));
    QCOMPARE(exportedCrop.readAll(), managedCrop.readAll());
    QVERIFY(!library.exportSet(set.id, exportOptions).success);
    exportOptions.collisionPolicy = CollisionPolicy::Revision;
    exported = library.exportSet(set.id, exportOptions);
    QVERIFY(exported.success);
    QCOMPARE(QFileInfo(exported.paths[0]).fileName(), "red-1-r2.png");
    plasma.called = false;
    QVERIFY(!library.reapply(set.id, {QRect(0, 0, 20, 10)}, plasma).success);
    QVERIFY(!plasma.called);
    QVERIFY(library.reapply(set.id, {screens[1].desktopGeometry, screens[0].desktopGeometry}, plasma).success);
    QCOMPARE(plasma.receivedPaths, set.paths);
    const auto preview = SetLibrary::preview(set, QSize(200, 100));
    QCOMPARE(preview.pixelColor(50, 50), QColor(Qt::red));
    plasma.succeeds = false;
    QVERIFY(!library.reapply(set.id, {screens[0].desktopGeometry, screens[1].desktopGeometry}, plasma).success);
    QCOMPARE(library.sets().first().manifest.value("status").toString(), "failed");
    QVERIFY(QFile::remove(set.paths.first()));
    plasma.called = false;
    QVERIFY(!library.reapply(set.id, {screens[0].desktopGeometry, screens[1].desktopGeometry}, plasma).success);
    QVERIFY(!plasma.called);
}

void SplitImageTest::libraryRejectsUnsafeDeletion() {
    QTemporaryDir root;
    QImage image(10, 10, QImage::Format_RGB32);
    image.fill(Qt::blue);
    FakePlasmaApplicator plasma(true);
    const auto applied = OutputService::applyManaged(image, image.size(),
        {{"screen", 1, image.rect(), image.rect()}}, "blue.png", {}, plasma, root.path());
    QVERIFY(applied.success);
    SetLibrary library(root.path());
    const auto set = library.sets().first();
    QVERIFY(!library.remove(set.id, plasma).success); // Unknown Plasma state fails closed.
    QVERIFY(QFileInfo::exists(applied.paths.first()));
    plasma.references = OperationResult::ok({QUrl::fromLocalFile(applied.paths.first()).toString()});
    QVERIFY(!library.remove(set.id, plasma).success);
    plasma.references = OperationResult::ok({root.path()}); // Slideshow parent directory.
    QVERIFY(!library.remove(set.id, plasma).success);
    plasma.references = OperationResult::ok();
    QFile extra(QDir(set.directory).filePath("user-export.png"));
    QVERIFY(extra.open(QIODevice::WriteOnly));
    extra.write("keep me");
    extra.close();
    QVERIFY(!library.remove(set.id, plasma).success);
    QVERIFY(extra.remove());
    QVERIFY(library.remove(set.id, plasma).success);
    QVERIFY(!QFileInfo::exists(set.directory));
}

void SplitImageTest::libraryAppliesLockScreenAcrossDisplays() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto configHome = qgetenv("XDG_CONFIG_HOME");
    const auto dataHome = qgetenv("XDG_DATA_HOME");
    const auto restore = qScopeGuard([&] {
        if (configHome.isNull()) qunsetenv("XDG_CONFIG_HOME");
        else qputenv("XDG_CONFIG_HOME", configHome);
        if (dataHome.isNull()) qunsetenv("XDG_DATA_HOME");
        else qputenv("XDG_DATA_HOME", dataHome);
    });
    QVERIFY(qputenv("XDG_CONFIG_HOME", QFile::encodeName(directory.path())));
    QVERIFY(qputenv("XDG_DATA_HOME", QFile::encodeName(directory.filePath("data"))));

    KConfig initial("kscreenlockerrc", KConfig::NoGlobals);
    initial.group("Daemon").writeEntry("Timeout", 12);
    initial.group("Greeter").writeEntry("WallpaperPlugin", "org.kde.color");
    QVERIFY(initial.sync());

    const QString root = directory.filePath("Library #1");
    QImage image(20, 10, QImage::Format_RGB32);
    image.fill(Qt::blue);
    const QList<ScreenCrop> screens{{"DP-1", 1, QRect(0, 0, 10, 10), QRect(0, 0, 10, 10)},
                                   {"DP-2", 2, QRect(10, 0, 10, 10), QRect(10, 0, 10, 10)}};
    const auto saved = OutputService::saveManaged(image, image.size(), screens, "blue.png", {}, root);
    QVERIFY2(saved.success, qPrintable(saved.message));
    SetLibrary library(root);
    const auto set = library.sets().first();
    const QList<MonitorInfo> monitors{{"right", "HDMI-1", screens.at(1).desktopGeometry, {}, {}},
                                      {"left", "DP-1", screens.at(0).desktopGeometry, {}, {}}};
    QCOMPARE(library.applyLockScreen(set.id, {monitors.first()}).error, OperationError::ImageLayout);
    const QString pluginId = "io.github.kstorbakken.wallpaper_splitter.lockscreen";
    const QDir package(directory.filePath("data/plasma/wallpapers/" + pluginId));
    QVERIFY(!package.exists());
    const auto applied = library.applyLockScreen(set.id, monitors);
    QVERIFY2(applied.success, qPrintable(applied.message));
    QCOMPARE(applied.paths, saved.paths);
    for (const auto &file : {"metadata.json", "contents/config/main.xml", "contents/ui/main.qml",
                            "contents/ui/ScreenWallpaper.qml"})
        QVERIFY(package.exists(file));

    KConfig config("kscreenlockerrc", KConfig::NoGlobals);
    QCOMPARE(config.group("Daemon").readEntry("Timeout", 0), 12);
    auto greeter = config.group("Greeter");
    QCOMPARE(greeter.readEntry("WallpaperPlugin", QString()), pluginId);
    auto wallpaper = greeter.group("Wallpaper").group(pluginId).group("General");
    const auto crops = currentLockScreenSlide(wallpaper).value("crops").toArray();
    QCOMPARE(crops.size(), 2);
    QCOMPARE(crops.at(0).toObject().value("name").toString(), "DP-1");
    QCOMPARE(crops.at(1).toObject().value("name").toString(), "HDMI-1");
    QCOMPARE(crops.at(0).toObject().value("x").toInt(), 0);
    QCOMPARE(crops.at(1).toObject().value("x").toInt(), 10);
    for (int i = 0; i < crops.size(); ++i)
        QCOMPARE(QUrl(crops.at(i).toObject().value("url").toString()).toLocalFile(), saved.paths.at(i));
    QCOMPARE(library.sets().first().manifest, set.manifest);

    FakePlasmaApplicator plasma(true);
    plasma.references = OperationResult::ok();
    QVERIFY(!library.remove(set.id, plasma).success);
    greeter.writeEntry("WallpaperPlugin", "org.kde.color");
    QVERIFY(config.sync());
    QVERIFY(library.remove(set.id, plasma).success);
}

void SplitImageTest::lockScreenCrossfadesPublishedCrops() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString statePath = directory.filePath("current slide #1.ini");
    const QList<QRect> geometries{QRect(0, 0, 32, 32), QRect(32, 0, 32, 32)};
    const auto publish = [&](const QString &name, const QList<QColor> &colors, qint64 start) {
        QJsonArray crops;
        for (int i = 0; i < colors.size(); ++i) {
            const QRect &geometry = geometries.at(i);
            const QString path = directory.filePath(QString("%1-%2.png").arg(name).arg(i));
            QImage image(geometry.size(), QImage::Format_RGB32);
            image.fill(colors.at(i));
            if (!image.save(path)) return false;
            crops.append(QJsonObject{{"name", i == 0 ? "DP-1" : "DP-2"},
                {"x", geometry.x()}, {"y", geometry.y()}, {"width", geometry.width()},
                {"height", geometry.height()}, {"url", QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded)}});
        }
        const QJsonObject slide{{"crops", crops}, {"fadeAt", start}};
        QSettings state(directory.filePath("publisher.ini"), QSettings::IniFormat);
        state.setValue("CurrentSlide", QString::fromUtf8(QJsonDocument(slide).toJson(QJsonDocument::Compact)));
        state.sync();
        // Publish through the filesystem without sharing QSettings' in-process cache.
        QFile staged(state.fileName());
        QSaveFile output(statePath);
        if (state.status() != QSettings::NoError || !staged.open(QIODevice::ReadOnly)
            || !output.open(QIODevice::WriteOnly)) return false;
        const auto bytes = staged.readAll();
        return !bytes.isEmpty() && output.write(bytes) == bytes.size() && output.commit();
    };
    QVERIFY(publish("first", {Qt::red, Qt::blue}, 0));

    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    QQuickView left;
    QQuickView right;
    const QList<QQuickView *> views{&left, &right};
    for (int i = 0; i < views.size(); ++i) {
        auto *view = views.at(i);
        // The left view matches by name. The right view falls back to geometry.
        view->setInitialProperties({{"stateLocation", QUrl::fromLocalFile(statePath)},
            {"monitorName", i == 0 ? QStringLiteral("DP-1") : QStringLiteral("HDMI-1")},
            {"monitorGeometry", geometries.at(i)}});
        view->setResizeMode(QQuickView::SizeRootObjectToView);
        view->resize(32, 32);
        view->setColor(Qt::black);
        view->setSource(QUrl("qrc:/lockscreen-wallpaper/contents/ui/ScreenWallpaper.qml"));
        QVERIFY2(view->status() == QQuickView::Ready, qPrintable(view->errors().value(0).toString()));
        view->show();
    }
    const auto pixel = [](QQuickView &view) {
        const auto frame = view.grabWindow();
        return frame.isNull() ? QColor() : frame.pixelColor(frame.rect().center());
    };
    QTRY_COMPARE(pixel(left), QColor(Qt::red));
    QTRY_COMPARE(pixel(right), QColor(Qt::blue));

    QVERIFY(publish("second", {Qt::green, Qt::yellow}, QDateTime::currentMSecsSinceEpoch() + 650));
    bool bothFading = false;
    QElapsedTimer elapsed;
    elapsed.start();
    while (elapsed.elapsed() < 1600) {
        QTest::qWait(20);
        const QColor a = pixel(left);
        const QColor b = pixel(right);
        QVERIFY(a.isValid() && b.isValid());
        QVERIFY(a.red() + a.green() >= 250);
        QVERIFY(b.blue() + b.red() >= 250);
        if (a.red() > 30 && a.green() > 30 && b.blue() > 30 && b.red() > 30) bothFading = true;
        if (a == QColor(Qt::green) && b == QColor(Qt::yellow)) break;
    }
    QVERIFY(bothFading);
    QCOMPARE(pixel(left), QColor(Qt::green));
    QCOMPARE(pixel(right), QColor(Qt::yellow));

    left.hide();
    right.hide();
    QVERIFY(publish("intermediate", {Qt::white, Qt::gray}, QDateTime::currentMSecsSinceEpoch() + 150));
    QTest::qWait(650);
    QVERIFY(publish("third", {Qt::cyan, Qt::magenta}, QDateTime::currentMSecsSinceEpoch() + 400));
    QTest::qWait(1100);
    left.show();
    right.show();
    QCOMPARE(pixel(left), QColor(Qt::cyan));
    QCOMPARE(pixel(right), QColor(Qt::magenta));
}

void SplitImageTest::libraryHandlesBrokenSets() {
    QTemporaryDir root;
    QImage image(10, 10, QImage::Format_RGB32);
    image.fill(Qt::green);
    FakePlasmaApplicator plasma(true);
    const auto applied = OutputService::applyManaged(image, image.size(),
        {{"screen", 1, image.rect(), image.rect()}}, "green.png", {}, plasma, root.path());
    QVERIFY(applied.success);
    SetLibrary library(root.path());
    auto set = library.sets().first();
    auto manifest = set.manifest;
    auto crops = manifest.value("crops").toArray();
    auto crop = crops.first().toObject();
    crop.insert("path", "../outside.png");
    crops[0] = crop;
    manifest.insert("crops", crops);
    QFile file(applied.manifestPath);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QJsonDocument(manifest).toJson());
    file.close();
    QVERIFY(!library.sets().first().problem.isEmpty());
    plasma.references = OperationResult::ok();
    QVERIFY(!library.remove(set.id, plasma).success);
    QVERIFY(!library.rename(set.id, "changed").success);
    QVERIFY(!library.load("../outside", &set).success);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("{ broken");
    file.close();
    QCOMPARE(library.sets().size(), 1);
    QVERIFY(!library.sets().first().problem.isEmpty());

    // Future schemas stay visible but cannot be modified.
    manifest = QJsonObject{{"schemaVersion", 99}, {"id", QFileInfo(applied.manifestPath).dir().dirName()}};
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QJsonDocument(manifest).toJson());
    file.close();
    QVERIFY(!library.sets().first().problem.isEmpty());
    QVERIFY(!library.remove(manifest.value("id").toString(), plasma).success);

    // Restore the set, then replace one crop with a symlink to user-owned data.
    QVERIFY(OutputService::applyManaged(image, image.size(),
        {{"screen", 1, image.rect(), image.rect()}}, "green.png", {}, plasma, root.path()).success);
    const QString outside = root.filePath("source.png");
    QVERIFY(image.save(outside));
    QVERIFY(QFile::remove(applied.paths.first()));
    QVERIFY(QFile::link(outside, applied.paths.first()));
    set = library.sets().first();
    QVERIFY(!set.problem.isEmpty());
    QVERIFY(!library.remove(set.id, plasma).success);
    QVERIFY(QFileInfo::exists(outside));
}

void SplitImageTest::libraryDialogShowsSets() {
    QTemporaryDir root;
    SetLibraryDialog empty(nullptr, root.path());
    QCOMPARE(empty.findChild<WallpaperSetList *>("setList")->topLevelItemCount(), 0);
    auto *emptySelectAll = empty.findChild<QCheckBox *>("selectAllSets");
    QVERIFY(emptySelectAll);
    QVERIFY(!emptySelectAll->isEnabled());
    QImage image(10, 10, QImage::Format_RGB32);
    image.fill(Qt::green);
    FakePlasmaApplicator plasma(true);
    const QString greenName = QString(48, QLatin1Char('g')) + ".png";
    const auto green = OutputService::applyManaged(image, image.size(),
        {{"screen", 1, image.rect(), image.rect()}}, greenName, {}, plasma, root.path());
    QVERIFY(green.success);
    SetLibraryDialog populated(nullptr, root.path());
    auto *list = populated.findChild<WallpaperSetList *>("setList");
    QCOMPARE(list->topLevelItemCount(), 1);
    QCOMPARE(list->currentItem()->text(0), greenName);
    QCOMPARE(list->currentItem()->checkState(0), Qt::Unchecked);
    auto *selectAll = populated.findChild<QCheckBox *>("selectAllSets");
    auto *deleteSelected = populated.findChild<QPushButton *>("deleteSelectedSets");
    auto *rename = populated.findChild<QPushButton *>("renameSet");
    auto *exportSet = populated.findChild<QPushButton *>("exportSet");
    QVERIFY(selectAll);
    QVERIFY(deleteSelected);
    QVERIFY(rename);
    QVERIFY(exportSet);
    QVERIFY(deleteSelected->isEnabled());
    QVERIFY(rename->isEnabled());
    QVERIFY(exportSet->isEnabled());
    QCOMPARE(deleteSelected->text(), "Delete");
    selectAll->click();
    QCOMPARE(list->currentItem()->checkState(0), Qt::Checked);
    QVERIFY(deleteSelected->isEnabled());
    QCOMPARE(deleteSelected->text(), "Delete selected (1)");
    list->currentItem()->setCheckState(0, Qt::Unchecked);
    QCOMPARE(selectAll->checkState(), Qt::Unchecked);
    QVERIFY(deleteSelected->isEnabled());
    QCOMPARE(deleteSelected->text(), "Delete");

    image.fill(Qt::blue);
    const auto blue = OutputService::applyManaged(image, image.size(),
        {{"screen", 1, image.rect(), image.rect()}}, "blue.png", {}, plasma, root.path());
    QVERIFY(blue.success);
    const auto setDate = [](const QString &path, const QString &date) {
        QFile manifest(path);
        if (!manifest.open(QIODevice::ReadOnly)) return false;
        auto data = QJsonDocument::fromJson(manifest.readAll()).object();
        manifest.close();
        data.insert("createdAt", date);
        const auto json = QJsonDocument(data).toJson();
        return manifest.open(QIODevice::WriteOnly | QIODevice::Truncate) && manifest.write(json) == json.size();
    };
    QVERIFY(setDate(green.manifestPath, "2024-07-21T15:00:00.000Z"));
    QVERIFY(setDate(blue.manifestPath, "2024-07-21T09:00:00.000Z"));
    SetLibraryDialog multiple(nullptr, root.path());
    multiple.show();
    list = multiple.findChild<WallpaperSetList *>("setList");
    selectAll = multiple.findChild<QCheckBox *>("selectAllSets");
    deleteSelected = multiple.findChild<QPushButton *>("deleteSelectedSets");
    rename = multiple.findChild<QPushButton *>("renameSet");
    exportSet = multiple.findChild<QPushButton *>("exportSet");
    QCOMPARE(list->topLevelItemCount(), 2);
    auto *header = list->header();
    const auto clickHeader = [header](int column) {
        QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier,
            QPoint(header->sectionViewportPosition(column) + 8, header->height() / 2));
    };
    QCOMPARE(list->topLevelItem(0)->text(0), greenName);
    clickHeader(WallpaperSetList::Name);
    QCOMPARE(list->topLevelItem(0)->text(0), "blue.png");
    QCOMPARE(list->currentItem()->text(0), greenName);
    clickHeader(WallpaperSetList::DateAdded);
    QCOMPARE(list->topLevelItem(0)->text(0), greenName);
    clickHeader(WallpaperSetList::DateAdded);
    QCOMPARE(list->topLevelItem(0)->text(0), "blue.png");
    list->topLevelItem(0)->setCheckState(0, Qt::Checked);
    QCOMPARE(selectAll->checkState(), Qt::PartiallyChecked);
    QCOMPARE(deleteSelected->text(), "Delete selected (1)");
    selectAll->click();
    QCOMPARE(list->topLevelItem(0)->checkState(0), Qt::Checked);
    QCOMPARE(list->topLevelItem(1)->checkState(0), Qt::Checked);
    QCOMPARE(deleteSelected->text(), "Delete selected (2)");
    QVERIFY(!rename->isEnabled());
    QVERIFY(!exportSet->isEnabled());
    selectAll->click();
    QCOMPARE(list->topLevelItem(0)->checkState(0), Qt::Unchecked);
    QCOMPARE(list->topLevelItem(1)->checkState(0), Qt::Unchecked);
    QVERIFY(deleteSelected->isEnabled());
    QVERIFY(rename->isEnabled());
    QVERIFY(exportSet->isEnabled());
    list->setCurrentItem(list->topLevelItem(list->indexOfTopLevelItem(list->currentItem()) == 0 ? 1 : 0));
    QVERIFY(deleteSelected->isEnabled());
    QVERIFY(rename->isEnabled());

    auto *splitter = multiple.findChild<QSplitter *>();
    auto *longName = list->topLevelItem(1);
    QCOMPARE(longName->text(0), greenName);
    multiple.resize(1250, 580);
    splitter->setSizes({850, 390});
    QCoreApplication::processEvents();
    const int wideHeight = list->visualItemRect(longName).height();
    QVERIFY(wideHeight > 0);
    splitter->setSizes({230, 1010});
    QTRY_VERIFY(list->visualItemRect(longName).height() > wideHeight);
    QCOMPARE(longName->text(0), greenName);
    splitter->setSizes({850, 390});
    QTRY_COMPARE(list->visualItemRect(longName).height(), wideHeight);
}

void SplitImageTest::libraryRecropsFromSource_data() {
    QTest::addColumn<QSize>("panoramaSize");
    QTest::addColumn<bool>("legacy");
    QTest::newRow("legacy-full-image") << QSize() << true;
    QTest::newRow("legacy-panorama") << QSize(720, 480) << true;
    QTest::newRow("resized-panorama") << QSize(960, 540) << false;
}

void SplitImageTest::libraryRecropsFromSource() {
    QFETCH(QSize, panoramaSize);
    QFETCH(bool, legacy);
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto previous = AppSettings::load();
    const auto restore = qScopeGuard([&] { AppSettings::save(previous); });
    auto preferences = previous;
    preferences.libraryDirectory = folder.filePath("library");
    preferences.outputFormat = OutputFormat::Png;
    AppSettings::save(preferences);
    const auto monitors = MonitorLayout::connectedMonitors();
    const auto calibration = AppSettings::loadMonitors();
    QImage image(400, 300, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            image.setPixelColor(x, y, QColor(x / 2, y / 2, (x + y) % 256));
    const auto sourcePath = folder.filePath("panorama.png");
    QVERIFY(image.save(sourcePath));
    const QSize canvasSize(720, 480);
    const auto base = panoramaSize.isEmpty() ? image : MonitorLayout::renderPanoramaAtSize(image, panoramaSize);
    const auto rendered = base.scaled(canvasSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const auto layout = MonitorLayout::rectangles(monitors, calibration);
    QRectF layoutBounds;
    for (const auto &panel : layout) layoutBounds = layoutBounds.united(panel);
    QVERIFY(!layoutBounds.isEmpty());
    const auto transform = MonitorLayout::largestFit(layoutBounds, QRectF(100, 50, 230, 170));
    QList<ScreenCrop> screens;
    QRect savedBounds;
    for (int i = 0; i < monitors.size(); ++i) {
        // The old calibration allotted more vertical space than the current layout.
        const auto crop = QTransform::fromScale(1, 1.2).mapRect(transform.mapRect(layout[i])).toAlignedRect();
        screens.append({monitors[i].name, i + 1, monitors[i].desktopGeometry, crop});
        savedBounds = savedBounds.united(crop);
    }
    screens[0].desktopGeometry.translate(100000, 0);
    const auto old = OutputService::saveManaged(rendered, image.size(), screens, "panorama.png", sourcePath,
                                                 {}, OutputFormat::Jpeg, 90, panoramaSize);
    QVERIFY2(old.success, qPrintable(old.message));
    const QString oldId = QFileInfo(old.manifestPath).dir().dirName();
    SetLibrary setLibrary;
    QVERIFY(setLibrary.rename(oldId, "My panorama").success);
    WallpaperSet original;
    QVERIFY(setLibrary.load(oldId, &original).success);
    Slideshow slideshow(folder.filePath("slideshow.json"), preferences.libraryDirectory);
    SystemdSlideshowScheduler scheduler(folder.filePath("units"), {},
        [](const QStringList &) { return OperationResult::ok(); });
    SlideshowSettings playlist;
    playlist.setIds = {oldId};
    QVERIFY(slideshow.configure(playlist, scheduler).success);
    if (legacy) {
        QFile manifest(old.manifestPath);
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        auto json = QJsonDocument::fromJson(manifest.readAll()).object();
        manifest.close();
        json.remove("panoramaSize");
        QVERIFY(manifest.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const auto data = QJsonDocument(json).toJson();
        QCOMPARE(manifest.write(data), data.size());
    }

    WallpaperSplitter editor;
    editor.show();
    auto *library = editor.findChild<QPushButton *>("libraryButton");
    bool warningShown = false;
    QTimer::singleShot(0, &editor, [&] {
        auto *dialog = dynamic_cast<SetLibraryDialog *>(QApplication::activeModalWidget());
        if (!dialog) {
            if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget())) modal->reject();
            return;
        }
        auto *list = dialog->findChild<WallpaperSetList *>("setList");
        auto *recrop = dialog->findChild<QPushButton *>("recropSet");
        warningShown = list && list->currentItem() && recrop && recrop->isVisible()
            && !list->currentItem()->icon(WallpaperSetList::DateAdded).isNull();
        if (warningShown) {
            QTimer::singleShot(0, &editor, [] {
                if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) message->accept();
            });
            recrop->click();
        } else {
            dialog->reject();
        }
    });
    library->click();
    QVERIFY(warningShown);
    auto *saveUpdate = editor.findChild<QPushButton *>("saveUpdatedSet");
    QVERIFY(saveUpdate && saveUpdate->isVisible());
    QTimer::singleShot(0, &editor, [] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) dialog->accept();
    });
    saveUpdate->click();

    QCOMPARE(setLibrary.sets().size(), 1);
    WallpaperSet updated;
    QVERIFY(setLibrary.load(oldId, &updated).success);
    QCOMPARE(updated.name, original.name);
    QCOMPARE(updated.manifest.value("createdAt"), original.manifest.value("createdAt"));
    QCOMPARE(updated.manifest.value("sourcePath").toString(), sourcePath);
    QVERIFY(SetLibrary::matchesMonitorLayout(updated, monitors, calibration));
    QRect updatedBounds;
    for (const auto &screen : updated.screens) updatedBounds = updatedBounds.united(screen.cropRect);
    QVERIFY(savedBounds.adjusted(-1, -1, 1, 1).contains(updatedBounds));
    QVERIFY((updatedBounds.center() - savedBounds.center()).manhattanLength() <= 2);
    const auto &crop = updated.screens.first().cropRect;
    const QImage saved(updated.paths.first());
    QCOMPARE(saved.pixelColor(0, 0), rendered.pixelColor(crop.topLeft()));
    QCOMPARE(saved.pixelColor(saved.rect().center()), rendered.pixelColor(crop.topLeft() + saved.rect().center()));
    if (panoramaSize.isEmpty()) QVERIFY(updated.manifest.value("panoramaSize").isNull());
    else QCOMPARE(updated.manifest.value("panoramaSize").toObject().value("width").toInt(), panoramaSize.width());
    QVERIFY(QFileInfo::exists(old.paths.first()));
    QVERIFY(updated.retiredPaths.contains(old.paths.first()));
    SlideshowSettings reloaded;
    QVERIFY(slideshow.load(&reloaded).success);
    QCOMPARE(reloaded.setIds, playlist.setIds);
    FakePlasmaApplicator plasma(true);
    QVERIFY(slideshow.next(monitors, plasma).success);
    QCOMPARE(plasma.receivedPaths, updated.paths);

    auto *apply = editor.findChild<QPushButton *>("applyButton");
    QVERIFY(apply && apply->menu());
    QTimer::singleShot(0, &editor, [] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) dialog->accept();
    });
    apply->menu()->actions().at(2)->trigger(); // Save to Library keeps a separate version.
    QCOMPARE(setLibrary.sets().size(), 2);
}

void SplitImageTest::replacingSetHandlesConflictsAndKeepsPreviousFiles() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto root = folder.filePath("sets");
    QImage oldImage(20, 10, QImage::Format_RGB32);
    oldImage.fill(Qt::red);
    QImage newImage(20, 10, QImage::Format_RGB32);
    newImage.fill(Qt::blue);
    const QList<ScreenCrop> screens{{"a", 1, {0, 0, 10, 10}, {0, 0, 10, 10}},
                                    {"b", 2, {10, 0, 10, 10}, {10, 0, 10, 10}}};
    const auto old = OutputService::saveManaged(oldImage, oldImage.size(), screens, "old.png", {}, root);
    const auto candidate = OutputService::saveManaged(newImage, newImage.size(), screens, "new.png", {},
                                                      folder.filePath("candidate"));
    QVERIFY(old.success && candidate.success);
    SetLibrary library(root);
    const auto original = library.sets().first();
    const QDir directory(original.directory);
    const auto makeReplacement = [&] {
        return OutputService::replaceManaged(original, newImage, newImage.size(), screens, {},
                                              OutputFormat::Png, 90, {});
    };
    QFile unrelated(directory.filePath(QFileInfo(candidate.paths.last()).fileName()));
    QVERIFY(unrelated.open(QIODevice::WriteOnly));
    unrelated.write("unrelated");
    unrelated.close();
    QCOMPARE(makeReplacement().error, OperationError::Collision);
    QVERIFY(!directory.exists(QFileInfo(candidate.paths.first()).fileName()));
    WallpaperSet afterFailure;
    QVERIFY(library.load(original.id, &afterFailure).success);
    QCOMPARE(afterFailure.manifest, original.manifest);
    QVERIFY(unrelated.remove());
    const auto updated = makeReplacement();
    QVERIFY(updated.success);
    QCOMPARE(updated.manifestPath, old.manifestPath);
    QCOMPARE(makeReplacement().error, OperationError::Collision);

    const auto savedOld = OutputService::saveManaged(oldImage, oldImage.size(), screens, "old.png", {}, root);
    QVERIFY(savedOld.success);
    QVERIFY(savedOld.manifestPath != old.manifestPath);
    QCOMPARE(OutputService::saveManaged(oldImage, oldImage.size(), screens, "old.png", {}, root).manifestPath,
             savedOld.manifestPath);
    FakePlasmaApplicator plasma(true);
    plasma.references = OperationResult::ok({old.paths.first()});
    QVERIFY(!library.remove(original.id, plasma).success);
    plasma.references = OperationResult::ok();
    QVERIFY(library.remove(original.id, plasma).success);
    QVERIFY(!QFileInfo::exists(old.paths.first()));
    QVERIFY(!QFileInfo::exists(updated.paths.first()));
    QVERIFY(QFileInfo::exists(savedOld.paths.first()));
}

void SplitImageTest::physicalLayoutCompensatesForPixelDensity() {
    const QList<MonitorInfo> monitors{{"a", "left", QRect(0, 0, 800, 400), QSizeF(100, 50)},
                                       {"b", "right", QRect(800, 0, 1600, 800), QSizeF(100, 50)}};
    MonitorPreferences preferences;
    auto layout = MonitorLayout::rectangles(monitors, preferences);
    QCOMPARE(layout[0], QRectF(monitors[0].desktopGeometry));
    QCOMPARE(layout[1], QRectF(monitors[1].desktopGeometry));
    preferences.enabled = true;
    layout = MonitorLayout::rectangles(monitors, preferences);
    QCOMPARE(layout[0].right(), layout[1].left()); // Default adjacency follows physical widths.
    preferences.measurements.insert("a", {{100, 50}, {0, 0}, false});
    preferences.measurements.insert("b", {{100, 50}, {100, 0}, false});
    layout = MonitorLayout::rectangles(monitors, preferences);
    QCOMPARE(layout[0].size(), layout[1].size());
    QCOMPARE(layout[0].right(), layout[1].left());
    QImage image(800, 200, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            image.setPixelColor(x, y, QColor(x % 256, y, 0));
    QList<ScreenCrop> screens;
    for (int i = 0; i < monitors.size(); ++i)
        screens.append({monitors[i].name, i + 1, monitors[i].desktopGeometry, layout[i].toAlignedRect()});
    QList<CropArtifact> crops;
    QVERIFY(OutputService::createCrops(image, screens, &crops).success);
    QCOMPARE(crops[0].image.size(), QSize(400, 200));
    QCOMPARE(crops[1].image.size(), QSize(400, 200));
    QCOMPARE(crops[0].image.pixelColor(399, 100), image.pixelColor(399, 100));
    QCOMPARE(crops[1].image.pixelColor(0, 100), image.pixelColor(400, 100));
    QTemporaryDir root;
    FakePlasmaApplicator plasma(true);
    QVERIFY(OutputService::applyManaged(image, image.size(), screens, "source.png", {}, plasma, root.path()).success);
    QCOMPARE(plasma.receivedScreens[1].desktopGeometry, monitors[1].desktopGeometry);
    const auto saved = SetLibrary(root.path()).sets().first();
    QVERIFY(SetLibrary::matchesMonitorLayout(saved, monitors, preferences));
    const QList<MonitorInfo> reordered{monitors[1], monitors[0]};
    QVERIFY(SetLibrary::matchesMonitorLayout(saved, reordered, preferences));
    QVERIFY(!SetLibrary::matchesMonitorLayout(saved, monitors, {}));
    QCOMPARE(saved.screens[1].cropRect, QRect(400, 0, 400, 200));
    QCOMPARE(saved.screens[1].desktopGeometry, monitors[1].desktopGeometry);
    // Preview must use physical crop proportions, even though the second desktop is twice as wide.
    const QColor previewColor = SetLibrary::preview(saved, QSize(800, 200)).pixelColor(400, 100);
    const QColor sourceColor = image.pixelColor(400, 100);
    QVERIFY(qAbs(previewColor.red() - sourceColor.red()) <= 2);
    QVERIFY(qAbs(previewColor.green() - sourceColor.green()) <= 2);
    QVERIFY(qAbs(previewColor.blue() - sourceColor.blue()) <= 2);
    preferences.measurements["b"].position = {-105, -10};
    QVERIFY(!SetLibrary::matchesMonitorLayout(saved, monitors, preferences));
    layout = MonitorLayout::rectangles(monitors, preferences);
    QCOMPARE(layout[1].topLeft(), QPointF(-420, -40));
    QCOMPARE(layout[0].left() - layout[1].right(), 20.0); // 5 mm bezel gap.
}

void SplitImageTest::physicalMeasurementsHandleRotationAndInvalidData() {
    const QSizeF diagonal = MonitorLayout::sizeFromDiagonal(27, QSize(1920, 1080));
    QVERIFY(qAbs(diagonal.width() / diagonal.height() - 16.0 / 9.0) < 0.00001);
    QVERIFY(qAbs(std::hypot(diagonal.width(), diagonal.height()) - 27 * 25.4) < 0.00001);
    MonitorInfo monitor{"a", "portrait", QRect(0, 0, 1080, 1920), {}};
    MonitorPreferences preferences;
    preferences.measurements.insert("a", {{600, 337.5}, {-600, 50}, false});
    const auto rotated = MonitorLayout::measurement(monitor, preferences, 0.25);
    QCOMPARE(rotated.millimeters, QSizeF(337.5, 600));
    QCOMPARE(rotated.position, QPointF(-600, 50));
    QVERIFY(rotated.portrait);
    preferences.measurements["a"].millimeters = QSizeF(std::numeric_limits<double>::quiet_NaN(), 100);
    const auto fallback = MonitorLayout::measurement(monitor, preferences, 0.25);
    QVERIFY(MonitorLayout::validSize(fallback.millimeters));
    QVERIFY(fallback.millimeters.height() > fallback.millimeters.width());
    QVERIFY(!MonitorLayout::validSize(QSizeF(0, 10)));
    QCOMPARE(MonitorLayout::identity("vendor", "model", "serial", "DP-1"),
             MonitorLayout::identity("vendor", "model", "serial", "HDMI-1"));
    QVERIFY(MonitorLayout::identity("vendor", "model", "", "DP-1")
            != MonitorLayout::identity("vendor", "model", "", "DP-2"));
}

void SplitImageTest::physicalMeasurementsPersistSeparately() {
    QTemporaryDir settingsDirectory;
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settingsDirectory.path());
    QVERIFY(!AppSettings::loadMonitors().enabled);
    MonitorPreferences expected;
    expected.enabled = true;
    expected.measurements.insert("connected", {{600, 340}, {-605, 10}, false});
    expected.measurements.insert("disconnected", {{300, 530}, {0, -50}, true});
    AppSettings::saveMonitors(expected);
    AppSettings::save(UserPreferences{});
    AppSettings::reset(); // Output preferences must not erase monitor calibration.
    const auto actual = AppSettings::loadMonitors();
    QVERIFY(actual.enabled);
    QCOMPARE(actual.measurements.size(), 2);
    QCOMPARE(actual.measurements["connected"].millimeters, QSizeF(600, 340));
    QCOMPARE(actual.measurements["connected"].position, QPointF(-605, 10));
    QVERIFY(actual.measurements["disconnected"].portrait);
}

void SplitImageTest::physicalDialogEditsDimensionsAndAlignment() {
    const QList<MonitorInfo> monitors{{"a", "left", QRect(-1920, 0, 1920, 1080), QSizeF(600, 340)},
                                       {"b", "right", QRect(0, 0, 3840, 2160), QSizeF(600, 340)}};
    MonitorPreferences saved;
    saved.measurements.insert("a", {{600, 340}, {-620, -20}, false});
    saved.measurements.insert("b", {{600, 340}, {10, 5}, false});
    saved.measurements.insert("disconnected", {{500, 300}, {}, false});
    FakePlasmaApplicator plasma(true);
    MonitorsDialog dialog(monitors, saved, plasma);
    dialog.show();
    QApplication::processEvents();
    dialog.findChild<QCheckBox *>("physicalSizing")->setChecked(true);
    dialog.findChild<QDoubleSpinBox *>("diagonal-0")->setValue(24);
    auto edited = dialog.preferences();
    QVERIFY(qAbs(edited.measurements["a"].millimeters.width() - 531.3) < 0.2);
    dialog.findChild<QDoubleSpinBox *>("width-0")->setValue(550);
    dialog.findChild<QPushButton *>("arrangeMonitors")->click();
    edited = dialog.preferences();
    QVERIFY(edited.enabled);
    QCOMPARE(edited.measurements["a"].position, QPointF(0, 0));
    QCOMPARE(edited.measurements["b"].position, QPointF(550, 0));
    QCOMPARE(edited.measurements["a"].millimeters.width(), 550.0);
    QVERIFY(edited.measurements.contains("disconnected"));
}

void SplitImageTest::physicalDialogDragsMonitorPositions() {
    const QList<MonitorInfo> monitors{{"a", "DP-1", QRect(-1920, 0, 1920, 1080), {600, 340}},
                                     {"b", "DP-2", QRect(0, 0, 1920, 1080), {600, 340}}};
    MonitorPreferences saved;
    saved.enabled = true;
    saved.measurements.insert("a", {{600, 340}, {-600, -15}, false});
    const QPointF initialPosition(5, 10);
    saved.measurements.insert("b", {{600, 340}, initialPosition, false});
    FakePlasmaApplicator plasma(true);
    MonitorsDialog dialog(monitors, saved, plasma);
    dialog.show();
    QApplication::processEvents();

    auto *view = dialog.findChild<QGraphicsView *>("monitorLayoutPreview");
    auto *table = dialog.findChild<QTableWidget *>();
    auto *left = qobject_cast<QDoubleSpinBox *>(table->cellWidget(1, 4));
    auto *top = qobject_cast<QDoubleSpinBox *>(table->cellWidget(1, 5));
    auto *viewport = view->viewport();
    const auto initialTransform = view->viewportTransform();
    const QPoint start = view->mapFromScene(initialPosition + QPointF(300, 170));
    const QPoint normalEnd = start + QPoint(-20, -8);
    const QPoint fineEnd = normalEnd + QPoint(13, -12);
    const QPointF expected = initialPosition + view->mapToScene(normalEnd) - view->mapToScene(start);
    const QPointF fineExpected = expected + (view->mapToScene(fineEnd) - view->mapToScene(normalEnd)) / 4;
    const auto move = [viewport](const QPoint &position, Qt::MouseButtons buttons,
                                Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QMouseEvent event(QEvent::MouseMove, QPointF(position), QPointF(viewport->mapToGlobal(position)),
                          Qt::NoButton, buttons, modifiers);
        QApplication::sendEvent(viewport, &event);
    };

    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, start);
    QCOMPARE(viewport->cursor().shape(), Qt::ClosedHandCursor);
    QCOMPARE(QPointF(left->value(), top->value()), initialPosition);
    move(normalEnd, Qt::LeftButton);
    QVERIFY(qAbs(left->value() - expected.x()) < 0.06);
    QVERIFY(qAbs(top->value() - expected.y()) < 0.06);
    QCOMPARE(view->viewportTransform(), initialTransform);
    move(fineEnd, Qt::LeftButton, Qt::ShiftModifier);
    QVERIFY(qAbs(left->value() - fineExpected.x()) < 0.06);
    QVERIFY(qAbs(top->value() - fineExpected.y()) < 0.06);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::ShiftModifier, fineEnd);
    QCOMPARE(view->viewportTransform(), initialTransform);

    const auto edited = dialog.preferences();
    QCOMPARE(edited.measurements["b"].position, QPointF(left->value(), top->value()));
    QCOMPARE(edited.measurements["b"].millimeters, saved.measurements["b"].millimeters);
    QCOMPARE(edited.measurements["a"].position, saved.measurements["a"].position);
    move(fineEnd + QPoint(30, 15), Qt::NoButton);
    QCOMPARE(dialog.preferences().measurements["b"].position, edited.measurements["b"].position);

    const QPoint nextStart = view->mapFromScene(edited.measurements["b"].position + QPointF(300, 170));
    const QPoint farRight(viewport->width() - 4, nextStart.y());
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, nextStart);
    move(farRight, Qt::LeftButton);
    QCOMPARE(view->viewportTransform(), initialTransform);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, farRight);
    const auto moved = dialog.preferences().measurements["b"];
    QVERIFY(moved.position.x() > edited.measurements["b"].position.x());
    QVERIFY(view->mapToScene(viewport->rect()).boundingRect().contains(QRectF(moved.position, moved.millimeters)));
}

void SplitImageTest::physicalDialogSavesAndRestoresLayout() {
    QTemporaryDir settingsDirectory;
    QVERIFY(settingsDirectory.isValid());
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settingsDirectory.path());
    const MonitorInfo first{"a", "DP-1", QRect(0, 0, 1920, 1080), {600, 340}};
    MonitorPreferences current;
    current.enabled = true;
    current.measurements.insert("a", {{600, 340}, {12, -7}, false});
    AppSettings::saveMonitors(current);
    FakePlasmaApplicator plasma(true);
    {
        MonitorsDialog dialog({first}, AppSettings::loadMonitors(), plasma);
        auto *restore = dialog.findChild<QAction *>("restoreMonitorLayout");
        QVERIFY(!restore->isEnabled());
        dialog.findChild<QDoubleSpinBox *>("width-0")->setValue(620);
        dialog.findChild<QAction *>("saveMonitorLayout")->trigger();
        QVERIFY(restore->isEnabled());
        QCOMPARE(AppSettings::loadMonitors().measurements["a"].millimeters, QSizeF(600, 340));
        dialog.reject();
    }

    current.enabled = false;
    current.measurements.insert("a", {{500, 300}, {50, 40}, false});
    current.measurements.insert("b", {{540, 310}, {620, 5}, false});
    AppSettings::saveMonitors(current);
    const MonitorInfo rotated{"a", "DP-1", QRect(0, 0, 1080, 1920), {340, 600}};
    const MonitorInfo added{"b", "DP-2", QRect(1080, 0, 1920, 1080), {540, 310}};
    MonitorsDialog reopened({rotated, added}, AppSettings::loadMonitors(), plasma);
    auto *restore = reopened.findChild<QAction *>("restoreMonitorLayout");
    QVERIFY(restore->isEnabled());
    restore->trigger();
    const auto restored = reopened.preferences();
    QVERIFY(restored.enabled);
    QCOMPARE(restored.measurements["a"].millimeters, QSizeF(340, 620));
    QCOMPARE(restored.measurements["a"].position, QPointF(12, -7));
    QCOMPARE(restored.measurements["b"].position, current.measurements["b"].position);
    QCOMPARE(restored.measurements["b"].millimeters, current.measurements["b"].millimeters);
    QVERIFY(!AppSettings::loadMonitors().enabled);
    QCOMPARE(AppSettings::loadMonitors().measurements["a"].position, QPointF(50, 40));
}

void SplitImageTest::physicalDialogCalibratesAndRestoresWallpaper() {
    const QList<MonitorInfo> monitors{{"a", "DP-1", QRect(-250, 0, 250, 250), {100, 100}},
                                     {"b", "DP-2", QRect(0, 0, 400, 300), {80, 60}}};
    FakePlasmaApplicator plasma(true);
    plasma.desktopCount = monitors.size();
    MonitorsDialog dialog(monitors, {}, plasma);
    dialog.show();
    auto *show = dialog.findChild<QPushButton *>("calibrationWallpaper");
    auto *end = dialog.findChild<QPushButton *>("endCalibration");
    QVERIFY(!show->isEnabled());
    QVERIFY(end->isHidden());
    dialog.findChild<QCheckBox *>("physicalSizing")->setChecked(true);
    dialog.findChild<QPushButton *>("arrangeMonitors")->click();
    show->click();
    QCOMPARE(plasma.captures, 1);
    QVERIFY(end->isVisible());
    QCOMPARE(plasma.receivedPaths.size(), 2);
    QCOMPARE(plasma.receivedScreens[1].desktopGeometry, monitors[1].desktopGeometry);
    const auto initialPaths = plasma.receivedPaths;
    const QImage left(initialPaths[0]);
    const QImage right(initialPaths[1]);
    QCOMPARE(left.size(), monitors[0].desktopGeometry.size());
    QCOMPARE(right.size(), monitors[1].desktopGeometry.size());
    // Compare the same horizontal guide across panels with different pixel densities.
    QCOMPARE(left.pixelColor(238, 125), right.pixelColor(25, 250));
    QVERIFY(right.pixelColor(25, 250) != right.pixelColor(25, 225));

    auto *table = dialog.findChild<QTableWidget *>();
    auto *top = qobject_cast<QDoubleSpinBox *>(table->cellWidget(1, 5));
    top->setValue(5);
    show->click();
    QCOMPARE(plasma.captures, 1);
    QCOMPARE(plasma.restores, 0);
    const auto updatedPaths = plasma.receivedPaths;
    QVERIFY(updatedPaths[1] != initialPaths[1]);
    const QImage updated(updatedPaths[1]);
    QCOMPARE(updated.pixelColor(25, 225), right.pixelColor(25, 250));
    QVERIFY(updated.pixelColor(25, 250) != right.pixelColor(25, 250));
    QCOMPARE(updated.pixelColor(50, 25), right.pixelColor(50, 50));
    QVERIFY(updated.pixelColor(50, 50) != right.pixelColor(50, 50));

    end->click();
    QVERIFY(end->isHidden());
    QCOMPARE(plasma.restores, 1);
    for (const auto &path : updatedPaths) QVERIFY(!QFileInfo::exists(path));
    show->click();
    QCOMPARE(plasma.captures, 2);
    const auto reopenedPaths = plasma.receivedPaths;
    plasma.restoreSucceeds = false;
    QTimer::singleShot(0, &dialog, [&dialog] {
        if (auto *warning = dialog.findChild<QMessageBox *>()) warning->accept();
    });
    dialog.close();
    QVERIFY(dialog.isVisible());
    QCOMPARE(plasma.restores, 2);
    for (const auto &path : reopenedPaths) QVERIFY(QFileInfo::exists(path));
    plasma.restoreSucceeds = true;
    dialog.close();
    QVERIFY(!dialog.isVisible());
    QCOMPARE(plasma.restores, 3);
    QCOMPARE(plasma.restoredState[0].toObject().value("image").toString(), "old.png");
    for (const auto &path : reopenedPaths) QVERIFY(!QFileInfo::exists(path));
}

void SplitImageTest::physicalLayoutFitsSmallImages() {
    QGraphicsScene scene;
    QImage image(20, 20, QImage::Format_RGB32);
    image.fill(Qt::red);
    auto *parent = scene.addPixmap(QPixmap::fromImage(image));
    MonitorPreferences preferences;
    preferences.enabled = true;
    preferences.measurements.insert("a", {{600, 340}, {-600, 10}, false});
    auto *screens = new ScreensItem(parent, {{"a", "screen", QRect(0, 0, 1920, 1080), {}}}, preferences);
    screens->constrainToParent();
    const auto crop = screens->mapRectToParent(screens->getRectangles().first()->rect());
    QVERIFY(parent->boundingRect().contains(crop));
    QVERIFY(screens->scale() < 0.1);
}

void SplitImageTest::commandLineUsesPhysicalMeasurements() {
    QTemporaryDir temporary;
    const QString configRoot = temporary.filePath("config");
    QSettings settings(configRoot + "/wallpaper-splitter/settings.conf", QSettings::IniFormat);
    settings.setValue("monitors/physicalSizing", true);
    for (const auto &monitor : MonitorLayout::connectedMonitors()) {
        settings.setValue("monitors/" + monitor.id + "/millimeters", QSizeF(100, 50));
        settings.setValue("monitors/" + monitor.id + "/position", QPointF(-100, -20));
        settings.setValue("monitors/" + monitor.id + "/portrait",
                          monitor.desktopGeometry.height() > monitor.desktopGeometry.width());
    }
    settings.sync();
    QImage source(1200, 900, QImage::Format_RGB32);
    source.fill(Qt::cyan);
    const QString sourcePath = temporary.filePath("physical-cli.png");
    QVERIFY(source.save(sourcePath));
    const QString output = temporary.filePath("exports");
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("XDG_CONFIG_HOME", configRoot);
    process.setProcessEnvironment(environment);
    process.setProgram(QCoreApplication::applicationDirPath() + "/wallpaper_splitter");
    process.setArguments({"--destination", output, "--bottom-right", "300,200",
                          "--collision", "replace", "--format", "png", sourcePath});
    process.start();
    QVERIFY(process.waitForFinished());
    QVERIFY2(process.exitCode() == 0, process.readAllStandardError().constData());
    const QImage crop(output + "/physical-cli-1.png");
    QCOMPARE(crop.size(), QSize(300, 150));
    QCOMPARE(crop.pixelColor(100, 100), QColor(Qt::cyan));
}

void SplitImageTest::largestLayoutFit_data() {
    QTest::addColumn<QSize>("imageSize");
    QTest::addColumn<QRectF>("expectedBounds");
    QTest::addColumn<bool>("physical");
    QTest::newRow("wide") << QSize(640, 400) << QRectF(0, 100, 640, 200) << false;
    QTest::newRow("portrait") << QSize(160, 800) << QRectF(0, 375, 160, 50) << false;
    QTest::newRow("height-limited") << QSize(800, 100) << QRectF(240, 0, 320, 100) << false;
    QTest::newRow("tiny") << QSize(16, 10) << QRectF(0, 2.5, 16, 5) << false;
    QTest::newRow("physical-gap") << QSize(640, 400) << QRectF(0, 100, 640, 200) << true;
}

void SplitImageTest::largestLayoutFit() {
    QFETCH(QSize, imageSize);
    QFETCH(QRectF, expectedBounds);
    QFETCH(bool, physical);
    const QList<MonitorInfo> monitors{
        {"a", "A", QRect(-100, -50, 100, 100), {}},
        {"b", "B", QRect(20, 0, 200, 50), {}}};
    MonitorPreferences preferences;
    preferences.enabled = physical;
    preferences.measurements.insert("a", {{100, 100}, {-100, -50}, false});
    preferences.measurements.insert("b", {{200, 50}, {20, 0}, false});
    QGraphicsScene scene;
    QImage source(imageSize, QImage::Format_RGB32);
    source.fill(Qt::cyan);
    auto *parent = scene.addPixmap(QPixmap::fromImage(source));
    auto *screens = new ScreensItem(parent, monitors, preferences);
    screens->fitAsLargeAsPossible();
    QCOMPARE(screens->mapRectToParent(screens->layoutBounds()), expectedBounds);
    const auto rectangles = screens->getRectangles();
    const auto first = screens->mapRectToParent(rectangles[0]->rect());
    const auto second = screens->mapRectToParent(rectangles[1]->rect());
    QCOMPARE(first.width(), second.width() / 2);
    QCOMPARE(first.height(), second.height() * 2);
    QCOMPARE(second.left() - first.right(), first.width() / 5);
    QCOMPARE(second.top() - first.top(), first.height() / 2);
    QVERIFY(parent->boundingRect().contains(first));
    QVERIFY(parent->boundingRect().contains(second));
    // A repeated fit also restores the layout after a manual adjustment.
    screens->setScale(screens->scale() / 2);
    screens->setPos(screens->pos() + QPointF(2, 2));
    screens->fitAsLargeAsPossible();
    QCOMPARE(screens->mapRectToParent(screens->layoutBounds()), expectedBounds);
}

void SplitImageTest::largestFitButtonUsesImageEdges() {
    WallpaperSplitter splitter;
    auto *button = splitter.findChild<QAbstractButton *>("stretchImageButton");
    QVERIFY(button);
    QVERIFY(!button->isEnabled());
    QImage source(1600, 1200, QImage::Format_RGB32);
    source.fill(Qt::red);
    splitter.addImage(source);
    QVERIFY(button->isEnabled());
    button->click();
    auto *view = splitter.findChild<QGraphicsView *>();
    ScreensItem *screens = nullptr;
    for (auto *item : view->scene()->items()) {
        if (auto *candidate = dynamic_cast<ScreensItem *>(item)) screens = candidate;
    }
    QVERIFY(screens);
    const QRectF fitted = screens->mapRectToParent(screens->layoutBounds());
    auto *image = dynamic_cast<ResizableImageItem *>(screens->parentItem());
    QVERIFY(image);
    QCOMPARE(image->image().size(), screens->layoutBounds().size().toSize());
    QCOMPARE(fitted, image->boundingRect());
    QCOMPARE(image->image(), source.scaled(image->image().size(), Qt::IgnoreAspectRatio,
                                         Qt::SmoothTransformation));
}

void SplitImageTest::stretchSpansOriginalImageAcrossScreens() {
    QImage source(60, 60, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixelColor(x, y, QColor(x * 4, y * 4, 0));
    QGraphicsScene scene;
    auto *image = new ResizableImageItem(source);
    scene.addItem(image);
    auto *screens = new ScreensItem(image, {
        {"a", "Left", QRect(-100, -50, 100, 100), {}},
        {"b", "Right", QRect(0, -50, 100, 100), {}}}, {});
    image->setScreenGroup(screens);
    image->stretchToLayout();
    const QImage expected = source.scaled(200, 100, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QCOMPARE(image->image(), expected);
    QList<ScreenCrop> crops;
    for (const auto *rect : screens->getRectangles())
        crops.append({"screen", int(crops.size()) + 1, {},
                      screens->mapRectToParent(rect->rect()).toAlignedRect()});
    QList<CropArtifact> artifacts;
    QVERIFY(OutputService::createCrops(image->image(), crops, &artifacts).success);
    QCOMPARE(artifacts.size(), 2);
    QCOMPARE(artifacts[0].image, expected.copy(0, 0, 100, 100));
    QCOMPARE(artifacts[1].image, expected.copy(100, 0, 100, 100));
    // Fitting again discards manual stretching and uses the original pixels.
    image->beginResize(ResizableImageItem::Corner::BottomRight);
    image->resizeTo(image->mapToScene(QPointF(400, 300)));
    QVERIFY(image->image().size() != expected.size());
    screens->setScale(0.5);
    image->stretchToLayout();
    QCOMPARE(image->image(), expected);
    QCOMPARE(screens->mapRectToParent(screens->layoutBounds()), QRectF(expected.rect()));
}

void SplitImageTest::commandLineLargestFit() {
    QTemporaryDir temporary;
    QImage source(120, 90, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixelColor(x, y, QColor(x, y, 0));
    const QString sourcePath = temporary.filePath("fit.png");
    QVERIFY(source.save(sourcePath));
    const QString configRoot = temporary.filePath("config");
    QSettings settings(configRoot + "/wallpaper-splitter/settings.conf", QSettings::IniFormat);
    settings.setValue("monitors/physicalSizing", true);
    for (const auto &monitor : MonitorLayout::connectedMonitors()) {
        settings.setValue("monitors/" + monitor.id + "/millimeters", QSizeF(100, 50));
        settings.setValue("monitors/" + monitor.id + "/position", QPointF(-100, -20));
        settings.setValue("monitors/" + monitor.id + "/portrait",
                          monitor.desktopGeometry.height() > monitor.desktopGeometry.width());
    }
    settings.sync();
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("XDG_CONFIG_HOME", configRoot);
    process.setProcessEnvironment(environment);
    process.setProgram(QCoreApplication::applicationDirPath() + "/wallpaper_splitter");
    const QString output = temporary.filePath("output");
    process.setArguments({"--stretch-across-screens", "--destination", output, "--format", "png",
                          "--filename-template", "{source}-{number}", sourcePath});
    process.start();
    QVERIFY(process.waitForFinished());
    QVERIFY2(process.exitCode() == 0, process.readAllStandardError().constData());
    const QImage crop(output + "/fit-1.png");
    QCOMPARE(crop, source.scaled(400, 200, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    process.setArguments({"--fill-panorama", "--destination", output, "--format", "png",
                          "--collision", "replace", "--filename-template", "{source}-{number}", sourcePath});
    process.start();
    QVERIFY(process.waitForFinished());
    QVERIFY2(process.exitCode() == 0, process.readAllStandardError().constData());
    const QImage panorama(output + "/fit-1.png");
    QCOMPARE(panorama.size(), QSize(400, 200));
    QVERIFY(qAbs(panorama.pixelColor(200, 100).red() - 60) <= 1);
    QVERIFY(qAbs(panorama.pixelColor(200, 100).green() - 45) <= 1);
    QVERIFY(qAbs(panorama.pixelColor(0, 0).green() - 15) <= 1);
    process.setArguments({"--fill-panorama", "--stretch-across-screens", sourcePath});
    process.start();
    QVERIFY(process.waitForFinished());
    QCOMPARE(process.exitCode(), 2);
    for (const auto &option : {"--top-left", "--bottom-right"}) {
        process.setArguments({"--stretch-across-screens", option, "0,0", sourcePath});
        process.start();
        QVERIFY(process.waitForFinished());
        QCOMPARE(process.exitCode(), 2);
        QVERIFY(process.readAllStandardError().contains("cannot be combined"));
    }
}

void SplitImageTest::panoramaPreservesProportionsAndContinuity() {
    QImage source(300, 200, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixelColor(x, y, QColor(x % 256, y, 80));
    const QList<QRectF> layout{{-100, -10, 100, 100}, {0, -10, 100, 100}, {100, -10, 100, 100}};
    const auto rendered = MonitorLayout::renderPanorama(source, layout);
    QCOMPARE(rendered.convertToFormat(source.format()), source.copy(0, 50, 300, 100));
    const auto portrait = MonitorLayout::renderPanorama(source, {{0, 0, 100, 100}, {0, 100, 100, 100}});
    QCOMPARE(portrait.convertToFormat(source.format()), source.copy(100, 0, 100, 200));
    const auto gapped = MonitorLayout::renderPanorama(source, {{-100, -10, 100, 100}, {10, 0, 190, 100}});
    QCOMPARE(gapped.convertToFormat(source.format()), source.copy(0, 45, 300, 110));
    QVERIFY(MonitorLayout::renderPanorama(source, {}).isNull());
    QVERIFY(MonitorLayout::renderPanorama({}, layout).isNull());
}

void SplitImageTest::panoramaActionRestoresOriginalAndSwitchesBack() {
    WallpaperSplitter splitter;
    QImage source(320, 120, QImage::Format_RGB32);
    source.fill(Qt::cyan);
    splitter.addImage(source);
    auto *view = static_cast<GraphicsView *>(splitter.findChild<QGraphicsView *>());
    QVERIFY(view);
    auto *stretch = splitter.findChild<QAbstractButton *>("stretchImageButton");
    auto *maximize = splitter.findChild<QAbstractButton *>("fillPanoramaButton");
    QVERIFY(stretch && maximize);
    stretch->click();
    maximize->click();
    ResizableImageItem *image = nullptr;
    ScreensItem *screens = nullptr;
    for (auto *item : view->scene()->items()) {
        if (auto *candidate = dynamic_cast<ResizableImageItem *>(item)) image = candidate;
        if (auto *candidate = dynamic_cast<ScreensItem *>(item)) screens = candidate;
    }
    QVERIFY(image && screens);
    const auto layout = MonitorLayout::rectangles(screens->monitors(), AppSettings::loadMonitors());
    QRectF bounds;
    for (const auto &rect : layout) bounds = bounds.united(rect);
    QCOMPARE(image->image().size(), bounds.size().toSize());
    for (int i = 0; i < layout.size(); ++i)
        QCOMPARE(screens->getRectangles()[i]->rect(), layout[i]);
    stretch->click();
    QCOMPARE(image->image().size(), bounds.size().toSize());
    QCOMPARE(image->image(), source.scaled(bounds.size().toSize(), Qt::IgnoreAspectRatio,
                                           Qt::SmoothTransformation));
}

void SplitImageTest::layoutButtonsToggleBackToLoadedState() {
    WallpaperSplitter splitter;
    QImage source(320, 120, QImage::Format_RGB32);
    source.fill(Qt::cyan);
    source.setPixelColor(30, 40, Qt::red);
    splitter.addImage(source);
    auto *view = splitter.findChild<QGraphicsView *>();
    auto *stretch = splitter.findChild<QAbstractButton *>("stretchImageButton");
    auto *panorama = splitter.findChild<QAbstractButton *>("fillPanoramaButton");
    QVERIFY(view && stretch && panorama);
    ResizableImageItem *image = nullptr;
    for (auto *item : view->scene()->items())
        if (auto *candidate = dynamic_cast<ResizableImageItem *>(item)) image = candidate;
    QVERIFY(image);
    const auto cropRectangles = [&] {
        QList<QRectF> result;
        for (auto *item : view->scene()->items()) {
            if (auto *screens = dynamic_cast<ScreensItem *>(item))
                for (const auto *rect : screens->getRectangles())
                    result.append(screens->mapRectToParent(rect->rect()));
        }
        return result;
    };
    const auto originalCrops = cropRectangles();
    const auto originalPosition = image->pos();
    for (auto *button : {stretch, panorama}) {
        QVERIFY(!button->isChecked());
        button->click();
        QVERIFY(button->isChecked());
        image->beginResize(ResizableImageItem::Corner::TopLeft);
        image->resizeTo(image->mapToScene(QPointF(-100, -100)));
        button->click();
        QVERIFY(!stretch->isChecked());
        QVERIFY(!panorama->isChecked());
        QCOMPARE(image->image(), source);
        QCOMPARE(image->pos(), originalPosition);
        QCOMPARE(cropRectangles(), originalCrops);
    }
    stretch->click();
    panorama->click();
    QVERIFY(!stretch->isChecked());
    QVERIFY(panorama->isChecked());
    panorama->click();
    QCOMPARE(image->image(), source);
    QCOMPARE(cropRectangles(), originalCrops);
    stretch->click();
    splitter.addImage(source);
    QVERIFY(!stretch->isChecked());
    QVERIFY(!panorama->isChecked());
    QCOMPARE(cropRectangles(), originalCrops);
}

void SplitImageTest::panoramaPreviewKeepsThreeMonitorsSeparate() {
    QImage source(300, 200, QImage::Format_RGB32);
    source.fill(Qt::blue);
    source.setPixelColor(150, 100, Qt::red);
    const QList<MonitorInfo> monitors{
        {"a", "Left", QRect(-100, -10, 100, 100), {}},
        {"b", "Middle", QRect(0, -10, 100, 100), {}},
        {"c", "Right", QRect(100, -10, 100, 100), {}}};
    QGraphicsScene scene;
    auto *image = new ResizableImageItem(source);
    scene.addItem(image);
    auto *screens = new ScreensItem(image, monitors, {});
    image->setScreenGroup(screens);
    image->fillToLayout();
    QCOMPARE(image->image().size(), QSize(300, 100));
    QList<ScreenCrop> crops;
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(screens->getRectangles()[i]->rect(), QRectF(monitors[i].desktopGeometry));
        const QRect mapped = screens->mapRectToParent(screens->getRectangles()[i]->rect()).toAlignedRect();
        QCOMPARE(mapped, QRect(i * 100, 0, 100, 100));
        crops.append({monitors[i].name, i + 1, monitors[i].desktopGeometry, mapped});
    }
    QList<CropArtifact> artifacts;
    QVERIFY(OutputService::createCrops(image->image(), crops, &artifacts).success);
    for (int i = 0; i < 3; ++i)
        QCOMPARE(artifacts[i].image.convertToFormat(source.format()), source.copy(i * 100, 50, 100, 100));
    const QImage firstRender = image->image();
    image->fillToLayout();
    QCOMPARE(image->image(), firstRender);
    image->beginResize(ResizableImageItem::Corner::BottomRight);
    image->resizeTo(image->mapToScene(QPointF(600, 200)));
    QCOMPARE(image->image(), firstRender.scaled(600, 200, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    image->stretchToLayout();
    QCOMPARE(image->image(), source.scaled(300, 100, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    const QImage gapped = MonitorLayout::renderPanorama(source, {{-100, -10, 100, 100}, {10, 0, 100, 100}});
    QCOMPARE(gapped.size(), QSize(210, 110));
    QCOMPARE(gapped.pixelColor(105, 50), QColor(Qt::blue));
}

QTEST_MAIN(SplitImageTest)
#include "splitimage_test.moc"
