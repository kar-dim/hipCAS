#include "FilterControls.h"
#include <algorithm>
#include <cmath>
#include <QLabel>
#include <QSignalBlocker>

namespace {
constexpr double kMaxSharpness = 1.0;

int toSliderValue(const double sharpness) { return static_cast<int>(std::lround(sharpness * 100.0)); }
} // namespace

FilterControls::FilterControls(QHBoxLayout* optionsRow, QHBoxLayout* sharpnessRow, const FilterSettings& settings, QWidget* parent) : QObject(parent) {
    optionsRow->addWidget(new QLabel("Upscale:", parent));
    m_upscaleCombo = new QComboBox(parent);
    m_upscaleCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_upscaleCombo->addItem("1.0x (Native)", 1.0);
    m_upscaleCombo->addItem("1.25x", 1.25);
    m_upscaleCombo->addItem("1.5x", 1.5);
    m_upscaleCombo->addItem("2.0x", 2.0);
    optionsRow->addWidget(m_upscaleCombo);

    optionsRow->addWidget(new QLabel("Radius:", parent));
    m_radiusSpin = new QSpinBox(parent);
    m_radiusSpin->setRange(1, 4);
    m_radiusSpin->setSuffix(" px");
    m_radiusSpin->setMinimumWidth(78);
    m_radiusSpin->setToolTip("1 px = canonical AMD FSR RCAS. 2-4 px widens directional taps for soft/defocused 4K images.");
    optionsRow->addWidget(m_radiusSpin);

    m_denoiseCheck = new QCheckBox("Denoise", parent);
    m_denoiseCheck->setToolTip("Enables FSR_RCAS_DENOISE attenuation to avoid amplifying sensor grain.");
    optionsRow->addWidget(m_denoiseCheck);

    sharpnessRow->addWidget(new QLabel("Sharpness:", parent));
    m_sharpnessSlider = new QSlider(Qt::Horizontal, parent);
    m_sharpnessSlider->setRange(0, toSliderValue(kMaxSharpness));
    sharpnessRow->addWidget(m_sharpnessSlider, 1);
    m_sharpnessSpin = new QDoubleSpinBox(parent);
    m_sharpnessSpin->setRange(0.0, kMaxSharpness);
    m_sharpnessSpin->setSingleStep(0.05);
    m_sharpnessSpin->setDecimals(2);
    m_sharpnessSpin->setMinimumWidth(84);
    sharpnessRow->addWidget(m_sharpnessSpin);

    setSettings(settings);

    connect(m_upscaleCombo, &QComboBox::currentIndexChanged, this, &FilterControls::changed);
    connect(m_radiusSpin, &QSpinBox::valueChanged, this, &FilterControls::changed);
    connect(m_denoiseCheck, &QCheckBox::toggled, this, &FilterControls::changed);
    connect(m_sharpnessSlider, &QSlider::valueChanged, this, [this](const int value) {
        const QSignalBlocker blocker(m_sharpnessSpin);
        m_sharpnessSpin->setValue(value / 100.0);
        emit changed();
    });
    connect(m_sharpnessSpin, &QDoubleSpinBox::valueChanged, this, [this](const double value) {
        const QSignalBlocker blocker(m_sharpnessSlider);
        m_sharpnessSlider->setValue(toSliderValue(value));
        emit changed();
    });
}

FilterSettings FilterControls::settings() const {
    FilterSettings settings;
    settings.sharpness = static_cast<float>(m_sharpnessSpin->value());
    settings.radius = m_radiusSpin->value();
    settings.denoise = m_denoiseCheck->isChecked();
    settings.upscaleFactor = m_upscaleCombo->currentData().toDouble();
    return settings;
}

void FilterControls::setSettings(const FilterSettings& settings) {
    const QSignalBlocker blockers[]{QSignalBlocker(m_upscaleCombo), QSignalBlocker(m_radiusSpin), QSignalBlocker(m_denoiseCheck), QSignalBlocker(m_sharpnessSlider), QSignalBlocker(m_sharpnessSpin)};
    m_upscaleCombo->setCurrentIndex(std::max(0, m_upscaleCombo->findData(settings.upscaleFactor)));
    m_radiusSpin->setValue(settings.radius);
    m_denoiseCheck->setChecked(settings.denoise);
    m_sharpnessSpin->setValue(settings.sharpness);
    m_sharpnessSlider->setValue(toSliderValue(m_sharpnessSpin->value()));
}

void FilterControls::setEnabled(const bool enabled) {
    for (QWidget* widget : {static_cast<QWidget*>(m_upscaleCombo), static_cast<QWidget*>(m_radiusSpin), static_cast<QWidget*>(m_denoiseCheck), static_cast<QWidget*>(m_sharpnessSlider),
             static_cast<QWidget*>(m_sharpnessSpin)})
        widget->setEnabled(enabled);
}
