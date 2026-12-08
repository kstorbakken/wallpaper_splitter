#ifndef WALLPAPER_SPLITTER_MONITORSDIALOG_H
#define WALLPAPER_SPLITTER_MONITORSDIALOG_H
#include <QDialog>
#include <QBrush>
#include "monitorlayout.h"
#include "wallpaperpreview.h"
class QCheckBox;
class QDoubleSpinBox;
class QGraphicsRectItem;
class QGraphicsSimpleTextItem;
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
    struct PreviewPanel {
        QGraphicsRectItem *outline;
        QGraphicsSimpleTextItem *label;
    };
    QList<MonitorInfo> monitors;
    MonitorPreferences saved;
    QList<Editors> rows;
    QCheckBox *enabled;
    QGraphicsView *preview{};
    QList<PreviewPanel> previewPanels;
    int draggedPanel{-1};
    QPointF lastDragPosition;
    QPointF draggedTopLeft;
    WallpaperPreview calibration;
    QBrush calibrationGrid;
    QPushButton *calibrationButton{};
    QPushButton *endCalibrationButton{};
    QLabel *calibrationHelp{};
    QRectF panelRect(int index) const;
    QString panelLabel(int index) const;
    int panelAt(const QPointF &position) const;
    void updatePreview(bool keepFraming = false);
    void arrange();
    void restoreLayout(const MonitorPreferences &restorePoint);
    void showCalibration();
    bool endCalibration();
    void updateCalibrationControls();
protected:
    void done(int result) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
};
#endif
