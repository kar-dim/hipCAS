#pragma once

#include <QSlider>
#include <QSpinBox>
#include <QWidget>

// JPEG/WebP quality control backed by shared QSettings key
class OutputQualityControl : public QWidget {
  public:
    explicit OutputQualityControl(QWidget* parent = nullptr);

    int value() const { return m_spin->value(); }
    void reload(); // sync from QSettings after another instance changes it

  private:
    QSlider* m_slider;
    QSpinBox* m_spin;
};
