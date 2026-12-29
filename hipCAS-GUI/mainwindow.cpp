#include "mainwindow.h"
#include "BatchDialog.h"
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <cmath>
#include <utility>

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent), m_throttleTimer(new QTimer(this)) {
    setWindowTitle("hipCAS - AMD FSR");
    setAcceptDrops(true);

    m_throttleTimer->setSingleShot(true);
    connect(m_throttleTimer, &QTimer::timeout, this, &MainWindow::performProcessing);

    m_backendManager.loadBackends(QCoreApplication::applicationDirPath());
    if (m_backendManager.devices().empty()) {
        QString msg = "No compatible GPU backend plugins (hipCAS-CUDA.dll / hipCAS-AMD.dll) or GPUs were found.";
        if (!m_backendManager.loadWarnings().isEmpty())
            msg += "\n\n" + m_backendManager.loadWarnings().join("\n");
        QMessageBox::critical(this, "Initialization Error", msg);
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        return;
    }

    setupMenu();
    setupControls();

    onGpuChanged(0);
    setControlsEnabled(false);
    updateStatusBar();
    if (!m_backendManager.loadWarnings().isEmpty())
        statusBar()->showMessage(m_backendManager.loadWarnings().join("  "), 15000);

    qApp->installEventFilter(this);
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
    m_ctx.reset();
}

void MainWindow::setupMenu() {
    QMenu* fileMenu = menuBar()->addMenu("&File");
    QAction* openAction = fileMenu->addAction("&Open Image...", this, &MainWindow::openImageDialog);
    openAction->setShortcut(QKeySequence::Open);

    m_saveAction = fileMenu->addAction("&Save Image...", this, &MainWindow::saveImage);
    m_saveAction->setShortcut(QKeySequence::Save);
    m_saveAction->setEnabled(false);

    QMenu* qualityMenu = fileMenu->addMenu("JPEG/WebP &Quality");
    m_outputQuality = new OutputQualityControl(qualityMenu);
    m_outputQuality->layout()->setContentsMargins(12, 6, 12, 6);
    auto* qualityAction = new QWidgetAction(qualityMenu);
    qualityAction->setDefaultWidget(m_outputQuality);
    qualityMenu->addAction(qualityAction);

    QAction* batchAction = fileMenu->addAction("&Batch Process Folder...", this, &MainWindow::openBatchDialog);
    batchAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));

    fileMenu->addSeparator();
    QAction* exitAction = fileMenu->addAction("E&xit", qApp, &QApplication::quit);
    exitAction->setShortcut(QKeySequence::Quit);

    QMenu* viewMenu = menuBar()->addMenu("&View");
    QAction* zoomInAction = viewMenu->addAction("Zoom &In", this, [this]() { m_imageView->zoomStep(1.2); });
    zoomInAction->setShortcut(QKeySequence::ZoomIn);

    QAction* zoomOutAction = viewMenu->addAction("Zoom &Out", this, [this]() { m_imageView->zoomStep(1.0 / 1.2); });
    zoomOutAction->setShortcut(QKeySequence::ZoomOut);

    QAction* fitAction = viewMenu->addAction("&Fit to Window", this, [this]() { m_imageView->fitToWindow(); });
    fitAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));

    QAction* actualAction = viewMenu->addAction("&Actual Size (1:1)", this, [this]() { m_imageView->zoomOriginal1to1(); });
    actualAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_1));

    viewMenu->addSeparator();
    m_splitAction = viewMenu->addAction("&Split Compare");
    m_splitAction->setCheckable(true);
    m_splitAction->setChecked(true);
    connect(m_splitAction, &QAction::toggled, this, &MainWindow::onSplitToggled);

    QMenu* helpMenu = menuBar()->addMenu("&Help");
    helpMenu->addAction("About &Qt", qApp, &QApplication::aboutQt);
}

