#include "ImageDecoder.h"
#include <csetjmp>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <jpeglib.h>
#include <limits>
#include <map>
#include <png.h>
#include <QBuffer>
#include <QByteArray>
#include <QColorSpace>
#include <QFile>
#include <QImageIOHandler>
#include <QImageReader>
#include <QtEndian>
#include <QTransform>
#include <utility>

// libjpeg and libpng report errors via longjmp, keep locals trivial inside setjmp functions

namespace {
QImage createImage(const qint64 width, const qint64 height, const QImage::Format format) {
    const qint64 limit = static_cast<qint64>(QImageReader::allocationLimit()) << 20;
    if (width <= 0 || height <= 0 || width > std::numeric_limits<int>::max() / 4 || height > std::numeric_limits<int>::max() || (limit > 0 && height > limit / (width * 4)))
        return {};
    return QImage(static_cast<int>(width), static_cast<int>(height), format);
}

struct JpegReader {
    jpeg_decompress_struct info{};
    jpeg_error_mgr errors{};
    std::jmp_buf failure{};

    JpegReader() = default;
    ~JpegReader() { jpeg_destroy_decompress(&info); }
    JpegReader(const JpegReader&) = delete;
    JpegReader& operator=(const JpegReader&) = delete;
};

bool readJpegHeader(JpegReader& reader, const uchar* data, const unsigned long bytes) {
    jpeg_decompress_struct& info = reader.info;
    info.err = jpeg_std_error(&reader.errors);
    reader.errors.error_exit = [](j_common_ptr failed) { std::longjmp(static_cast<JpegReader*>(failed->client_data)->failure, 1); };
    reader.errors.output_message = [](j_common_ptr) {}; // suppress stderr warnings
    info.client_data = &reader;
    if (setjmp(reader.failure))
        return false;
    jpeg_create_decompress(&info);
    jpeg_mem_src(&info, data, bytes);
    jpeg_save_markers(&info, JPEG_APP0 + 2, 0xFFFF); // ICC profile
    return jpeg_read_header(&info, TRUE) == JPEG_HEADER_OK;
}

bool readJpegRows(JpegReader& reader, uchar* pixels, const qsizetype bytesPerLine) {
    jpeg_decompress_struct& info = reader.info;
    if (setjmp(reader.failure))
        return false;
    info.out_color_space = JCS_EXT_RGBA;
    jpeg_start_decompress(&info);
    while (info.output_scanline < info.output_height) {
        JSAMPROW row = pixels + static_cast<qsizetype>(info.output_scanline) * bytesPerLine;
        jpeg_read_scanlines(&info, &row, 1);
    }
    jpeg_finish_decompress(&info);
    return true;
}

// read ICC markers manually, jpeg_read_icc_profile allocates on DLL Release heap
QByteArray iccProfile(const jpeg_decompress_struct& info) {
    constexpr char kSignature[] = "ICC_PROFILE"; // includes null terminator
    constexpr unsigned int kHeaderSize = sizeof(kSignature) + 2;
    std::map<int, QByteArray> parts;
    for (auto* marker = info.marker_list; marker; marker = marker->next) {
        if (marker->data_length > kHeaderSize && std::memcmp(marker->data, kSignature, sizeof(kSignature)) == 0)
            parts[marker->data[sizeof(kSignature)]] = QByteArray(reinterpret_cast<const char*>(marker->data) + kHeaderSize, marker->data_length - kHeaderSize);
    }
    QByteArray profile;
    for (const auto& [number, part] : parts)
        profile += part;
    return profile;
}

// match QImageReader::setAutoTransform(true)
QImage applyExifOrientation(QImage image, const QByteArray& file) {
    QBuffer buffer;
    buffer.setData(file);
    const auto transformation = QImageReader(&buffer, "jpeg").transformation(); // header-only read
    if (transformation == QImageIOHandler::TransformationNone)
        return image;
    if (transformation == QImageIOHandler::TransformationRotate270)
        return image.transformed(QTransform().rotate(270));
    Qt::Orientations flips;
    flips.setFlag(Qt::Horizontal, transformation.testFlag(QImageIOHandler::TransformationMirror));
    flips.setFlag(Qt::Vertical, transformation.testFlag(QImageIOHandler::TransformationFlip));
    if (flips)
        image = std::move(image).flipped(flips);
    return transformation.testFlag(QImageIOHandler::TransformationRotate90) ? image.transformed(QTransform().rotate(90)) : image;
}

QImage readJpeg(const QByteArray& file) {
    JpegReader reader;
    if (!readJpegHeader(reader, reinterpret_cast<const uchar*>(file.constData()), static_cast<unsigned long>(file.size())))
        return {};
    const jpeg_decompress_struct& info = reader.info;
    const bool isGray = info.jpeg_color_space == JCS_GRAYSCALE;
    if (info.data_precision != 8 || (!isGray && info.jpeg_color_space != JCS_YCbCr && info.jpeg_color_space != JCS_RGB)) // leave CMYK and non-8-bit to Qt
        return {};
    QColorSpace colorSpace;
    if (const QByteArray profile = iccProfile(info); !profile.isEmpty()) {
        colorSpace = QColorSpace::fromIccProfile(profile);
        if (isGray || colorSpace.colorModel() != QColorSpace::ColorModel::Rgb)
            return {};
    }

    QImage image = createImage(info.image_width, info.image_height, QImage::Format_RGBX8888);
    if (image.isNull() || !readJpegRows(reader, image.bits(), image.bytesPerLine()))
        return {};
    image.setColorSpace(colorSpace);
    return applyExifOrientation(std::move(image), file);
}

constexpr char kPngSignature[] = "\x89PNG\r\n\x1A\n";
constexpr qsizetype kPngSignatureSize = sizeof(kPngSignature) - 1;

struct PngHeader {
    quint32 width = 0;
    quint32 height = 0;
    bool hasAlpha = false;
    bool isSrgb = false;
    bool hasProfile = false;
};

// accept only non-interlaced 8-bit RGB/RGBA with known chunks, leave rest to Qt
bool readPngHeader(const QByteArray& file, PngHeader& header) {
    bool hasGamma = false;
    for (qsizetype pos = kPngSignatureSize; pos + 8 <= file.size();) {
        const char* chunk = file.constData() + pos;
        const quint32 length = qFromBigEndian<quint32>(chunk);
        const QByteArrayView type(chunk + 4, 4);
        const char* data = chunk + 8;
        if (length > static_cast<quint64>(file.size() - pos - 8))
            return false;
        if (type == "IHDR") {
            if (length != 13 || data[8] != 8 || (data[9] != PNG_COLOR_TYPE_RGB && data[9] != PNG_COLOR_TYPE_RGB_ALPHA) || data[12] != PNG_INTERLACE_NONE)
                return false;
            header.width = qFromBigEndian<quint32>(data);
            header.height = qFromBigEndian<quint32>(data + 4);
            header.hasAlpha = data[9] == PNG_COLOR_TYPE_RGB_ALPHA;
        } else if (type == "sRGB") {
            header.isSrgb = true;
        } else if (type == "iCCP") {
            header.hasProfile = true;
        } else if (type == "gAMA" || type == "cHRM") {
            hasGamma = true;
        } else if (type == "IDAT") {
            return header.width > 0 && (!hasGamma || header.isSrgb || header.hasProfile);
        } else if (type != "pHYs" && type != "tEXt" && type != "zTXt" && type != "iTXt" && type != "tIME") {
            return false;
        }
        pos += 12 + static_cast<qsizetype>(length); // length + type + crc
    }
    return false;
}

struct PngReader {
    png_structp png = nullptr;
    png_infop info = nullptr;
    const char* data = nullptr;
    size_t bytesLeft = 0;

