#include "monitorsdialog.h"
#include "appsettings.h"
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsItem>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace {
QBrush makeCalibrationGrid() {
    constexpr int tileSize = 400;
    constexpr int pixelsPerMillimeter = 4;
    QImage tile(tileSize, tileSize, QImage::Format_RGB32);
    tile.fill(QColor("#131c28"));
    QPainter painter(&tile);
    for (int millimeters = 0; millimeters <= 100; millimeters += 10) {
        const int offset = millimeters * pixelsPerMillimeter;
        const bool major = millimeters % 50 == 0;
        painter.setPen(QPen(major ? QColor("#60ccdf") : QColor("#384f65"), major ? 4 : 2));
        painter.drawLine(offset, 0, offset, tileSize);
        painter.drawLine(0, offset, tileSize, offset);
    }
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#ffbd66"), 5));
    painter.drawLine(0, 0, tileSize, tileSize);
    // Paint the parts of the neighboring diagonals that cross the tile edges.
    painter.drawLine(-tileSize, 0, tileSize, tileSize * 2);
    painter.drawLine(0, -tileSize, tileSize * 2, tileSize);
    painter.end();
    QBrush grid(tile);
    const qreal millimetersPerPixel = 1.0 / pixelsPerMillimeter;
    grid.setTransform(QTransform::fromScale(millimetersPerPixel, millimetersPerPixel));
    return grid;
}
}

