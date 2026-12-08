#ifndef WALLPAPER_SPLITTER_MONITORSDIALOG_H
#define WALLPAPER_SPLITTER_MONITORSDIALOG_H
#include <QDialog>
#include <QBrush>
#include "monitorlayout.h"
#include "wallpaperpreview.h"
class QCheckBox;
class QDoubleSpinBox;
class QGraphicsView;
class QLabel;
class QPushButton;

class MonitorsDialog : public QDialog {
public:
    MonitorsDialog(const QList<MonitorInfo> &monitors, const MonitorPreferences &preferences,
                   PlasmaApplicator &applicator, QWidget *parent = nullptr);
    MonitorPreferences preferences() const;
private:
    struct Editors {
        QDoubleSpinBox *diagonal;
        QDoubleSpinBox *width;
        QDoubleSpinBox *height;
        QDoubleSpinBox *left;
        QDoubleSpinBox *top;
    };
    QList<MonitorInfo> monitors;
    MonitorPreferences saved;
    QList<Editors> rows;
    QCheckBox *enabled;
    QGraphicsView *preview{};
    WallpaperPreview calibration;
    QBrush calibrationGrid;
    QPushButton *calibrationButton{};
    QPushButton *endCalibrationButton{};
    QLabel *calibrationHelp{};
    QRectF panelRect(int index) const;
    QString panelLabel(int index) const;
    void updatePreview();
    void arrange();
    void showCalibration();
    bool endCalibration();
    void updateCalibrationControls();
protected:
    void done(int result) override;
    void resizeEvent(QResizeEvent *event) override;
};
#endif