    PngReader() = default;
    ~PngReader() { png_destroy_read_struct(&png, &info, nullptr); }
    PngReader(const PngReader&) = delete;
    PngReader& operator=(const PngReader&) = delete;
};

[[noreturn]] void failPng(png_structp png, const char* /*message*/) { png_longjmp(png, 1); }

void readPngBytes(png_structp png, png_bytep target, const size_t bytes) {
    auto* reader = static_cast<PngReader*>(png_get_io_ptr(png));
    if (bytes > reader->bytesLeft)
        png_error(png, "unexpected end");
    std::memcpy(target, reader->data, bytes);
    reader->data += bytes;
    reader->bytesLeft -= bytes;
}

bool readPngRows(const PngReader& reader, uchar* pixels, const qsizetype bytesPerLine, const int height, const bool hasAlpha) {
    if (setjmp(png_jmpbuf(reader.png)))
        return false;
    png_set_option(reader.png, PNG_SKIP_sRGB_CHECK_PROFILE, PNG_OPTION_ON); // match Qt by accepting older sRGB profiles
    png_read_info(reader.png, reader.info);
    if (!hasAlpha)
        png_set_filler(reader.png, 255, PNG_FILLER_AFTER);
    for (int y = 0; y < height; ++y)
        png_read_row(reader.png, pixels + y * bytesPerLine, nullptr);
    png_read_end(reader.png, nullptr);
    return true;
}

QImage readPng(const QByteArray& file) {
    PngHeader header;
    if (!readPngHeader(file, header))
        return {};
    QImage image = createImage(header.width, header.height, header.hasAlpha ? QImage::Format_RGBA8888 : QImage::Format_RGBX8888);
    if (image.isNull())
        return {};

    PngReader reader;
    reader.data = file.constData();
    reader.bytesLeft = static_cast<size_t>(file.size());
    reader.png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, failPng, [](png_structp, const char*) {});
    if (reader.png)
        reader.info = png_create_info_struct(reader.png);
    if (!reader.info)
        return {};
    png_set_read_fn(reader.png, &reader, readPngBytes);
    if (!readPngRows(reader, image.bits(), image.bytesPerLine(), image.height(), header.hasAlpha))
        return {};

    if (header.hasProfile) {
        char* name = nullptr;
        int compression = 0;
        png_bytep profile = nullptr;
        png_uint_32 bytes = 0;
        if (!png_get_iCCP(reader.png, reader.info, &name, &compression, &profile, &bytes))
            return {};
        const QColorSpace colorSpace = QColorSpace::fromIccProfile(QByteArray(reinterpret_cast<const char*>(profile), static_cast<qsizetype>(bytes)));
        if (colorSpace.colorModel() != QColorSpace::ColorModel::Rgb)
            return {};
        image.setColorSpace(colorSpace);
    } else if (header.isSrgb) {
        image.setColorSpace(QColorSpace(QColorSpace::SRgb));
    }
    return image;
}
} // namespace

QImage ImageDecoder::read(const QString& fileName) {
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly) || file.size() > std::numeric_limits<int>::max())
        return {};
    const QByteArray start = file.peek(kPngSignatureSize);
    if (start.startsWith("\xFF\xD8\xFF"))
        return readJpeg(file.readAll());
    if (start == QByteArrayView(kPngSignature, kPngSignatureSize))
        return readPng(file.readAll());
    return {};
}
