#include "ImageStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

namespace markwell {

namespace {

constexpr int MaxSide = 4096;
constexpr int CacheMegabytes = 256;
constexpr qint64 MaxDownloadBytes = 32 * 1024 * 1024;
constexpr int DownloadTimeoutMs = 30000;

QImage limited(QImage image)
{
    if (image.width() > MaxSide || image.height() > MaxSide)
        image = image.scaled(MaxSide, MaxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

bool isRemote(const QString &source)
{
    return source.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        || source.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
}

} // namespace

ImageStore::ImageStore(QObject *parent)
    : QObject(parent)
    , m_images(CacheMegabytes)
{
}

QImage ImageStore::keep(const QString &key, const QImage &image)
{
    const QImage kept = limited(image);
    m_images.insert(key, new QImage(kept), std::max(1, int(kept.sizeInBytes() >> 20)));
    return kept;
}

QNetworkAccessManager *ImageStore::network()
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    return m_network;
}

QString ImageStore::localPath(const QString &source, const QString &baseDir)
{
    QString path = source.trimmed();
    if (path.isEmpty() || isRemote(path) || path.startsWith(QLatin1String("data:")))
        return {};
    if (path.startsWith(QLatin1String("file://")))
        return QUrl(path).toLocalFile();
    // Markdown writes spaces in paths as %20.
    if (path.contains(QLatin1Char('%')))
        path = QUrl::fromPercentEncoding(path.toUtf8());
    if (path.startsWith(QLatin1String("~/")))
        path = QDir::homePath() + path.mid(1);
    if (QFileInfo(path).isRelative() && !baseDir.isEmpty())
        path = QDir(baseDir).filePath(path);
    return QDir::cleanPath(path);
}

QImage ImageStore::image(const QString &source, const QString &baseDir, State *state)
{
    const auto report = [&](State value) {
        if (state)
            *state = value;
    };
    const QString trimmed = source.trimmed();
    if (trimmed.startsWith(QLatin1String("data:"))) {
        if (const QImage *found = m_images.object(trimmed)) {
            report(State::Ready);
            return *found;
        }
        const qsizetype comma = trimmed.indexOf(QLatin1Char(','));
        QImage image;
        if (comma > 0 && trimmed.left(comma).endsWith(QLatin1String(";base64")))
            image.loadFromData(QByteArray::fromBase64(trimmed.mid(comma + 1).toLatin1()));
        if (image.isNull()) {
            report(State::Failed);
            return {};
        }
        report(State::Ready);
        return keep(trimmed, image);
    }

    if (isRemote(trimmed)) {
        if (const QImage *found = m_images.object(trimmed)) {
            report(State::Ready);
            return *found;
        }
        if (m_failed.contains(trimmed)) {
            report(State::Failed);
            return {};
        }
        report(State::Loading);
        if (!m_pending.contains(trimmed)) {
            m_pending.insert(trimmed);
            QNetworkRequest request{QUrl(trimmed)};
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
            request.setTransferTimeout(DownloadTimeoutMs);
            request.setHeader(QNetworkRequest::UserAgentHeader,
                              QStringLiteral("Markwell/") + QCoreApplication::applicationVersion());
            QNetworkReply *reply = network()->get(request);
            connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received) {
                if (received > MaxDownloadBytes)
                    reply->abort();
            });
            connect(reply, &QNetworkReply::finished, this, [this, reply, trimmed] {
                reply->deleteLater();
                m_pending.remove(trimmed);
                QImage image;
                if (reply->error() == QNetworkReply::NoError)
                    image.loadFromData(reply->readAll());
                if (image.isNull())
                    m_failed.insert(trimmed);
                else
                    keep(trimmed, image);
                emit imageReady();
            });
        }
        return {};
    }

    const QString path = localPath(trimmed, baseDir);
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isFile()) {
        report(State::Failed);
        return {};
    }
    const QString key = path + QLatin1Char('|') + QString::number(info.lastModified().toMSecsSinceEpoch());
    if (const QImage *found = m_images.object(key)) {
        report(State::Ready);
        return *found;
    }
    if (m_failed.contains(key)) {
        report(State::Failed);
        return {};
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull()) {
        m_failed.insert(key);
        report(State::Failed);
        return {};
    }
    report(State::Ready);
    return keep(key, image);
}

} // namespace markwell
