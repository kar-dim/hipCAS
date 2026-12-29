#pragma once

#include <QObject>

// QApplication event filter applying dark DWM title bar colors from main.qss
class TitleBarTheme : public QObject {
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
};
