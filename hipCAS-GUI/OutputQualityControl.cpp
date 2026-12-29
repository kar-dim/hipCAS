#include "OutputQualityControl.h"
#include <QHBoxLayout>
#include <QSettings>
#include <QString>

namespace {
constexpr int kMinQuality = 75;
constexpr int kMaxQuality = 100;
constexpr int kDefaultQuality = 95; // lower quality blurs sharpened detail
const QString kSettingsKey = QStringLiteral("output/lossyQuality");
} // namespace

OutputQualityControl::OutputQualityControl(QWidget* parent) : QWidget(parent), m_slider(new QSlider(Qt::Horizontal, this)), m_spin(new QSpinBox(this)) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    layout->addWidget(m_slider, 1);
    layout->addWidget(m_spin);

    m_slider->setRange(kMinQuality, kMaxQuality);
    m_slider->setMinimumWidth(150);
    m_spin->setRange(kMinQuality, kMaxQuality);
    m_spin->setMinimumWidth(78);
    setToolTip(QString("Higher values keep more details, but the files are larger (default: %1).\n"
                       "WebP files are lossless with 100, but saving them takes much longer.\n"
                       "PNG, TIFF and BMP files are always lossless.")
            .arg(kDefaultQuality));
    reload();

    connect(m_slider, &QSlider::valueChanged, m_spin, &QSpinBox::setValue);
    connect(m_spin, &QSpinBox::valueChanged, this, [this](const int value) {
        m_slider->setValue(value);
        QSettings().setValue(kSettingsKey, value);
    });
}

void OutputQualityControl::reload() {
    m_spin->setValue(QSettings().value(kSettingsKey, kDefaultQuality).toInt()); // spinbox clamps out-of-range settings
    m_slider->setValue(m_spin->value());
}
