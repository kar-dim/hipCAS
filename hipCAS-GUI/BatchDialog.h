#pragma once

#include "BackendManager.h"
#include "BatchRunner.h"
#include "FilterControls.h"
#include "OutputQualityControl.h"
#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <vector>

class BatchDialog : public QDialog {
    Q_OBJECT

  public:
    BatchDialog(const BackendManager& manager, int primaryGpuIndex, const FilterSettings& settings, QWidget* parent = nullptr);

  public slots:
    void reject() override;

  private slots:
    void browseInput();
    void browseOutput();
    void startBatch();
    void cancelBatch();
    void onFileFinished(const QString& message);
    void onBatchFinished(const BatchResult& result);

  private:
    void updateFileCount();
    void setRunningUi(bool running);

    const BackendManager& m_manager;
    int m_primaryGpuIndex = -1;

    std::vector<QCheckBox*> m_gpuChecks;
    FilterControls* m_filterControls = nullptr;
    QLineEdit* m_inputEdit = nullptr;
    QPushButton* m_browseInBtn = nullptr;
    QLineEdit* m_outputEdit = nullptr;
    QPushButton* m_browseOutBtn = nullptr;
    OutputQualityControl* m_outputQuality = nullptr;
    QLabel* m_infoLabel = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QPlainTextEdit* m_logEdit = nullptr;
    QPushButton* m_startBtn = nullptr;
    QPushButton* m_cancelBtn = nullptr;
    QPushButton* m_closeBtn = nullptr;
    QTimer* m_fileCountTimer = nullptr;

    BatchRunner* m_runner = nullptr; // non-null while batch is running
    std::vector<QString> m_runningGpuNames;
    bool m_closeWhenFinished = false;
};
