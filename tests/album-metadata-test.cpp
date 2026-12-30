// SPDX-License-Identifier: GPL-2.0-only
#include "atari-metadata.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QDataStream>
#include <QSettings>
#include <QTemporaryDir>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    if (!directory.isValid()) return 1;
    const auto path = directory.filePath(QStringLiteral("07 test.ym"));
    atari::TrackMetadata track;
    track.title = QStringLiteral("Native title");
    track.artist = QStringLiteral("Native author");
    track.date = QStringLiteral("1990");
    track.memo = QStringLiteral("Original notes");
    atari::mergeMetadata(path, track);
    if (track.tags.value(Qmmp::TRACK) != QStringLiteral("7") ||
        track.tags.value(Qmmp::YEAR) != QStringLiteral("1990") ||
        track.tags.value(Qmmp::COMMENT) != track.memo) return 2;
    QFile json(directory.filePath(QStringLiteral("metadata.json")));
    if (!json.open(QIODevice::WriteOnly)) return 3;
    json.write(R"({"version":1,"album":"Override","tracks":{"07 test.ym":{"track":12,"title":"Corrected","memo_en":"Translation","loop":true},"07 test.ym#2":{"track":18,"title":"Subsong two","loop":false},"07 test.ym#3":{"loop":"false"}}})");
    json.close();
    atari::mergeMetadata(path, track);
    if (track.tags.value(Qmmp::TRACK) != QStringLiteral("12") ||
        track.tags.value(Qmmp::ALBUM) != QStringLiteral("Override") ||
        track.tags.value(Qmmp::TITLE) != QStringLiteral("Corrected") ||
        track.memoEn != QStringLiteral("Translation") ||
        track.tags.value(Qmmp::COMMENT) != track.memo) return 4;
    track.subsongCount = 2;
    track.subsong = 2;
    atari::mergeMetadata(path, track);
    if (track.tags.value(Qmmp::TRACK) != QStringLiteral("18") ||
        track.tags.value(Qmmp::TITLE) != QStringLiteral("Subsong two")) return 5;
    int sub = 0;
    if (atari::sourcePath(atari::subsongPath(path, 2), &sub) != path || sub != 2) return 6;
    QByteArray header("YM5!LeOnArD!");
    header.resize(40);
    QBuffer buffer(&header);
    buffer.open(QIODevice::ReadOnly);
    if (!atari::isAtariHeader(&buffer) || buffer.pos() != 0) return 7;
    header.replace(0, 4, "FAKE");
    if (atari::isAtariHeader(&buffer)) return 8;
    if (atari::loopOverride(path) != atari::LoopPolicy::ForceOn ||
        atari::loopOverride(path, 2) != atari::LoopPolicy::ForceOff ||
        atari::loopOverride(atari::subsongPath(path, 2)) != atari::LoopPolicy::ForceOff ||
        atari::loopOverride(path, 3) != atari::LoopPolicy::ForceOn ||
        atari::loopOverride(directory.filePath(QStringLiteral("other.ym"))) != atari::LoopPolicy::Automatic)
        return 9;
    QCoreApplication::setOrganizationName(QStringLiteral("AtariPluginTest"));
    QCoreApplication::setApplicationName(QStringLiteral("LoopSettings"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    if (atari::autoFadeThreshold() != 10) return 10;
    QSettings().setValue(QStringLiteral("Atari/auto_fade_min_seconds"), 18);
    if (atari::autoFadeThreshold() != 18) return 11;
    QSettings().setValue(QStringLiteral("Atari/auto_fade_min_seconds"), -1);
    if (atari::autoFadeThreshold() != 0) return 12;

    // Exercise the real metadata-to-helper path, including a change to the
    // sidecar while the audio file (and hence the native cache key) is unchanged.
    if (argc > 1) {
        qputenv("QMMP_ATARI_HELPER", QByteArray(argv[1]));
        QByteArray ym("YM5!LeOnArD!");
        QDataStream stream(&ym, QIODevice::Append);
        stream << quint32(100) << quint32(1) << quint16(0) << quint32(2000000)
               << quint16(50) << quint32(0) << quint16(0);
        ym.append("Test\0Author\0Comment\0", 20);
        for (int reg = 0; reg < 16; ++reg) {
            QByteArray values(100, char(0));
            if (reg == 0) values.fill(char(180));
            if (reg == 7) values.fill(char(0x3e));
            if (reg == 8) values.fill(char(12));
            if (reg == 13) values.fill(char(0xff));
            ym.append(values);
        }
        ym.append("End!");
        QFile music(path);
        if (!music.open(QIODevice::WriteOnly) || music.write(ym) != ym.size()) return 13;
        music.close();
        atari::TrackMetadata on, off, again;
        if (!atari::probe(path, 1, 600, on) || !on.fade ||
            on.fadeReason != atari::FadeReason::OverrideOn) return 14;
        if (!json.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 15;
        json.write(R"({"version":1,"tracks":{"07 test.ym":{"loop":false}}})");
        json.close();
        if (!atari::probe(path, 1, 0, off) || off.fade ||
            off.fadeReason != atari::FadeReason::OverrideOff ||
            on.duration != off.duration+5000) return 16;
        if (!atari::probe(path, 1, 0, again) || again.duration != off.duration) return 17;
    }
    return 0;
}
