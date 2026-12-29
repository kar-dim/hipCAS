#pragma once

#include <QImage>
#include <QString>

// fast JPEG/PNG decoder via libjpeg-turbo and libpng, returns RGBX8888 or RGBA8888
// returns null on unsupported or failed files for QImageReader fallback
namespace ImageDecoder {
QImage read(const QString& fileName);
} // namespace ImageDecoder
