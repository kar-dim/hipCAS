#pragma once

#include <QIODevice>
#include <QImage>
#include <QString>

// fast JPEG/PNG encoders via libjpeg-turbo and libpng, expects RGBX8888 or RGBA8888
namespace ImageEncoder {
// ignores alpha channel
bool writeJpeg(QIODevice& file, const QImage& image, int quality, QString& error);
bool writePng(QIODevice& file, const QImage& image, QString& error);
} // namespace ImageEncoder
