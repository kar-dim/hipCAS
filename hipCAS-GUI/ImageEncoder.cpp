#include "ImageEncoder.h"
#include <csetjmp>
#include <cstddef>
#include <cstdio>
#include <jpeglib.h>
#include <png.h>
#include <QByteArray>
#include <QColorSpace>
#include <vector>
#include <zlib.h>

// libjpeg and libpng use longjmp on error, keep locals trivial inside setjmp functions

namespace {
constexpr size_t kBufferSize = size_t{1} << 18;

struct JpegWriter {
    jpeg_compress_struct info{};
    jpeg_error_mgr errors{};
    jpeg_destination_mgr destination{};
    std::jmp_buf failure{};
    QIODevice& file;
    std::vector<JOCTET> buffer;
    bool writeFailed = false;

    explicit JpegWriter(QIODevice& file) : file(file), buffer(kBufferSize) {}
    ~JpegWriter() { jpeg_destroy_compress(&info); }
    JpegWriter(const JpegWriter&) = delete;
    JpegWriter& operator=(const JpegWriter&) = delete;
};

void startJpegBuffer(j_compress_ptr info) {
    auto* writer = static_cast<JpegWriter*>(info->client_data);
    info->dest->next_output_byte = writer->buffer.data();
    info->dest->free_in_buffer = writer->buffer.size();
}

void writeJpegBuffer(j_compress_ptr info, const size_t bytes) {
    auto* writer = static_cast<JpegWriter*>(info->client_data);
    if (writer->file.write(reinterpret_cast<const char*>(writer->buffer.data()), static_cast<qint64>(bytes)) != static_cast<qint64>(bytes)) {
        writer->writeFailed = true;
        std::longjmp(writer->failure, 1);
    }
    startJpegBuffer(info);
}

bool writeJpegRows(
    JpegWriter& writer, const uchar* pixels, const qsizetype bytesPerLine, const int width, const int height, const int quality, const JOCTET* profile, const unsigned int profileBytes) {
    jpeg_compress_struct& info = writer.info;
    info.err = jpeg_std_error(&writer.errors);
    writer.errors.error_exit = [](j_common_ptr failed) { std::longjmp(static_cast<JpegWriter*>(failed->client_data)->failure, 1); };
    writer.errors.output_message = [](j_common_ptr) {}; // suppress stderr warnings
    info.client_data = &writer;
    if (setjmp(writer.failure))
        return false;
    jpeg_create_compress(&info);

    writer.destination.init_destination = startJpegBuffer;
    writer.destination.empty_output_buffer = [](j_compress_ptr full) -> boolean {
        writeJpegBuffer(full, kBufferSize); // free_in_buffer is stale here, flush full buffer
        return TRUE;
    };
    writer.destination.term_destination = [](j_compress_ptr last) { writeJpegBuffer(last, kBufferSize - last->dest->free_in_buffer); };
    info.dest = &writer.destination;

    info.image_width = static_cast<JDIMENSION>(width);
    info.image_height = static_cast<JDIMENSION>(height);
    info.input_components = 4;
    info.in_color_space = JCS_EXT_RGBX;
    jpeg_set_defaults(&info);
    jpeg_set_quality(&info, quality, TRUE);
    // 4:4:4 chroma to keep sharpened colored edges from blurring
    info.comp_info[0].h_samp_factor = 1;
    info.comp_info[0].v_samp_factor = 1;

    jpeg_start_compress(&info, TRUE);
    if (profileBytes > 0)
        jpeg_write_icc_profile(&info, profile, profileBytes);
    while (info.next_scanline < info.image_height) {
        JSAMPROW row = const_cast<JSAMPROW>(pixels + static_cast<qsizetype>(info.next_scanline) * bytesPerLine);
        jpeg_write_scanlines(&info, &row, 1);
    }
    jpeg_finish_compress(&info);
    return true;
}

struct PngWriter {
    png_structp png = nullptr;
    png_infop info = nullptr;
    QIODevice& file;
    char message[256] = "Unable to start the PNG encoder.";

    explicit PngWriter(QIODevice& file) : file(file) {}
    ~PngWriter() { png_destroy_write_struct(&png, &info); }
    PngWriter(const PngWriter&) = delete;
    PngWriter& operator=(const PngWriter&) = delete;
};

[[noreturn]] void failPng(png_structp png, const char* message) {
    auto* writer = static_cast<PngWriter*>(png_get_error_ptr(png));
    qstrncpy(writer->message, message, sizeof(writer->message));
    png_longjmp(png, 1);
}

void writePngBytes(png_structp png, png_bytep data, const size_t bytes) {
    auto* writer = static_cast<PngWriter*>(png_get_io_ptr(png));
    if (writer->file.write(reinterpret_cast<const char*>(data), static_cast<qint64>(bytes)) != static_cast<qint64>(bytes))
        png_error(png, ""); // empty message falls back to file.errorString()
}

bool writePngRows(const PngWriter& writer, const uchar* pixels, const qsizetype bytesPerLine, const int width, const int height, const bool hasAlpha) {
    if (setjmp(png_jmpbuf(writer.png)))
        return false;
    png_set_IHDR(writer.png, writer.info, static_cast<png_uint_32>(width), static_cast<png_uint_32>(height), 8, hasAlpha ? PNG_COLOR_TYPE_RGB_ALPHA : PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
        PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_set_sRGB_gAMA_and_cHRM(writer.png, writer.info, PNG_sRGB_INTENT_PERCEPTUAL);
    png_set_filter(writer.png, PNG_FILTER_TYPE_BASE, PNG_FILTER_UP);
    png_set_compression_strategy(writer.png, Z_RLE);
    png_set_compression_buffer_size(writer.png, kBufferSize);
    png_write_info(writer.png, writer.info);
    if (!hasAlpha)
        png_set_filler(writer.png, 0, PNG_FILLER_AFTER); // strip unused 4th byte of RGBX
    for (int y = 0; y < height; ++y)
        png_write_row(writer.png, pixels + y * bytesPerLine);
    png_write_end(writer.png, writer.info);
    return true;
}
} // namespace

bool ImageEncoder::writeJpeg(QIODevice& file, const QImage& image, const int quality, QString& error) {
    const QByteArray profile = image.colorSpace().iccProfile();
    JpegWriter writer(file);
    if (writeJpegRows(
            writer, image.constBits(), image.bytesPerLine(), image.width(), image.height(), quality, reinterpret_cast<const JOCTET*>(profile.constData()), static_cast<unsigned int>(profile.size())))
        return true;

    char message[JMSG_LENGTH_MAX] = "";
    if (!writer.writeFailed)
        writer.errors.format_message(reinterpret_cast<j_common_ptr>(&writer.info), message);
    error = writer.writeFailed ? file.errorString() : QString::fromLatin1(message);
    return false;
}

bool ImageEncoder::writePng(QIODevice& file, const QImage& image, QString& error) {
    PngWriter writer(file);
    writer.png = png_create_write_struct(PNG_LIBPNG_VER_STRING, &writer, failPng, [](png_structp, const char*) {});
    if (writer.png)
        writer.info = png_create_info_struct(writer.png);
    if (writer.info) {
        png_set_write_fn(writer.png, &writer, writePngBytes, [](png_structp) {});
        if (writePngRows(writer, image.constBits(), image.bytesPerLine(), image.width(), image.height(), image.format() == QImage::Format_RGBA8888))
            return true;
    }
    error = writer.message[0] ? QString::fromLatin1(writer.message) : file.errorString();
    return false;
}
