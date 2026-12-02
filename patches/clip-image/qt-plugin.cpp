/* Lets programs made with Qt 6 (Gwenview, Dolphin's previews, digiKam, qView, nomacs...) open .clip files. */
#include "clipfile.h"
#include <QFile>
#include <QImage>
#include <QImageIOHandler>
#include <QImageIOPlugin>
#include <QVariant>

class ClipHandler : public QImageIOHandler
{
public:
    static bool recognised(QIODevice *d) { return d && d->peek(8) == "CSFCHUNK"; }

    bool canRead() const override
    {
        if (m_done || (!m_clip && !recognised(device()))) return false;
        setFormat("clip");
        return true;
    }

    bool read(QImage *out) override
    {
        if (!load()) return false;
        QImage small = QImage::fromData(m_clip->preview.data(), int(m_clip->preview.size())).convertToFormat(QImage::Format_RGBA8888);
        QSize full(m_clip->width, m_clip->height), want = m_scaled.isValid() ? m_scaled : full;
        m_done = true;
        if (!small.isNull() && want != full && want.width() <= small.width() && want.height() <= small.height()) {   // a thumbnail
            *out = small.scaled(want, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            return true;
        }
        QImage image;
        if (!allocateImage(full, QImage::Format_RGBA8888, &image)) return false;
        m_clip->render(image.bits(), size_t(image.bytesPerLine()));
        if (!small.isNull() && small.width() == m_clip->preview_width && small.height() == m_clip->preview_height)
            m_clip->complete(image.bits(), size_t(image.bytesPerLine()), small.constBits(), size_t(small.bytesPerLine()));
        *out = want == full ? image : image.scaled(want, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        return true;
    }

    bool supportsOption(ImageOption o) const override { return o == Size || o == ScaledSize || o == ImageFormat; }
    void setOption(ImageOption o, const QVariant &v) override { if (o == ScaledSize) m_scaled = v.toSize(); }
    QVariant option(ImageOption o) const override
    {
        if (o == ScaledSize) return m_scaled;
        if (o == ImageFormat) return QImage::Format_RGBA8888;
        if (o == Size && const_cast<ClipHandler *>(this)->load()) return QSize(m_clip->width, m_clip->height);
        return {};
    }

private:
    bool load()
    {
        if (m_clip) return true;
        if (!recognised(device())) return false;
        auto *file = qobject_cast<QFile *>(device());
        if (file && !file->isSequential() && file->pos() == 0) m_clip = ClipFile::open(QFile::encodeName(file->fileName()).toStdString());
        if (!m_clip) {
            qint64 at = device()->pos();
            m_data = device()->readAll();
            if (!device()->isSequential()) device()->seek(at);
            m_clip = ClipFile::open(m_data.constData(), size_t(m_data.size()));
        }
        return m_clip != nullptr;
    }

    QByteArray m_data;
    std::unique_ptr<ClipFile> m_clip;
    QSize m_scaled;
    bool m_done = false;
};

class ClipPlugin : public QImageIOPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QImageIOHandlerFactoryInterface_iid FILE "qt-plugin.json")

public:
    Capabilities capabilities(QIODevice *device, const QByteArray &format) const override
    {
        if (format == "clip") return CanRead;
        return format.isEmpty() && ClipHandler::recognised(device) ? Capabilities(CanRead) : Capabilities();
    }
    QImageIOHandler *create(QIODevice *device, const QByteArray &) const override
    {
        auto *h = new ClipHandler;
        h->setDevice(device);
        h->setFormat("clip");
        return h;
    }
};

#include "qt-plugin.moc"
