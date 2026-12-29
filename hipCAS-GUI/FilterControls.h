#pragma once

#include "ImageProcessing.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QObject>
#include <QSlider>
#include <QSpinBox>

// FSR controls appended into caller-owned option and sharpness rows
class FilterControls : public QObject {
    Q_OBJECT

  public:
    FilterControls(QHBoxLayout* optionsRow, QHBoxLayout* sharpnessRow, const FilterSettings& settings, QWidget* parent);

    FilterSettings settings() const;
    void setSettings(const FilterSettings& settings); // does not emit changed()
    void setEnabled(bool enabled);

  signals:
    void changed();

  private:
    QComboBox* m_upscaleCombo;
    QSpinBox* m_radiusSpin;
    QCheckBox* m_denoiseCheck;
    QSlider* m_sharpnessSlider;
    QDoubleSpinBox* m_sharpnessSpin;
};