MonitorsDialog::MonitorsDialog(const QList<MonitorInfo> &monitors,
        const MonitorPreferences &preferences, PlasmaApplicator &applicator, QWidget *parent)
    : QDialog(parent), monitors(monitors), saved(preferences), calibration(applicator),
      calibrationGrid(makeCalibrationGrid()) {
    setWindowTitle(tr("Monitor Sizes and Positions"));
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    resize(960, 620);
    auto *layout = new QVBoxLayout(this);
    enabled = new QCheckBox(tr("Use physical monitor sizes"), this);
    enabled->setObjectName("physicalSizing");
    enabled->setChecked(preferences.enabled);
    layout->addWidget(enabled);
    auto *help = new QLabel(tr("Enter the diagonal in inches or the visible panel width and height in millimeters. "
        "Left and top locate each panel in millimeters; include any bezel gaps. Increasing top moves a panel down. "
        "Initial positions are estimates from the desktop layout—adjust them to match your desk. "
        "Missing screen dimensions start with a 24-inch estimate."), this);
    help->setWordWrap(true);
    layout->addWidget(help);
    auto *table = new QTableWidget(monitors.size(), 6, this);
    table->setHorizontalHeaderLabels({tr("Monitor"), tr("Diagonal (in)"), tr("Width (mm)"),
                                      tr("Height (mm)"), tr("Left (mm)"), tr("Top (mm)")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setSelectionMode(QAbstractItemView::NoSelection);
    layout->addWidget(table);
    const auto spin = [table](int row, int column, double minimum, double maximum, double value) {
        auto *editor = new QDoubleSpinBox(table);
        editor->setDecimals(1);
        editor->setRange(minimum, maximum);
        editor->setValue(value);
        editor->setKeyboardTracking(false);
        table->setCellWidget(row, column, editor);
        return editor;
    };
    const auto initial = MonitorLayout::measurements(monitors, preferences);
    for (int i = 0; i < monitors.size(); ++i) {
        const auto &monitor = monitors[i];
        const auto measurement = initial[i];
        auto *name = new QTableWidgetItem(monitor.displayName.isEmpty() ? monitor.name : monitor.displayName);
        name->setFlags(Qt::ItemIsEnabled);
        name->setToolTip(tr("Desktop: %1 × %2. Verify reported dimensions before enabling physical sizing.")
                            .arg(monitor.desktopGeometry.width()).arg(monitor.desktopGeometry.height()));
        table->setItem(i, 0, name);
        const auto size = measurement.millimeters;
        rows.append({spin(i, 1, 1, 250, std::hypot(size.width(), size.height()) / 25.4),
                     spin(i, 2, 10, 5000, size.width()), spin(i, 3, 10, 5000, size.height()),
                     spin(i, 4, -20000, 20000, measurement.position.x()),
                     spin(i, 5, -20000, 20000, measurement.position.y())});
        const auto &row = rows.last();
        row.diagonal->setObjectName(QStringLiteral("diagonal-%1").arg(i));
        row.width->setObjectName(QStringLiteral("width-%1").arg(i));
        row.height->setObjectName(QStringLiteral("height-%1").arg(i));
        connect(row.diagonal, &QDoubleSpinBox::valueChanged, this, [this, i](double inches) {
            const auto size = MonitorLayout::sizeFromDiagonal(inches, this->monitors[i].desktopGeometry.size());
            const QSignalBlocker blockWidth(rows[i].width), blockHeight(rows[i].height);
            rows[i].width->setValue(size.width());
            rows[i].height->setValue(size.height());
            updatePreview();
        });
        const auto dimensionsChanged = [this, i] {
            const QSignalBlocker block(rows[i].diagonal);
            rows[i].diagonal->setValue(std::hypot(rows[i].width->value(), rows[i].height->value()) / 25.4);
            updatePreview();
        };
        connect(row.width, &QDoubleSpinBox::valueChanged, this, dimensionsChanged);
        connect(row.height, &QDoubleSpinBox::valueChanged, this, dimensionsChanged);
        connect(row.left, &QDoubleSpinBox::valueChanged, this, [this] { updatePreview(); });
        connect(row.top, &QDoubleSpinBox::valueChanged, this, [this] { updatePreview(); });
    }
    // Give the preview the space below the populated rows. Larger tables can scroll.
    int tableHeight = table->horizontalHeader()->sizeHint().height() + 2 * table->frameWidth();
    for (int i = 0; i < qMin(table->rowCount(), 5); ++i) tableHeight += table->rowHeight(i);
    table->setMaximumHeight(tableHeight);
    auto *arrangeButton = new QPushButton(tr("Reset Monitor Positions"), this);
    arrangeButton->setObjectName("arrangeMonitors");
    arrangeButton->setAutoDefault(false);
    arrangeButton->setToolTip(tr("Set Left and Top to arrange monitors in a row with their tops aligned and no gaps."));
    connect(arrangeButton, &QPushButton::clicked, this, &MonitorsDialog::arrange);
    auto *actions = new QHBoxLayout;
    actions->addWidget(arrangeButton);
    auto *savedLayout = new QPushButton(tr("Saved Layout"), this);
    savedLayout->setAutoDefault(false);
    savedLayout->setToolTip(tr("Save or restore a separate copy of the monitor measurements."));
    auto *savedLayoutMenu = new QMenu(savedLayout);
    savedLayout->setMenu(savedLayoutMenu);
    auto *saveLayoutAction = savedLayoutMenu->addAction(tr("Save Current Layout"));
    saveLayoutAction->setObjectName("saveMonitorLayout");
    auto *restoreLayoutAction = savedLayoutMenu->addAction(tr("Restore Saved Layout"));
    restoreLayoutAction->setObjectName("restoreMonitorLayout");
    restoreLayoutAction->setEnabled(AppSettings::loadMonitorRestorePoint().has_value());
    connect(savedLayoutMenu, &QMenu::aboutToShow, this, [restoreLayoutAction] {
        restoreLayoutAction->setEnabled(AppSettings::loadMonitorRestorePoint().has_value());
    });
    connect(saveLayoutAction, &QAction::triggered, this, [this, restoreLayoutAction] {
        if (AppSettings::saveMonitorRestorePoint(this->preferences())) {
            restoreLayoutAction->setEnabled(true);
        } else {
            QMessageBox::warning(this, tr("Saved Layout"), tr("Could not save the monitor layout."));
        }
    });
    connect(restoreLayoutAction, &QAction::triggered, this, [this] {
        if (const auto restorePoint = AppSettings::loadMonitorRestorePoint()) restoreLayout(*restorePoint);
    });
    actions->addWidget(savedLayout);
    calibrationButton = new QPushButton(this);
    calibrationButton->setObjectName("calibrationWallpaper");
    calibrationButton->setAutoDefault(false);
    connect(calibrationButton, &QPushButton::clicked, this, &MonitorsDialog::showCalibration);
    actions->addWidget(calibrationButton);
    endCalibrationButton = new QPushButton(tr("End Calibration"), this);
    endCalibrationButton->setObjectName("endCalibration");
    endCalibrationButton->setAutoDefault(false);
    connect(endCalibrationButton, &QPushButton::clicked, this, &MonitorsDialog::endCalibration);
    actions->addWidget(endCalibrationButton);
    actions->addStretch();
    layout->addLayout(actions);
    calibrationHelp = new QLabel(this);
    calibrationHelp->setWordWrap(true);
    layout->addWidget(calibrationHelp);
    connect(enabled, &QCheckBox::toggled, this, &MonitorsDialog::updateCalibrationControls);
    updateCalibrationControls();
    preview = new QGraphicsView(this);
    preview->setObjectName("monitorLayoutPreview");
    preview->setScene(new QGraphicsScene(preview));
    preview->setMinimumHeight(180);
    preview->setInteractive(false);
    preview->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    preview->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    preview->viewport()->setMouseTracking(true);
    preview->viewport()->installEventFilter(this);
    for (int i = 0; i < rows.size(); ++i) {
        auto *outline = preview->scene()->addRect(panelRect(i));
        auto *label = new QGraphicsSimpleTextItem(panelLabel(i), outline);
        previewPanels.append({outline, label});
    }
    layout->addWidget(preview, 1);
    auto *note = new QLabel(tr("Drag a monitor to adjust Left and Top. Hold Shift while dragging for finer movement."), this);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    auto *guide = buttons->addButton(tr("How to line up monitors"), QDialogButtonBox::HelpRole);
    guide->setIcon(QIcon::fromTheme(QStringLiteral("help-contextual"),
                                   style()->standardIcon(QStyle::SP_DialogHelpButton)));
    connect(guide, &QPushButton::clicked, this, [this] {
        QMessageBox help(this);
        help.setWindowTitle(tr("Lining Up Wallpapers"));
        help.setTextFormat(Qt::RichText);
        help.setText(tr(
            "<b>Same physical size, different resolutions</b>"
            "<p>For example, two 27-inch 16:9 monitors, one 1920 × 1080 and one 3840 × 2160: "
            "enter 27 inches for both. Their wallpaper areas will be the same physical size, "
            "so objects stay the same size as they cross between screens.</p>"
            "<ol><li>Enable <b>Use physical monitor sizes</b>.</li>"
            "<li>To keep a copy before experimenting, choose <b>Saved Layout → Save Current Layout</b>.</li>"
            "<li>Enter each panel's diagonal, or measure its visible width and height (excluding the frame). "
            "Equal diagonals give equal dimensions only when the aspect ratios match.</li>"
            "<li>For side-by-side monitors, <b>Reset Monitor Positions</b> sets their tops to 0 "
            "and places them in a row with no gaps.</li>"
            "<li>Drag the monitors or edit <b>Left</b> and <b>Top</b> to match your desk. "
            "Hold <b>Shift</b> while dragging for finer movement. "
            "These are positions in millimeters, measured from a common origin.</li>"
            "<li>Use <b>Show Calibration Wallpaper</b> to check the grid and diagonal guides across the "
            "bezels. After editing, click <b>Update Calibration Wallpaper</b> to see the changes on your desktop.</li>"
            "<li>Click <b>OK</b>, review the crop overlay, then apply the wallpaper.</li></ol>"
            "<b>Bezel gaps and uneven heights</b>"
            "<p>If the left panel is 600 mm wide and the gap between visible panels is 12 mm, "
            "set the left panel's Left to 0 and the right panel's Left to 612. "
            "Include both bezels in that gap; the corresponding strip of wallpaper is hidden.</p>"
            "<p>With the left panel's Top at 0, set the right panel's Top to −10 if it sits 10 mm higher, "
            "or 10 if it sits 10 mm lower. This also helps monitors with identical resolutions.</p>"));
        help.exec();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    QTimer::singleShot(0, this, [this] { updatePreview(); });
}

MonitorPreferences MonitorsDialog::preferences() const {
    auto result = saved; // Keep measurements for temporarily disconnected displays.
    result.enabled = enabled->isChecked();
    for (int i = 0; i < rows.size(); ++i) {
        const auto &row = rows[i];
        result.measurements.insert(monitors[i].id,
            {{row.width->value(), row.height->value()}, {row.left->value(), row.top->value()},
             monitors[i].desktopGeometry.height() > monitors[i].desktopGeometry.width()});
    }
    return result;
}

void MonitorsDialog::arrange() {
    QList<int> order;
    for (int i = 0; i < monitors.size(); ++i) order.append(i);
    std::stable_sort(order.begin(), order.end(), [this](int a, int b) {
        return monitors[a].desktopGeometry.x() < monitors[b].desktopGeometry.x();
    });
    double left = 0;
    for (int i : order) {
        const QSignalBlocker blockLeft(rows[i].left), blockTop(rows[i].top);
        rows[i].left->setValue(left);
        rows[i].top->setValue(0);
        left += rows[i].width->value();
    }
    updatePreview();
}

void MonitorsDialog::restoreLayout(const MonitorPreferences &restorePoint) {
    saved = preferences();
    saved.enabled = restorePoint.enabled;
    // Keep current measurements for displays that weren't part of the saved layout.
    for (auto it = restorePoint.measurements.cbegin(); it != restorePoint.measurements.cend(); ++it)
        saved.measurements.insert(it.key(), it.value());
    const auto restored = MonitorLayout::measurements(monitors, saved);
    enabled->setChecked(saved.enabled);
    for (int i = 0; i < rows.size(); ++i) {
        const auto &row = rows[i];
        const auto &measurement = restored[i];
        const QSignalBlocker blockDiagonal(row.diagonal), blockWidth(row.width), blockHeight(row.height),
                             blockLeft(row.left), blockTop(row.top);
        row.width->setValue(measurement.millimeters.width());
        row.height->setValue(measurement.millimeters.height());
        row.diagonal->setValue(std::hypot(row.width->value(), row.height->value()) / 25.4);
        row.left->setValue(measurement.position.x());
        row.top->setValue(measurement.position.y());
    }
    updatePreview();
}

QRectF MonitorsDialog::panelRect(int index) const {
    const auto &row = rows[index];
    return {row.left->value(), row.top->value(), row.width->value(), row.height->value()};
}

QString MonitorsDialog::panelLabel(int index) const {
    return QString::number(index + 1) + "  " + monitors[index].name;
}

int MonitorsDialog::panelAt(const QPointF &position) const {
    for (int i = previewPanels.size() - 1; i >= 0; --i) {
        if (previewPanels[i].outline->rect().contains(position)) return i;
    }
    return -1;
}

void MonitorsDialog::showCalibration() {
    QList<CropArtifact> artifacts;
    for (int i = 0; i < monitors.size(); ++i) {
        const auto &monitor = monitors[i];
        QSize size = monitor.desktopGeometry.size();
        if (qMax(size.width(), size.height()) > 1920) size.scale(1920, 1920, Qt::KeepAspectRatio);
        QImage image(size, QImage::Format_RGB32);
        if (image.isNull()) {
            QMessageBox::warning(this, tr("Calibration Wallpaper"), tr("Could not create a calibration image."));
            return;
        }
        const QRectF panel = panelRect(i);
        QPainter painter(&image);
        painter.save();
        // Use a shared millimeter origin so neighboring guides match through bezel gaps.
        painter.scale(image.width() / panel.width(), image.height() / panel.height());
        painter.translate(-panel.x(), -panel.y());
        painter.fillRect(panel, calibrationGrid);
        painter.restore();

        if (qMin(size.width(), size.height()) >= 48) {
            auto font = painter.font();
            font.setPixelSize(qBound(12, qMin(size.width(), size.height()) / 20, 36));
            painter.setFont(font);
            const QString label = painter.fontMetrics().elidedText(panelLabel(i), Qt::ElideRight, size.width() - 24);
            QRect labelRect = painter.fontMetrics().boundingRect(label).adjusted(-10, -6, 10, 6);
            labelRect.moveCenter(image.rect().center());
            painter.fillRect(labelRect, QColor("#131c28"));
            painter.setPen(Qt::white);
            painter.drawText(labelRect, Qt::AlignCenter, label);
        }
        painter.end();
        artifacts.append({{monitor.name, i + 1, monitor.desktopGeometry, image.rect()}, image, {}, {}});
    }
    const auto result = calibration.showCrops(artifacts);
    updateCalibrationControls();
    updatePreview();
    if (!result.success) QMessageBox::warning(this, tr("Calibration Wallpaper"), result.message);
}

bool MonitorsDialog::endCalibration() {
    const auto result = calibration.finish();
    if (!result.success) {
        QMessageBox::warning(this, tr("Calibration Wallpaper"), result.message);
        return false;
    }
    updateCalibrationControls();
    updatePreview();
    return true;
}

void MonitorsDialog::updateCalibrationControls() {
    const bool active = calibration.active();
    calibrationButton->setText(active ? tr("Update Calibration Wallpaper") : tr("Show Calibration Wallpaper"));
    calibrationButton->setEnabled(enabled->isChecked() && !monitors.isEmpty());
    endCalibrationButton->setVisible(active);
    if (active && enabled->isChecked()) {
        calibrationHelp->setText(tr("Check the guides across the bezels. Click Update Calibration Wallpaper after editing. "
                                    "End Calibration or close this dialog to restore your wallpaper."));
    } else if (active) {
        calibrationHelp->setText(tr("Re-enable physical monitor sizes to update the guides. "
                                    "End Calibration or close this dialog to restore your wallpaper."));
    } else {
        calibrationHelp->setText(enabled->isChecked()
            ? tr("Show a temporary desktop wallpaper with a 10 mm grid and diagonal alignment guides.")
            : tr("Enable physical monitor sizes to use the calibration wallpaper."));
    }
}

void MonitorsDialog::updatePreview(bool keepFraming) {
    auto *scene = preview->scene();
    const bool active = calibration.active();
    for (int i = 0; i < previewPanels.size(); ++i) {
        const auto &panel = previewPanels[i];
        const QRectF rect = panelRect(i);
        const QColor color = QColor::fromHsv((i * 75 + 200) % 360, 90, 200);
        const bool dragging = i == draggedPanel;
        QPen border(dragging ? palette().highlight().color() : palette().text().color());
        border.setCosmetic(true);
        border.setWidth(dragging ? 2 : 1);
        // Keep the item origin fixed so the calibration grid stays in scene coordinates.
        panel.outline->setRect(rect);
        panel.outline->setPen(border);
        panel.outline->setBrush(active ? calibrationGrid : QBrush(color));
        panel.outline->setZValue(dragging ? 1 : 0);
        const auto labelBounds = panel.label->boundingRect();
        panel.label->setBrush(active ? Qt::white : Qt::black);
        panel.label->setScale(qMin(1.0, rect.width() / qMax(1.0, labelBounds.width())));
        panel.label->setPos(rect.center() - labelBounds.center() * panel.label->scale());
    }
    // Updating the view transform mid-drag would change the position under the cursor.
    if (draggedPanel >= 0) return;
    const auto bounds = scene->itemsBoundingRect();
    const auto viewportArea = preview->viewport()->rect().adjusted(2, 2, -2, -2);
    if (keepFraming && preview->mapToScene(viewportArea).boundingRect().contains(bounds)) return;
    const qreal margin = qMax(bounds.width(), bounds.height()) * 0.015;
    scene->setSceneRect(bounds.adjusted(-margin, -margin, margin, margin));
    preview->fitInView(scene->sceneRect(), Qt::KeepAspectRatio);
}

void MonitorsDialog::done(int result) {
    if (!calibration.active() || endCalibration()) QDialog::done(result);
}

bool MonitorsDialog::eventFilter(QObject *watched, QEvent *event) {
    if (!preview || watched != preview->viewport()) return QDialog::eventFilter(watched, event);
    auto *viewport = preview->viewport();
    const auto scenePosition = [this](const QMouseEvent *mouse) {
        return preview->viewportTransform().inverted().map(mouse->position());
    };
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton) break;
        preview->setFocus(Qt::MouseFocusReason);
        lastDragPosition = scenePosition(mouse);
        draggedPanel = panelAt(lastDragPosition);
        if (draggedPanel < 0) break;
        draggedTopLeft = panelRect(draggedPanel).topLeft();
        viewport->setCursor(Qt::ClosedHandCursor);
        updatePreview();
        return true;
    }
    case QEvent::MouseMove: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const QPointF position = scenePosition(mouse);
        if (draggedPanel < 0) {
            viewport->setCursor(panelAt(position) >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
            break;
        }
        const qreal speed = mouse->modifiers().testFlag(Qt::ShiftModifier) ? 0.25 : 1.0;
        const QPointF topLeft = draggedTopLeft + (position - lastDragPosition) * speed;
        lastDragPosition = position;
        const auto &row = rows[draggedPanel];
        draggedTopLeft = {qBound(row.left->minimum(), topLeft.x(), row.left->maximum()),
                          qBound(row.top->minimum(), topLeft.y(), row.top->maximum())};
        // Accumulate movement before rounding it to the editors' precision.
        const QSignalBlocker blockLeft(row.left), blockTop(row.top);
        row.left->setValue(draggedTopLeft.x());
        row.top->setValue(draggedTopLeft.y());
        updatePreview();
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (draggedPanel < 0 || static_cast<QMouseEvent *>(event)->button() != Qt::LeftButton) break;
        draggedPanel = -1;
        updatePreview(true);
        viewport->setCursor(panelAt(scenePosition(static_cast<QMouseEvent *>(event))) >= 0
                            ? Qt::OpenHandCursor : Qt::ArrowCursor);
        return true;
    case QEvent::UngrabMouse:
    case QEvent::Hide:
        if (draggedPanel < 0) break;
        draggedPanel = -1;
        viewport->unsetCursor();
        updatePreview(true);
        break;
    default:
        break;
    }
    return QDialog::eventFilter(watched, event);
}

void MonitorsDialog::resizeEvent(QResizeEvent *event) {
    QDialog::resizeEvent(event);
    if (preview != nullptr) QTimer::singleShot(0, this, [this] { updatePreview(); });
}
