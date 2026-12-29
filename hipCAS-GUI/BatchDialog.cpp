#include "BatchDialog.h"
#include <filesystem>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QSet>
#include <QStringList>
#include <QVBoxLayout>
#include <system_error>
#include <utility>

namespace {
const QStringList kImageExtensions{"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.webp", "*.tiff", "*.tif"};

QFileInfoList findImages(const QString& folder) { return QDir(folder).entryInfoList(kImageExtensions, QDir::Files | QDir::Readable, QDir::Name); }

// handles junctions and mapped drives
bool isSameFolder(const QString& a, const QString& b) {
    std::error_code error;
    return std::filesystem::equivalent(a.toStdWString(), b.toStdWString(), error);
}

// deduplicates output paths against usedNames (lowercase)
std::vector<BatchFile> planFiles(const QFileInfoList& inputs, const QDir& outDir, const QString& nameSuffix, QSet<QString> usedNames) {
    std::vector<BatchFile> files;
    files.reserve(static_cast<size_t>(inputs.size()));
    for (const QFileInfo& input : inputs) {
        const QString baseName = input.completeBaseName() + nameSuffix;
        QString name = baseName + "." + input.suffix();
        for (int n = 2; usedNames.contains(name.toLower()); ++n)
            name = baseName + QString(" (%1).").arg(n) + input.suffix();
        usedNames.insert(name.toLower());
        files.push_back({input.absoluteFilePath(), outDir.absoluteFilePath(name)});
    }
    return files;
}
} // namespace

BatchDialog::BatchDialog(const BackendManager& manager, const int primaryGpuIndex, const FilterSettings& settings, QWidget* parent)
    : QDialog(parent), m_manager(manager), m_primaryGpuIndex(primaryGpuIndex) {
    setWindowTitle("Batch Process Folder - AMD FSR");
    setMinimumSize(620, 540);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(8);

    const auto& devices = m_manager.devices();
    if (devices.size() > 1) {
        auto* gpuGroup = new QGroupBox("Target GPUs", this);
        auto* gpuLayout = new QVBoxLayout(gpuGroup);
        gpuLayout->setSpacing(4);
        m_gpuChecks.reserve(devices.size());
        for (size_t i = 0; i < devices.size(); ++i) {
            const bool isPrimary = (static_cast<int>(i) == m_primaryGpuIndex);
            const QString label = isPrimary ? QString("%1 (Primary)").arg(devices[i].displayLabel) : devices[i].displayLabel;
            auto* cb = new QCheckBox(label, gpuGroup);
            if (isPrimary) {
                cb->setChecked(true);
                cb->setEnabled(false);
                cb->setToolTip("Active GPU selected in the main window (always enabled).");
            }
            m_gpuChecks.push_back(cb);
            gpuLayout->addWidget(cb);
        }
        mainLayout->addWidget(gpuGroup);
    } else if (!devices.empty()) {
        auto* singleGpuLabel = new QLabel(QString("<b>GPU:</b> %1").arg(devices.front().displayLabel), this);
        singleGpuLabel->setWordWrap(true);
        mainLayout->addWidget(singleGpuLabel);
    }

    auto* fsrGroup = new QGroupBox("AMD FSR Settings", this);
    auto* fsrLayout = new QVBoxLayout(fsrGroup);
    fsrLayout->setSpacing(6);
    auto* optionsRow = new QHBoxLayout();
    optionsRow->setSpacing(10);
    auto* sharpnessRow = new QHBoxLayout();
    sharpnessRow->setSpacing(8);
    m_filterControls = new FilterControls(optionsRow, sharpnessRow, settings, fsrGroup);
    optionsRow->addStretch(1);
    fsrLayout->addLayout(optionsRow);
    fsrLayout->addLayout(sharpnessRow);
    mainLayout->addWidget(fsrGroup);

    auto* form = new QFormLayout();
    m_inputEdit = new QLineEdit(this);
    m_browseInBtn = new QPushButton("Browse...", this);
    auto* inRow = new QHBoxLayout();
    inRow->addWidget(m_inputEdit, 1);
    inRow->addWidget(m_browseInBtn);
    form->addRow("Input Folder:", inRow);

    m_outputEdit = new QLineEdit(this);
    m_browseOutBtn = new QPushButton("Browse...", this);
    auto* outRow = new QHBoxLayout();
    outRow->addWidget(m_outputEdit, 1);
    outRow->addWidget(m_browseOutBtn);
    form->addRow("Output Folder:", outRow);

    m_outputQuality = new OutputQualityControl(this);
    form->addRow("JPEG/WebP Quality:", m_outputQuality);
    mainLayout->addLayout(form);

    m_infoLabel = new QLabel("Select input and output folders to begin.", this);
    m_infoLabel->setWordWrap(true);
    mainLayout->addWidget(m_infoLabel);

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    mainLayout->addWidget(m_progressBar);

    m_logEdit = new QPlainTextEdit(this);
    m_logEdit->setReadOnly(true);
    m_logEdit->setMaximumBlockCount(10000);
    mainLayout->addWidget(m_logEdit, 1);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    m_startBtn = new QPushButton("Start Batch", this);
    m_cancelBtn = new QPushButton("Cancel", this);
    m_cancelBtn->setEnabled(false);
    m_closeBtn = new QPushButton("Close", this);
    btnRow->addWidget(m_startBtn);
    btnRow->addWidget(m_cancelBtn);
    btnRow->addWidget(m_closeBtn);
    mainLayout->addLayout(btnRow);

    // debounce folder scan while typing
    m_fileCountTimer = new QTimer(this);
    m_fileCountTimer->setSingleShot(true);
    m_fileCountTimer->setInterval(300);

    connect(m_browseInBtn, &QPushButton::clicked, this, &BatchDialog::browseInput);
    connect(m_browseOutBtn, &QPushButton::clicked, this, &BatchDialog::browseOutput);
    connect(m_inputEdit, &QLineEdit::textChanged, m_fileCountTimer, qOverload<>(&QTimer::start));
    connect(m_fileCountTimer, &QTimer::timeout, this, &BatchDialog::updateFileCount);
    connect(m_startBtn, &QPushButton::clicked, this, &BatchDialog::startBatch);
    connect(m_cancelBtn, &QPushButton::clicked, this, &BatchDialog::cancelBatch);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::close);
}