void MainWindow::setupControls() {
    auto* central = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(8, 6, 8, 6);
    rootLayout->setSpacing(6);

    auto* row1 = new QHBoxLayout();
    row1->setSpacing(10);

    row1->addWidget(new QLabel("GPU:", central));
    m_gpuCombo = new QComboBox(central);
    m_gpuCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_gpuCombo->setMinimumWidth(310);
    for (const auto& dev : m_backendManager.devices())
        m_gpuCombo->addItem(dev.displayLabel);
    row1->addWidget(m_gpuCombo);

    auto* row2 = new QHBoxLayout();
    row2->setSpacing(8);

    m_filterControls = new FilterControls(row1, row2, FilterSettings{}, central);
    row1->addStretch(1);
    rootLayout->addLayout(row1);

    m_resetBtn = new QPushButton("Reset", central);
    m_resetBtn->setToolTip("Reset sharpness to 0.50, radius to 1 px, upscale to 1.0x");
    row2->addWidget(m_resetBtn);

    row2->addSpacing(8);

    m_splitBtn = new QPushButton("Split Compare", central);
    m_splitBtn->setCheckable(true);
    m_splitBtn->setChecked(true);
    m_splitBtn->setToolTip("Drag the orange divider to compare Original vs AMD FSR (or hold Space to view Original)");
    row2->addWidget(m_splitBtn);

    m_fitBtn = new QPushButton("Fit", central);
    m_fitBtn->setToolTip("Fit image to window (Ctrl+0)");
    row2->addWidget(m_fitBtn);

    m_actualBtn = new QPushButton("1:1", central);
    m_actualBtn->setToolTip("Zoom to native 100% pixels (Ctrl+1)");
    row2->addWidget(m_actualBtn);

    m_batchBtn = new QPushButton("Batch...", central);
    m_batchBtn->setToolTip("Batch process a folder asynchronously across multiple GPU streams (Ctrl+B)");
    row2->addWidget(m_batchBtn);

    rootLayout->addLayout(row2);

    m_imageView = new ImageCompareView(central);
    rootLayout->addWidget(m_imageView, 1);

    setCentralWidget(central);

    m_statusLabel = new QLabel(this);
    statusBar()->addPermanentWidget(m_statusLabel, 1);

    connect(m_gpuCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::onGpuChanged);
    connect(m_filterControls, &FilterControls::changed, this, &MainWindow::scheduleProcessing);
    connect(m_resetBtn, &QPushButton::clicked, this, &MainWindow::onReset);
    connect(m_splitBtn, &QPushButton::toggled, this, &MainWindow::onSplitToggled);
    connect(m_fitBtn, &QPushButton::clicked, this, [this]() { m_imageView->fitToWindow(); });
    connect(m_actualBtn, &QPushButton::clicked, this, [this]() { m_imageView->zoomOriginal1to1(); });
    connect(m_batchBtn, &QPushButton::clicked, this, &MainWindow::openBatchDialog);
    connect(m_imageView, &ImageCompareView::zoomChanged, this, &MainWindow::onZoomChanged);
}

void MainWindow::setControlsEnabled(const bool enabled) {
    m_saveAction->setEnabled(enabled);
    m_filterControls->setEnabled(enabled);
    m_resetBtn->setEnabled(enabled);
    m_splitBtn->setEnabled(enabled);
    m_fitBtn->setEnabled(enabled);
    m_actualBtn->setEnabled(enabled);
}

void MainWindow::openImageDialog() {
    const QString fileName = QFileDialog::getOpenFileName(this, "Open Image", QString(), m_imageFilter);
    if (!fileName.isEmpty())
        openImageFromPath(fileName);
}

void MainWindow::openImageFromPath(const QString& fileName) {
    QString err;
    LoadedImage loaded = ImageProcessing::load(fileName, err);
    if (loaded.image.isNull()) {
        QMessageBox::critical(this, "Open Image", QString("Failed to open image:\n%1\n\n").arg(fileName) + err);
        return;
    }

    // swap m_input only after processing succeeds to keep split view in sync
    const FilterSettings settings = m_filterControls->settings();
    QImage processed = loaded.image;
    float gpuTimeMs = 0.0f;
    m_inputUploaded = false;
    if (settings.changesImage(loaded.image.size())) {
        processed = ImageProcessing::applyFilter(m_ctx, loaded.image, true, settings, gpuTimeMs, err);
        if (processed.isNull()) {
            QMessageBox::critical(this, "Processing Error", err);
            return;
        }
        m_inputUploaded = true;
    }
    m_throttleTimer->stop();
    m_input = std::move(loaded);
    m_imageView->setOriginalImage(m_input.image);
    showProcessedImage(processed, gpuTimeMs);
    setControlsEnabled(true);
}

void MainWindow::saveImage() {
    if (m_throttleTimer->isActive()) { // flush pending slider update
        m_throttleTimer->stop();
        performProcessing();
    }
    if (m_processedImage.isNull())
        return;

    const QString fileName = QFileDialog::getSaveFileName(this, "Save Image", QString(), m_imageFilter);
    if (fileName.isEmpty())
        return;

    QString err;
    if (!ImageProcessing::save(m_processedImage, m_input.hasAlpha, fileName, m_outputQuality->value(), err))
        QMessageBox::critical(this, "Save Image", "Failed to save the image:\n" + err);
    else
        statusBar()->showMessage(QString("Saved %1").arg(QFileInfo(fileName).fileName()), 3000);
}

void MainWindow::openBatchDialog() {
    if (m_currentGpuIndex < 0 || m_currentGpuIndex >= static_cast<int>(m_backendManager.devices().size()))
        return;

    BatchDialog dlg(m_backendManager, m_currentGpuIndex, m_filterControls->settings(), this);
    dlg.exec();
    m_outputQuality->reload();
}

