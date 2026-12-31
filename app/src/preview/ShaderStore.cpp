#include "ShaderStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QQuickWindow>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThreadPool>

#include <memory>

#include <rhi/qrhi.h>

#ifdef Q_OS_WIN
#include <private/qrhid3d11_p.h>
#endif

namespace plynth::app {

namespace {

#ifdef Q_OS_WIN

constexpr qsizetype kHashBytes = 32;
// A file above this is not from normal use, so it is left alone.
constexpr qint64 kMostBytes = 256ll * 1024 * 1024;

// The devices that were given the stored shaders, and the hash of what is on disk. Used by the window thread only.
QSet<QRhi*>& knownDevices()
{
    static QSet<QRhi*> devices;
    return devices;
}

QByteArray& storedHash()
{
    static QByteArray hash;
    return hash;
}

// The file, next to the other graphics caches, or in the settings folder a test run uses.
QString storeFile()
{
    const QString config = qEnvironmentVariable("PLYNTH_CONFIG_DIR");
    const QString folder = config.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                            : QDir(config).filePath(QStringLiteral("cache"));
    return QDir(folder).filePath(QStringLiteral("compiled-shaders-%1.bin").arg(QLatin1String(qVersion())));
}

// Gives the resource's device. Qt has no public way to ask for it.
struct DeviceOf : QRhiBuffer {
    static QRhiImplementation* get(QRhiBuffer* buffer) { return buffer->*(&DeviceOf::m_rhi); }
};

// Turns on collecting compiled shaders. Qt decides this when it makes the device, and for a view inside a widget
// window it leaves it off.
void collectShaders(QRhi* rhi)
{
    const std::unique_ptr<QRhiBuffer> buffer(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16));
    if (buffer)
        static_cast<QRhiD3D11*>(DeviceOf::get(buffer.get()))->rhiFlags |= QRhi::EnablePipelineCacheDataSave;
}

// Reads the stored shaders. Empty when there are none or the file is damaged.
QByteArray readStore()
{
    QFile file(storeFile());
    if (file.size() <= kHashBytes || file.size() > kMostBytes || !file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray all = file.readAll();
    const QByteArray data = all.mid(kHashBytes);
    const QByteArray hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
    if (all.left(kHashBytes) != hash)
        return {};
    storedHash() = hash;
    return data;
}

// The Direct3D 11 device of a window, or nothing.
QRhi* deviceOf(QQuickWindow* window)
{
    QRhi* rhi = window != nullptr ? window->rhi() : nullptr;
    return rhi != nullptr && rhi->backend() == QRhi::D3D11 ? rhi : nullptr;
}

#endif

}

void reuseCompiledShaders(QQuickWindow* window)
{
#ifdef Q_OS_WIN
    QRhi* rhi = deviceOf(window);
    if (rhi == nullptr || knownDevices().contains(rhi))
        return;
    knownDevices().insert(rhi);
    rhi->addCleanupCallback([](QRhi* gone) { knownDevices().remove(gone); });
    collectShaders(rhi);
    if (const QByteArray data = readStore(); !data.isEmpty())
        rhi->setPipelineCacheData(data);
#else
    Q_UNUSED(window)
#endif
}

void keepCompiledShaders(QQuickWindow* window)
{
#ifdef Q_OS_WIN
    QRhi* rhi = deviceOf(window);
    if (rhi == nullptr || !knownDevices().contains(rhi))
        return;
    const QByteArray data = rhi->pipelineCacheData();
    if (data.isEmpty() || data.size() > kMostBytes - kHashBytes)
        return;
    const QByteArray hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
    if (hash == storedHash())
        return;
    storedHash() = hash;
    QThreadPool::globalInstance()->start([data, hash, path = storeFile()]() {
        static QMutex one;
        const QMutexLocker lock(&one);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly) && file.write(hash) == hash.size() && file.write(data) == data.size())
            file.commit();
    });
#else
    Q_UNUSED(window)
#endif
}

}