void BatchDialog::reject() {
    if (m_runner) {
        // defer close to onBatchFinished to avoid blocking UI thread
        m_closeWhenFinished = true;
        cancelBatch();
        return;
    }
    QDialog::reject();
}

void BatchDialog::browseInput() {
    const QString dir = QFileDialog::getExistingDirectory(this, "Select Input Folder", m_inputEdit->text());
    if (!dir.isEmpty()) {
        m_inputEdit->setText(dir);
        if (m_outputEdit->text().isEmpty())
            m_outputEdit->setText(QDir(dir).filePath("fsr_output"));
    }
}

void BatchDialog::browseOutput() {
    const QString dir = QFileDialog::getExistingDirectory(this, "Select Output Folder", m_outputEdit->text());
    if (!dir.isEmpty())
        m_outputEdit->setText(dir);
}

void BatchDialog::updateFileCount() {
    if (m_runner)
        return;
    const QString folder = m_inputEdit->text().trimmed();
    if (folder.isEmpty() || !QDir(folder).exists())
        m_infoLabel->setText("Input folder does not exist.");
    else
        m_infoLabel->setText(QString("Found %1 supported image(s).").arg(findImages(folder).size()));
}

void BatchDialog::setRunningUi(const bool running) {
    m_startBtn->setEnabled(!running);
    m_cancelBtn->setEnabled(running);
    m_filterControls->setEnabled(!running);
    m_inputEdit->setEnabled(!running);
    m_browseInBtn->setEnabled(!running);
    m_outputEdit->setEnabled(!running);
    m_browseOutBtn->setEnabled(!running);
    m_outputQuality->setEnabled(!running);
    for (size_t i = 0; i < m_gpuChecks.size(); ++i)
        m_gpuChecks[i]->setEnabled(!running && static_cast<int>(i) != m_primaryGpuIndex);
}

void BatchDialog::cancelBatch() {
    if (!m_runner)
        return;
    m_runner->cancel();
    if (m_cancelBtn->isEnabled())
        m_logEdit->appendPlainText("Cancelling after in-flight images complete...");
    m_cancelBtn->setEnabled(false);
    if (m_closeWhenFinished)
        m_infoLabel->setText("Closing after in-flight images complete...");
}

