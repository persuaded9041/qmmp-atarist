// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <QMap>
#include <QString>
#include <QStringList>
#include <qmmp/qmmp.h>
#include "atari-format.h"
class QIODevice;
namespace atari {
struct TrackMetadata
{
    qint64 duration = 0, loop = 0, clock = 0;
    int rate = 0, subsongCount = 1, subsong = 1, tickRate = 0;
    bool estimated = false, fade = false;
    FadeReason fadeReason = FadeReason::None;
    QString album, system, date, creator, ripper, format;
    QString title, artist, arranger, memo, memoEn, cover;
    QMap<Qmmp::MetaData, QString> tags;
};
QString helperPath();
int loopCount();
int autoFadeThreshold();
LoopPolicy loopOverride(const QString &path, int subsong = 0);
bool debugEnabled();
QString sourcePath(const QString &path, int *subsong = nullptr);
QString subsongPath(const QString &path, int sub);
QStringList helperArguments(const QString &mode, const QString &path, int loops,
                            int threshold, LoopPolicy policy);
bool isAtariHeader(QIODevice *input);
void mergeMetadata(const QString &path, TrackMetadata &track);
bool probe(const QString &path, int loops, int threshold, TrackMetadata &track);
}
