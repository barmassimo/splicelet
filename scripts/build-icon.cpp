#include <QBuffer>
#include <QCoreApplication>
#include <QDataStream>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QSvgRenderer>
#include <array>

namespace {
int createIcon(const QString& source, const QString& destination) {
    QSvgRenderer renderer(source);
    if (!renderer.isValid()) {
        qCritical("Cannot read the application SVG.");
        return 1;
    }

    constexpr std::array sizes{16, 20, 24, 32, 40, 48, 64, 128, 256};
    std::array<QByteArray, sizes.size()> frames;
    for (size_t i = 0; i < sizes.size(); ++i) {
        QImage image(sizes[i], sizes[i], QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            renderer.render(&painter);
        }
        QBuffer buffer(&frames[i]);
        if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
            qCritical("Cannot encode the application icon.");
            return 1;
        }
    }

    QSaveFile file(destination);
    if (!file.open(QIODevice::WriteOnly)) {
        qCritical("Cannot open the application icon for writing.");
        return 1;
    }
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << quint16(0) << quint16(1) << quint16(sizes.size());
    quint32 offset = 6 + 16 * sizes.size();
    for (size_t i = 0; i < sizes.size(); ++i) {
        // The ICO directory encodes 256 pixels as a zero byte.
        const auto size = quint8(sizes[i] % 256);
        const auto length = quint32(frames[i].size());
        stream << size << size << quint8(0) << quint8(0) << quint16(1)
               << quint16(32) << length << offset;
        offset += length;
    }
    for (const auto& frame : frames)
        stream.writeRawData(frame.constData(), frame.size());
    if (stream.status() != QDataStream::Ok || !file.commit()) {
        qCritical("Cannot write the application icon.");
        return 1;
    }
    return 0;
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 3) {
        qCritical("Usage: splicelet-icon <source.svg> <destination.ico>");
        return 1;
    }
    return createIcon(args[1], args[2]);
}