void BatchDialog::startBatch() {
    m_fileCountTimer->stop(); // avoid overwriting batch status text
    const QString inDirPath = m_inputEdit->text().trimmed();
    const QString outDirPath = m_outputEdit->text().trimmed();
    if (inDirPath.isEmpty() || !QDir(inDirPath).exists()) {
        QMessageBox::warning(this, "Batch Process", "Please select a valid input folder.");
        return;
    }
    if (outDirPath.isEmpty()) {
        QMessageBox::warning(this, "Batch Process", "Please select an output folder.");
        return;
    }
    const QFileInfoList images = findImages(inDirPath);
    if (images.isEmpty()) {
        QMessageBox::information(this, "Batch Process", "No supported image files found in the input folder.");
        return;
    }

    std::vector<GpuTarget> gpus;
    m_runningGpuNames.clear();
    const auto& devices = m_manager.devices();
    for (size_t i = 0; i < devices.size(); ++i) {
        const bool isPrimary = static_cast<int>(i) == m_primaryGpuIndex;
        if (!isPrimary && (i >= m_gpuChecks.size() || !m_gpuChecks[i]->isChecked()))
            continue;
        // keep primary GPU first
        gpus.insert(isPrimary ? gpus.begin() : gpus.end(), devices[i]);
        m_runningGpuNames.insert(isPrimary ? m_runningGpuNames.begin() : m_runningGpuNames.end(), devices[i].deviceName);
    }
    if (gpus.empty()) {
        QMessageBox::warning(this, "Batch Process", "No target GPU available.");
        return;
    }

    if (!QDir().mkpath(outDirPath)) {
        QMessageBox::critical(this, "Batch Process", "Failed to create output folder.");
        return;
    }
    const QDir outDir(outDirPath);
    const bool sameFolder = isSameFolder(inDirPath, outDirPath);
    QSet<QString> existingNames;
    for (const QString& name : outDir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        existingNames.insert(name.toLower());

    if (!sameFolder) {
        // never overwrite inside input folder to protect source images
        int conflicts = 0;
        for (const QFileInfo& image : images)
            conflicts += existingNames.contains(image.fileName().toLower()) ? 1 : 0;
        if (conflicts > 0) {
            QMessageBox box(
                QMessageBox::Question, "Batch Process", QString("%1 of the %2 output files already exist in the output folder.").arg(conflicts).arg(images.size()), QMessageBox::Cancel, this);
            const QPushButton* replaceBtn = box.addButton("Replace", QMessageBox::DestructiveRole);
            QPushButton* keepBtn = box.addButton("Keep Both", QMessageBox::AcceptRole);
            box.setDefaultButton(keepBtn);
            box.exec();
            if (box.clickedButton() == replaceBtn)
                existingNames.clear();
            else if (box.clickedButton() != keepBtn)
                return;
        }
    }
    std::vector<BatchFile> files = planFiles(images, outDir, sameFolder ? "_fsr" : "", existingNames);

    m_logEdit->clear();
    m_progressBar->setRange(0, static_cast<int>(files.size()));
    m_progressBar->setValue(0);
    m_infoLabel->setText("Processing...");
    m_closeWhenFinished = false;

    m_runner = new BatchRunner(m_manager, gpus, m_filterControls->settings(), m_outputQuality->value(), std::move(files), this);
    connect(m_runner, &BatchRunner::fileFinished, this, &BatchDialog::onFileFinished, Qt::QueuedConnection);
    connect(m_runner, &BatchRunner::finished, this, &BatchDialog::onBatchFinished, Qt::QueuedConnection);
    setRunningUi(true);
    m_logEdit->appendPlainText(QString("Processing %1 images with %2 CPU threads on %3 GPU(s)...").arg(images.size()).arg(m_runner->workerCount()).arg(gpus.size()));
    m_runner->start();
}

void BatchDialog::onFileFinished(const QString& message) {
    m_progressBar->setValue(m_progressBar->value() + 1);
    m_logEdit->appendPlainText(message);
}

void BatchDialog::onBatchFinished(const BatchResult& result) {
    delete std::exchange(m_runner, nullptr); // worker threads already finished
    setRunningUi(false);

    const int remaining = result.total - result.succeeded - result.failed;
    QString summary = result.cancelled ? "Cancelled" : !result.error.isEmpty() ? "Stopped" : result.failed > 0 ? "Done with errors" : "Done";
    summary += QString(": %1 of %2 images saved").arg(result.succeeded).arg(result.total);
    if (result.failed > 0)
        summary += QString(", %1 failed").arg(result.failed);
    if (remaining > 0)
        summary += QString(", %1 not processed").arg(remaining);
    summary += QString(" in %1 s (%2 img/s).").arg(result.seconds, 0, 'f', 2).arg(result.seconds > 1e-4 ? result.succeeded / result.seconds : 0.0, 0, 'f', 2);
    if (m_runningGpuNames.size() > 1) {
        QStringList gpuStats;
        for (size_t i = 0; i < m_runningGpuNames.size(); ++i)
            gpuStats.push_back(m_runningGpuNames[i] + ": " + QString::number(result.imagesPerGpu[i]));
        summary += " [" + gpuStats.join(" | ") + "]";
    }
    if (!result.error.isEmpty())
        summary += "\n" + result.error;
    m_infoLabel->setText(summary);
    m_logEdit->appendPlainText(summary);

    if (m_closeWhenFinished)
        QDialog::reject();
}
