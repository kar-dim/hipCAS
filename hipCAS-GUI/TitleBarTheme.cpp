#include "TitleBarTheme.h"
#include <QEvent>
#include <QWidget>
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

namespace {
// match main.qss palette
constexpr COLORREF kCaptionColor = RGB(0x10, 0x10, 0x10);
constexpr COLORREF kTextColor = RGB(0xe6, 0xe6, 0xe6);
constexpr COLORREF kBorderColor = RGB(0xf0, 0x7c, 0x1f);

bool setWindowAttribute(const HWND window, const DWORD attribute, const DWORD value) { return SUCCEEDED(DwmSetWindowAttribute(window, attribute, &value, sizeof(value))); }

void applyDarkTitleBar(const HWND window) {
    // Windows 10 pre-20H1 dark mode attribute id
    constexpr DWORD kDarkModeBefore20H1 = 19;
    if (!setWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, TRUE))
        setWindowAttribute(window, kDarkModeBefore20H1, TRUE);
    // Windows 11 only, ignored on Windows 10
    setWindowAttribute(window, DWMWA_CAPTION_COLOR, kCaptionColor);
    setWindowAttribute(window, DWMWA_TEXT_COLOR, kTextColor);
    setWindowAttribute(window, DWMWA_BORDER_COLOR, kBorderColor);
}
} // namespace

bool TitleBarTheme::eventFilter(QObject* watched, QEvent* event) {
    // Show fires before window appears, skip popups without title bar
    if (event->type() == QEvent::Show && watched->isWidgetType()) {
        const auto* widget = static_cast<QWidget*>(watched);
        if (widget->windowType() == Qt::Window || widget->windowType() == Qt::Dialog)
            applyDarkTitleBar(reinterpret_cast<HWND>(widget->winId()));
    }
    return QObject::eventFilter(watched, event);
}
