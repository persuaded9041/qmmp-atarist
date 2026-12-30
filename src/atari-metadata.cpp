// SPDX-License-Identifier: GPL-2.0-only
#include "atari-metadata.h"
#include "atari-format.h"

#include <QDebug>
#include <QCoreApplication>
#include <QCache>
#include <QDateTime>
#include <QMutex>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QIODevice>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace atari {
namespace {
constexpr qint64 maxMetadataBytes = 1024 * 1024;
constexpr int probeStartTimeoutMs = 3000;
constexpr int probeTimeoutMs = 8000;

QString jsonText(const QJsonObject &object, const char *key)
{
    const auto value = object.value(QString::fromLatin1(key));
    if (value.isString())
        return value.toString().trimmed();
    if (value.isDouble())
        return QString::number(value.toInt());
    return {};
}

QJsonObject albumMetadata(const QDir &directory)
{
    QFile file(directory.filePath(QStringLiteral("metadata.json")));
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxMetadataBytes)
        return {};

    const auto bytes = file.read(maxMetadataBytes + 1);
    if (bytes.size() > maxMetadataBytes)
        return {};

    const auto document = QJsonDocument::fromJson(bytes);
    if (!document.isObject() ||
        document.object().value(QStringLiteral("version")).toInt() != 1)
        return {};

    return document.object();
}

QString findCover(const QDir &directory, const QJsonObject &album)
{
    QStringList candidates;
    const auto custom = jsonText(album, "cover");
    const QStringList extensions = {QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                    QStringLiteral("png"), QStringLiteral("webp")};

    // Cover paths are relative filenames, not arbitrary paths.
    if (!custom.isEmpty() && QFileInfo(custom).fileName() == custom &&
        extensions.contains(QFileInfo(custom).suffix().toLower()))
        candidates << custom;

    candidates << QStringLiteral("cover.jpg") << QStringLiteral("cover.png")
               << QStringLiteral("folder.jpg") << QStringLiteral("folder.png");

    for (const auto &candidate : candidates) {
        const QFileInfo image(directory.filePath(candidate));
        if (image.isFile() && image.isReadable())
            return image.absoluteFilePath();
    }
    return {};
}
}

QString helperPath()
{
    const auto overridePath = qEnvironmentVariable("QMMP_ATARI_HELPER");
    if (!overridePath.isEmpty()) return overridePath;
#ifdef Q_OS_WIN
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("qmmp-atari-helper.exe"));
#else
    return QDir::homePath() + QStringLiteral("/.local/libexec/qmmp-atari-helper");
#endif
}

int loopCount()
{
    return qBound(minLoops, QSettings().value(QStringLiteral("Atari/loops"), defaultLoops).toInt(),
                  maxLoops);
}

int autoFadeThreshold()
{
    return qBound(0, QSettings().value(QStringLiteral("Atari/auto_fade_min_seconds"),
                                      defaultAutoFadeSeconds).toInt(), maxAutoFadeSeconds);
}

bool debugEnabled() { return qEnvironmentVariableIsSet("QMMP_ATARI_DEBUG"); }

QString sourcePath(const QString &path, int *subsong)
{
    if (subsong) *subsong = 0;
    if (!path.startsWith(QStringLiteral("atariaudio://"))) return path;
    const auto start = QStringLiteral("atariaudio://").size();
    const auto hash = path.lastIndexOf(QLatin1Char('#'));
    if (hash < start) return {};
    bool ok = false;
    const auto sub = path.mid(hash+1).toInt(&ok);
    if (!ok || sub < 1 || sub > 128) return {};
    if (subsong) *subsong = sub;
    return path.mid(start, hash-start);
}

QString subsongPath(const QString &path, int sub)
{
    return QStringLiteral("atariaudio://") + QFileInfo(path).absoluteFilePath() +
           QLatin1Char('#') + QString::number(sub);
}

LoopPolicy loopOverride(const QString &path, int subsong)
{
    int requested = 0;
    const QFileInfo file(sourcePath(path, &requested));
    if (!subsong) subsong = requested;
    const auto tracks = albumMetadata(file.absoluteDir()).value(QStringLiteral("tracks")).toObject();
    auto value = tracks.value(file.fileName()).toObject().value(QStringLiteral("loop"));
    if (subsong > 0) {
        const auto specific = tracks.value(file.fileName() + QLatin1Char('#') +
                                           QString::number(subsong)).toObject().value(QStringLiteral("loop"));
        if (specific.isBool()) value = specific;
    }
    if (!value.isBool()) return LoopPolicy::Automatic;
    return value.toBool() ? LoopPolicy::ForceOn : LoopPolicy::ForceOff;
}

