#include "TitleBarTheme.h"
#include "mainwindow.h"
#include <QApplication>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>
#include <QImageReader>
#include <QSize>
#include <QString>

int main(int argc, char* argv[]) {
    QApplication a(argc, argv);
    QCoreApplication::setOrganizationName("hipCAS");
    QCoreApplication::setApplicationName("hipCAS");
    a.setWindowIcon(QIcon(":/assets/gpuopen.ico"));
    TitleBarTheme titleBarTheme;
    a.installEventFilter(&titleBarTheme);

    // raise Qt 256 MB default to allow >64 MP images
    QImageReader::setAllocationLimit(2048);

    QFile styleFile(":/stylesheets/main.qss");
    if (styleFile.open(QFile::ReadOnly))
        a.setStyleSheet(QString::fromUtf8(styleFile.readAll()));

    const int fontId = QFontDatabase::addApplicationFont(":/assets/fonts/TitilliumWeb-Regular.ttf");
    if (fontId != -1)
        a.setFont(QFont(QFontDatabase::applicationFontFamilies(fontId).at(0), 10));

    MainWindow w;
    w.resize(QSize(1120, 760));
    w.show();
    return a.exec();
}
