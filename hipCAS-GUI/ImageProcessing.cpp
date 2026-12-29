#include "BackendManager.h"
#include "ImageDecoder.h"
#include "ImageEncoder.h"
#include "ImageProcessing.h"
#include <algorithm>
#include <cmath>
#include <QByteArray>
#include <QColorSpace>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QSaveFile>
#include <utility>

QSize FilterSettings::outputSize(const QSize& inputSize) const {
    auto scale = [this](const int length) { return std::max(1, static_cast<int>(std::lround(length * upscaleFactor))); };
    return QSize(scale(inputSize.width()), scale(inputSize.height()));
}

namespace {
QString normalizeToSrgb(QImage& image) {
    const QColorSpace colorSpace = image.colorSpace();
    if (!colorSpace.isValid())
        return QStringLiteral("Untagged -> sRGB");
    if (colorSpace == QColorSpace(QColorSpace::SRgb))
        return QStringLiteral("sRGB");
    image.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    return (colorSpace.description().isEmpty() ? QStringLiteral("ICC") : colorSpace.description()) + QStringLiteral(" -> sRGB");
}
} // namespace

LoadedImage ImageProcessing::load(const QString& fileName, QString& error) {
    QImage image = ImageDecoder::read(fileName);
    QImageReader reader(fileName);
    if (image.isNull()) { // fallback to Qt for other or unusual formats
        reader.setAutoTransform(true);
        image = reader.read();
    }
    if (image.isNull()) {
        error = reader.errorString();
        const QSize size = reader.size();
        if (size.isValid())
            error += QString(" (%1x%2)").arg(size.width()).arg(size.height());
        return {};
    }

    LoadedImage loaded;
    loaded.hasAlpha = image.hasAlphaChannel();
    loaded.colorSpaceText = normalizeToSrgb(image);
    loaded.image = std::move(image).convertToFormat(QImage::Format_RGBA8888);
    if (loaded.image.isNull())
        error = "Not enough memory for the image.";
    return loaded;
}

bool ImageProcessing::save(const QImage& image, const bool hasAlpha, const QString& fileName, const int lossyQuality, QString& error) {
    // save opaque images as RGBX to omit alpha channel in PNG/TIFF/BMP
    QImage view(image.constBits(), image.width(), image.height(), image.bytesPerLine(), hasAlpha ? QImage::Format_RGBA8888 : QImage::Format_RGBX8888);
    view.setColorSpace(QColorSpace(QColorSpace::SRgb));

    QSaveFile file(fileName);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
    const QByteArray format = QFileInfo(fileName).suffix().toLower().toLatin1();
    bool written = false;
    if (format == "jpg" || format == "jpeg") {
        written = ImageEncoder::writeJpeg(file, view, lossyQuality, error);
    } else if (format == "png") {
        written = ImageEncoder::writePng(file, view, error);
    } else {
        QImageWriter writer(&file, format);
        if (format == "webp")
            writer.setQuality(lossyQuality); // 100 is lossless
        written = writer.write(view);
        if (!written)
            error = writer.errorString();
    }
    if (!written)
        return false;
    if (!file.commit()) {
        error = file.errorString();
        return false;
    }
    return true;
}

QImage ImageProcessing::applyFilter(ScopedCasContext& ctx, const QImage& image, const bool uploadImage, const FilterSettings& settings, float& gpuTimeMs, QString& error) {
    const QSize outSize = settings.outputSize(image.size());
    CASParams params{};
    params.sharpness = settings.sharpness;
    params.radius = settings.radius;
    params.denoise = settings.denoise ? 1 : 0;
    params.outCols = static_cast<unsigned int>(outSize.width());
    params.outRows = static_cast<unsigned int>(outSize.height());

    if (uploadImage && !ctx.supplyImage(image.constBits(), static_cast<unsigned int>(image.width()), static_cast<unsigned int>(image.height()), &error))
        return {};
    const uchar* pixels = ctx.processImage(params, &gpuTimeMs, &error);
    if (!pixels)
        return {};
    // copy out of context-owned buffer before next call overwrites it
    const QImage result = QImage(pixels, outSize.width(), outSize.height(), static_cast<qsizetype>(outSize.width()) * 4, QImage::Format_RGBA8888).copy();
    if (result.isNull())
        error = "Not enough memory for the output image.";
    return result;
}
