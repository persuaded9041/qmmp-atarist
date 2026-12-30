// SPDX-License-Identifier: GPL-2.0-only
#include <qmmp/decoderfactory.h>
#include <QCoreApplication>
#include <QFile>
#include <QPluginLoader>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <array>
#include <memory>
#include <type_traits>

namespace {
template<class T> const TrackInfo &track(const T &item)
{
    if constexpr (std::is_pointer_v<T>) return *item;
    else return item;
}

template<class T> void clearTracks(QList<T> &items)
{
    if constexpr (std::is_pointer_v<T>) qDeleteAll(items);
    items.clear();
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 5) return 1;
    QTemporaryDir directory;
    if (!directory.isValid()) return 2;
    qputenv("QMMP_ATARI_HELPER", argv[2]);
    qputenv("XDG_CACHE_HOME", QFile::encodeName(directory.path()));
    QCoreApplication::setOrganizationName(QStringLiteral("QmmpAtariTest"));
    QCoreApplication::setApplicationName(QStringLiteral("PluginSmokeTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    if (QProcess::execute(QString::fromLocal8Bit(argv[3]),
            {QString::fromLocal8Bit(argv[4]), QStringLiteral("--fixtures"), directory.path()}) != 0)
        return 3;

    QPluginLoader loader(QString::fromLocal8Bit(argv[1]));
    auto *factory = qobject_cast<DecoderFactory *>(loader.instance());
    if (!factory) { qCritical() << loader.errorString(); return 4; }
    if (factory->properties().shortName != QStringLiteral("atariaudio")) return 5;

    const auto ym = directory.filePath(QStringLiteral("diagnostic.ym"));
    QFile f(ym);
    if (!f.open(QIODevice::ReadOnly) || !factory->canDecode(&f)) return 6;
    auto tracks = factory->createPlayList(ym, TrackInfo::AllParts, nullptr);
    if (tracks.size() != 1 || track(tracks.first()).value(Qmmp::TITLE) != QStringLiteral("YM diagnostic")) {
        clearTracks(tracks);
        return 7;
    }
    clearTracks(tracks);

    const auto sndh = directory.filePath(QStringLiteral("diagnostic.sndh"));
    tracks = factory->createPlayList(sndh, TrackInfo::AllParts, nullptr);
    if (tracks.size() != 2 || track(tracks[0]).duration() < 1950 || track(tracks[0]).duration() > 2050 ||
        track(tracks[1]).duration() < 2950 || track(tracks[1]).duration() > 3050) {
        clearTracks(tracks);
        return 8;
    }
    const auto subsong = track(tracks[1]).path();
    const auto duration = track(tracks[1]).duration();
    clearTracks(tracks);
    std::unique_ptr<Decoder> decoder(factory->create(subsong, nullptr));
    if (!decoder || !decoder->initialize() || decoder->totalTime() != duration) return 9;

    std::array<unsigned char, 4096> first{}, second{};
    decoder->seek(500);
    if (decoder->read(first.data(), first.size()) != qint64(first.size())) return 10;
    decoder->seek(500);
    if (decoder->read(second.data(), second.size()) != qint64(second.size()) || first != second)
        return 11;
    bool audible = false;
    for (size_t i = 0; i < first.size(); i += 4) {
        if (first[i] != first[i+2] || first[i+1] != first[i+3]) return 12;
        audible |= first[i] != 0 || first[i+1] != 0;
    }
    return audible ? 0 : 13;
}
