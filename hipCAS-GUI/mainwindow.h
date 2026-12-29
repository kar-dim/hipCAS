#pragma once

#include "BackendManager.h"
#include "FilterControls.h"
#include "ImageCompareView.h"
#include "ImageProcessing.h"
#include "OutputQualityControl.h"
#include <QAction>
#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QString>
#include <QTimer>

class MainWindow : public QMainWindow {
    Q_OBJECT

  public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

  protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private slots:
    void openImageDialog();
    void saveImage();
    void openBatchDialog();
    void onGpuChanged(int index);
    void onReset();
    void onSplitToggled(bool checked);
    void onZoomChanged(double zoom);
    void performProcessing();

  private:
    const QString m_imageFilter{"Images (*.png *.jpg *.jpeg *.bmp *.webp *.tiff *.tif)"};

    void setupMenu();
    void setupControls();
    void openImageFromPath(const QString& fileName);
    void scheduleProcessing();
    void showProcessedImage(const QImage& image, float gpuTimeMs);
    void updateStatusBar();
    void setControlsEnabled(bool enabled);

    BackendManager m_backendManager;
    ScopedCasContext m_ctx;
    int m_currentGpuIndex = -1;

    LoadedImage m_input;          // empty if no image is open
    QImage m_processedImage;      // null if last run failed
    bool m_inputUploaded = false; // true when m_ctx holds m_input
    float m_lastGpuTimeMs = 0.0f;

    ImageCompareView* m_imageView = nullptr;
    QComboBox* m_gpuCombo = nullptr;
    FilterControls* m_filterControls = nullptr;
    QPushButton* m_resetBtn = nullptr;
    QPushButton* m_splitBtn = nullptr;
    QPushButton* m_fitBtn = nullptr;
    QPushButton* m_actualBtn = nullptr;
    QPushButton* m_batchBtn = nullptr;

    QAction* m_saveAction = nullptr;
    OutputQualityControl* m_outputQuality = nullptr;
    QAction* m_splitAction = nullptr;
    QLabel* m_statusLabel = nullptr;
    QTimer* m_throttleTimer = nullptr;
};
