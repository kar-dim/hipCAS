#pragma once

#include <QImage>
#include <QSize>
#include <QString>

class ScopedCasContext;

struct FilterSettings {
    float sharpness = 0.5f;
    int radius = 1;
    bool denoise = true;
    double upscaleFactor = 1.0;

    QSize outputSize(const QSize& inputSize) const;
    bool changesImage(const QSize& inputSize) const { return sharpness > 0.0f || outputSize(inputSize) != inputSize; }
};

struct LoadedImage {
    QImage image; // Format_RGBA8888, perceptual sRGB
    bool hasAlpha = false;
    QString colorSpaceText;
};

// thread-safe image load/filter/save helpers
namespace ImageProcessing {
// decode with EXIF orientation and convert to sRGB, null image on failure
LoadedImage load(const QString& fileName, QString& error);

// atomic write via temp file, lossyQuality (0-100) applies to JPEG and WebP
bool save(const QImage& image, bool hasAlpha, const QString& fileName, int lossyQuality, QString& error);

// filter on GPU and return owned QImage copy, null on failure
// set uploadImage false to reuse input already uploaded to ctx
QImage applyFilter(ScopedCasContext& ctx, const QImage& image, bool uploadImage, const FilterSettings& settings, float& gpuTimeMs, QString& error);
} // namespace ImageProcessing