void MainWindow::onGpuChanged(const int index) {
    if (index < 0 || index >= static_cast<int>(m_backendManager.devices().size()))
        return;
    if (index == m_currentGpuIndex && m_ctx.isValid())
        return;

    // switch m_ctx only after new GPU processes current image
    const GpuTarget& target = m_backendManager.devices()[static_cast<size_t>(index)];
    const FilterSettings settings = m_filterControls->settings();
    const bool process = !m_input.image.isNull() && settings.changesImage(m_input.image.size());
    ScopedCasContext newCtx;
    QImage processed = m_input.image;
    float gpuTimeMs = 0.0f;
    QString err;
    bool ok = newCtx.initializeFor(m_backendManager, target, &err);
    if (ok && process) {
        processed = ImageProcessing::applyFilter(newCtx, m_input.image, true, settings, gpuTimeMs, err);
        ok = !processed.isNull();
    }
    if (!ok) {
        QMessageBox::critical(this, "GPU Switch Failed", QString("Could not use %1:\n%2").arg(target.displayLabel, err));
        const QSignalBlocker blocker(m_gpuCombo);
        m_gpuCombo->setCurrentIndex(m_currentGpuIndex);
        return;
    }

    m_ctx = std::move(newCtx);
    m_currentGpuIndex = index;
    m_inputUploaded = process;
    if (m_input.image.isNull()) {
        updateStatusBar();
    } else {
        m_throttleTimer->stop();
        showProcessedImage(processed, gpuTimeMs);
    }
}

void MainWindow::onReset() {
    m_filterControls->setSettings(FilterSettings{});
    performProcessing();
}

void MainWindow::onSplitToggled(const bool checked) {
    {
        const QSignalBlocker b1(m_splitBtn);
        const QSignalBlocker b2(m_splitAction);
        m_splitBtn->setChecked(checked);
        m_splitAction->setChecked(checked);
    }
    m_imageView->setSplitEnabled(checked);
}

void MainWindow::onZoomChanged(double /*zoom*/) { updateStatusBar(); }

void MainWindow::scheduleProcessing() {
    // avoid restarting timer to keep preview updating while dragging slider
    if (!m_input.image.isNull() && !m_throttleTimer->isActive())
        m_throttleTimer->start(25);
}

void MainWindow::performProcessing() {
    if (m_input.image.isNull())
        return;

    const FilterSettings settings = m_filterControls->settings();
    if (!settings.changesImage(m_input.image.size())) {
        showProcessedImage(m_input.image, 0.0f);
        return;
    }
    QString err;
    float gpuTimeMs = 0.0f;
    const QImage processed = ImageProcessing::applyFilter(m_ctx, m_input.image, !m_inputUploaded, settings, gpuTimeMs, err);
    m_inputUploaded = !processed.isNull();
    showProcessedImage(processed, gpuTimeMs);
    if (processed.isNull())
        QMessageBox::critical(this, "Processing Error", err);
}

// null image indicates failed run, disables save and shows original
void MainWindow::showProcessedImage(const QImage& image, const float gpuTimeMs) {
    m_processedImage = image;
    m_lastGpuTimeMs = gpuTimeMs;
    m_imageView->setProcessedImage(m_processedImage);
    m_saveAction->setEnabled(!m_processedImage.isNull());
    updateStatusBar();
}

void MainWindow::updateStatusBar() {
    const QString gpuText = m_ctx.isValid() ? m_ctx.target().displayLabel : QStringLiteral("None");
    if (m_input.image.isNull()) {
        m_statusLabel->setText(QString("Ready  |  GPU: %1").arg(gpuText));
        return;
    }
    const QSize outSz = m_processedImage.isNull() ? m_input.image.size() : m_processedImage.size();
    const int zoomPct = static_cast<int>(std::lround(m_imageView->zoomFactor() * 100.0));
    m_statusLabel->setText(QString("Input: %1x%2 (%3)  |  Output: %4x%5  |  GPU: %6  |  Kernel: %7 ms  |  Zoom: %8%")
            .arg(m_input.image.width())
            .arg(m_input.image.height())
            .arg(m_input.colorSpaceText)
            .arg(outSz.width())
            .arg(outSz.height())
            .arg(gpuText)
            .arg(m_lastGpuTimeMs, 0, 'f', 3)
            .arg(zoomPct));
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        const auto urls = event->mimeData()->urls();
        if (!urls.isEmpty() && urls.first().isLocalFile())
            event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    const auto urls = event->mimeData()->urls();
    if (!urls.isEmpty() && urls.first().isLocalFile()) {
        openImageFromPath(urls.first().toLocalFile());
        event->acceptProposedAction();
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if ((event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) && !m_input.image.isNull()) {
        auto* keyEv = static_cast<QKeyEvent*>(event);
        if (keyEv->key() == Qt::Key_Space && !keyEv->isAutoRepeat() && isActiveWindow()) {
            // keep Space normal inside text and spinbox editors
            QWidget* fw = qApp->focusWidget();
            if (!qobject_cast<QLineEdit*>(fw) && !qobject_cast<QAbstractSpinBox*>(fw)) {
                m_imageView->setShowOriginalOverride(event->type() == QEvent::KeyPress);
                return true;
            }
        }
    }
    // clear hold-Space override if focus changes before key release
    if (m_imageView && (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::FocusIn))
        m_imageView->setShowOriginalOverride(false);
    return QMainWindow::eventFilter(watched, event);
}
