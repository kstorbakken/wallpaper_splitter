#ifndef WALLPAPER_SPLITTER_APPSETTINGS_H
#define WALLPAPER_SPLITTER_APPSETTINGS_H

#include "outputservice.h"
#include "batchsplitter.h"
#include "monitorlayout.h"

#include <optional>

struct UserPreferences {
    bool closeAfterApply{true};
    QString inputDirectory;
    QString exportDirectory;
    QString libraryDirectory;
    int previewSeconds{15};
    BatchLayout batchLayout{BatchLayout::Centered};
    bool batchToLibrary{false};
    CollisionPolicy batchCollisionPolicy{CollisionPolicy::Revision};
    QString fileNameTemplate{QStringLiteral("{source}-{number}")};
    CollisionPolicy collisionPolicy{CollisionPolicy::Ask};
    OutputFormat outputFormat{OutputFormat::Automatic};
    int jpegQuality{90};
};

class AppSettings {
public:
    static UserPreferences load();
    static void save(const UserPreferences &preferences);
    static void reset();
    static MonitorPreferences loadMonitors();
    static void saveMonitors(const MonitorPreferences &preferences);
    static std::optional<MonitorPreferences> loadMonitorRestorePoint();
    static bool saveMonitorRestorePoint(const MonitorPreferences &preferences);
};

#endif