QStringList helperArguments(const QString &mode, const QString &path, int loops,
                            int threshold, LoopPolicy policy)
{
    int sub = 0;
    const auto file = sourcePath(path, &sub);
    const auto option = policy == LoopPolicy::ForceOn ? QStringLiteral("on") :
                        policy == LoopPolicy::ForceOff ? QStringLiteral("off") :
                        QStringLiteral("auto");
    return {mode, file, QString::number(sub), QString::number(loops),
            QString::number(threshold), option};
}

bool isAtariHeader(QIODevice *input)
{
    if (!input) return false;
    const auto b = input->peek(32);
    if (b.size() < 17) return false;
    if (b.startsWith("YM2!") || b.startsWith("YM3!") || b.startsWith("YM3b"))
        return true;
    if (b.mid(4,8) == "LeOnArD!" &&
        (b.startsWith("YM5!") || b.startsWith("YM6!") ||
         b.startsWith("MIX1") || b.startsWith("YMT1") || b.startsWith("YMT2")))
        return true;
    if (b.at(0) == char(0x60) && b.mid(12,4) == "SNDH") return true;
    if (b.startsWith("ICE!") || b.startsWith("Ice!")) return true;
    // The compressed form is identified again by the isolated renderer.
    return b.size() >= 22 && b.at(20) == char(0) && b.mid(2,5) == "-lh5-";
}

void mergeMetadata(const QString &path, TrackMetadata &info)
{
    const QFileInfo file(path);
    const QDir directory = file.absoluteDir();
    const auto album = albumMetadata(directory);
    const auto tracks = album.value(QStringLiteral("tracks")).toObject();
    auto track = tracks.value(file.fileName()).toObject();
    if (info.subsongCount > 1) {
        const auto specific = tracks.value(file.fileName() + QLatin1Char('#') +
                                           QString::number(info.subsong)).toObject();
        for (auto it = specific.constBegin(); it != specific.constEnd(); ++it)
            track.insert(it.key(), it.value());
    }

    info.tags = {{Qmmp::TITLE, info.title},
                 {Qmmp::ARTIST, info.artist},
                 {Qmmp::COMPOSER, info.artist}, {Qmmp::ALBUM, info.album}};
    if (!info.date.isEmpty()) info.tags[Qmmp::YEAR] = info.date.left(4);

    const auto setTag = [&](Qmmp::MetaData key, const QJsonObject &object, const char *name) {
        const auto value = jsonText(object, name);
        if (!value.isEmpty())
            info.tags[key] = value;
    };

    setTag(Qmmp::ALBUM, album, "album");
    setTag(Qmmp::ALBUMARTIST, album, "album_artist");
    setTag(Qmmp::YEAR, album, "year");
    setTag(Qmmp::GENRE, album, "genre");
    setTag(Qmmp::DISCNUMBER, album, "disc");
    setTag(Qmmp::TITLE, track, "title");
    setTag(Qmmp::ARTIST, track, "artist");
    setTag(Qmmp::COMPOSER, track, "composer");
    setTag(Qmmp::TRACK, track, "track");

    if (info.tags[Qmmp::TITLE].isEmpty())
        info.tags[Qmmp::TITLE] = file.completeBaseName();

    if (!info.tags.contains(Qmmp::TRACK)) {
        static const QRegularExpression numberedFile(QStringLiteral("^(\\d{1,4})(?:\\s+-\\s+|\\s+)"));
        const auto match = numberedFile.match(file.completeBaseName());
        if (match.hasMatch())
            info.tags[Qmmp::TRACK] = QString::number(match.captured(1).toInt());
    }

    if (info.subsongCount > 1) {
        if (jsonText(track, "title").isEmpty())
            info.tags[Qmmp::TITLE] += QStringLiteral(" (Subsong %1)").arg(info.subsong);
        if (jsonText(track, "track").isEmpty())
            info.tags[Qmmp::TRACK] = QString::number(info.subsong);
    }

    const auto arranger = jsonText(track, "arranger");
    if (!arranger.isEmpty())
        info.arranger = arranger;
    info.memoEn = jsonText(track, "memo_en");

    // The standard Comment tag preserves the original native notes.
    if (info.memo.isEmpty()) info.memo = jsonText(track, "memo");
    if (!info.memo.isEmpty())
        info.tags[Qmmp::COMMENT] = info.memo;

    info.cover = findCover(directory, album);
}

