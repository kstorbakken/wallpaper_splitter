#ifndef WALLPAPER_SPLITTER_SETLIBRARYDIALOG_H
#define WALLPAPER_SPLITTER_SETLIBRARYDIALOG_H
#include <QDialog>
#include <QSet>
#include "setlibrary.h"
class WallpaperSetList;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QCheckBox;

class SetLibraryDialog : public QDialog {
public:
    explicit SetLibraryDialog(QWidget *parent = nullptr, const QString &root = {});
    QString sourceToRecrop() const { return recropSource; }
    const WallpaperSet &setToRecrop() const { return recropSet; }
private:
    SetLibrary library;
    QList<WallpaperSet> entries;
    QSet<QString> layoutMismatches;
    QString recropSource;
    WallpaperSet recropSet;
    WallpaperSetList *list;
    QLabel *previewLabel;
    QLabel *status;
    QLabel *layoutNotice;
    QPushButton *recropButton;
    QPlainTextEdit *details;
    QCheckBox *selectAllCheckBox;
    QPushButton *applyButton;
    QPushButton *lockScreenButton;
    QPushButton *exportButton;
    QPushButton *renameButton;
    QPushButton *deleteButton;
    void refresh(const QString &selectedId = {});
    void select();
    void updateBulkControls();
    void applyLockScreen();
    void openSourceForRecrop();
    QStringList checkedIds() const;
    QStringList actionIds() const;
    const WallpaperSet *actionSet(const QStringList &ids) const;
    void report(const OperationResult &result);
};
#endif