namespace {
bool runProbe(const QString &path, int loops, int threshold, LoopPolicy policy, TrackMetadata &info)
{
    QProcess process;
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    if (debugEnabled())
        process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    else
        process.setStandardErrorFile(QProcess::nullDevice());
    process.start(helperPath(), helperArguments(QStringLiteral("info"), path, loops, threshold, policy),
                  QIODevice::ReadOnly);
    if (!process.waitForStarted(probeStartTimeoutMs)) {
        qWarning() << "Atari: helper unavailable" << process.errorString();
        return false;
    }
    if (!process.waitForFinished(probeTimeoutMs)) {
        process.kill();
        process.waitForFinished(1000);
        qWarning() << "Atari: probe timed out";
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) return false;
    auto output = process.readAllStandardOutput();
    TrackMetadata result;
    qint64 numbers[10]{};
    for (auto &number : numbers) {
        const auto nl = output.indexOf('\n');
        if (nl < 0) return false;
        bool ok = false;
        number = output.left(nl).toLongLong(&ok);
        if (!ok) return false;
        output.remove(0,nl+1);
    }
    result.duration = numbers[0];
    result.loop = numbers[1];
    if (result.duration <= 0 || result.duration > maxDurationMs ||
        numbers[2] < 1 || numbers[2] > 128 || numbers[3] < 1 || numbers[3] > numbers[2] ||
        numbers[7] != rate || numbers[8] < 0 || numbers[8] > 1 ||
        numbers[9] < 0 || numbers[9] > int(FadeReason::Uncertain)) return false;
    result.subsongCount = int(numbers[2]);
    result.subsong = int(numbers[3]);
    result.tickRate = int(numbers[4]);
    result.estimated = numbers[5] != 0;
    result.clock = numbers[6];
    result.rate = int(numbers[7]);
    result.fade = numbers[8] != 0;
    result.fadeReason = FadeReason(numbers[9]);
    const auto fields = output.split('\0');
    if (fields.size() != 7 || !fields.last().isEmpty()) return false;
    const auto text = [&](int index) {
        const auto utf8 = QString::fromUtf8(fields[index]).trimmed();
        return utf8.contains(QChar::ReplacementCharacter) ?
                   QString::fromLatin1(fields[index]).trimmed() : utf8;
    };
    result.title = text(0);
    result.artist = text(1);
    result.date = text(2);
    result.ripper = text(3);
    result.creator = text(4);
    result.format = text(5);
    result.system = QStringLiteral("Atari ST / STE");
    if (result.format.startsWith(QStringLiteral("YM"))) result.memo = result.creator;
    info = result;
    return true;
}

struct ProbeCache {
    QMutex mutex;
    QCache<QString, TrackMetadata> tracks{512};
};

ProbeCache &nativeCache()
{
    static ProbeCache cache;
    return cache;
}

QString cacheKey(const QFileInfo &file, int sub, int loops, int threshold, LoopPolicy policy)
{
    return QStringList{file.absoluteFilePath(), QString::number(file.size()),
                       QString::number(file.lastModified().toMSecsSinceEpoch()),
                       QString::number(sub), QString::number(loops),
                       QString::number(threshold), QString::number(int(policy))}
                       .join(QChar(u'\0'));
}
}

bool probe(const QString &path, int loops, int threshold, TrackMetadata &info)
{
    int requested = 0;
    const auto filePath = sourcePath(path, &requested);
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly) || file.size() < 17 ||
        file.size() > qint64(maxFileSize) || !isAtariHeader(&file)) return false;
    file.close();

    const QFileInfo fileInfo(filePath);
    const auto policy = loopOverride(filePath, requested);
    const auto key = cacheKey(fileInfo, requested, loops, threshold, policy);
    TrackMetadata result;
    bool found = false;
    auto &cache = nativeCache();
    {
        QMutexLocker locker(&cache.mutex);
        if (const auto *cached = cache.tracks.object(key)) {
            result = *cached;
            found = true;
        }
    }

    if (!found) {
        if (!runProbe(path, loops, threshold, policy, result)) {
            // A driver that cannot be analyzed within the timeout is still
            // allowed to play normally, without a speculative extension.
            if (policy != LoopPolicy::Automatic ||
                !runProbe(path, loops, threshold, LoopPolicy::ForceOff, result)) return false;
            result.fadeReason = FadeReason::Uncertain;
        }
        // Plain SNDH paths select the native default subsong. Apply its
        // specific metadata policy even when it differs from the file policy.
        if (!requested && loopOverride(filePath, result.subsong) != policy)
            return probe(subsongPath(filePath, result.subsong), loops, threshold, info);
        QMutexLocker locker(&cache.mutex);
        cache.tracks.insert(key, new TrackMetadata(result));
        if (!requested)
            cache.tracks.insert(cacheKey(fileInfo, result.subsong, loops, threshold, policy),
                                new TrackMetadata(result));
    } else if (!requested && loopOverride(filePath, result.subsong) != policy) {
        return probe(subsongPath(filePath, result.subsong), loops, threshold, info);
    }
    // Only the native probe is cached. Sidecar metadata is always reread.
    mergeMetadata(filePath, result);
    info = result;
    return true;
}
}
