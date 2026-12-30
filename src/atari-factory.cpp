// SPDX-License-Identifier: GPL-2.0-only
#include "atari-factory.h"
#include "atari-metadata.h"
#include "atari-format.h"
#include "pcm-process.h"

#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QFormLayout>
#include <QMessageBox>
#include <QSettings>
#include <QSpinBox>
#include <qmmp/metadatamodel.h>

namespace {
using namespace atari;

class DecoderAtari final : public Decoder
{
public:
    explicit DecoderAtari(const QString &path) : m_path(path) {}

    bool initialize() override
    {
        m_loops = loopCount();
        m_threshold = autoFadeThreshold();
        if (!probe(m_path, m_loops, m_threshold, m_info))
            return false;

        configure(m_info.rate, channels, Qmmp::PCM_S16LE);
        addMetaData(m_info.tags);
        setProperty(Qmmp::FORMAT_NAME, m_info.format);
        return start();
    }

    qint64 totalTime() const override { return m_info.duration; }
    int bitrate() const override { return m_info.rate * bitsPerSample * channels / 1000; }

    void seek(qint64 position) override
    {
        const auto ms = qBound<qint64>(0, position, m_info.duration);
        m_failed = !m_pcm.seek((ms * m_info.rate / 1000) * bytesPerFrame);
    }

    qint64 read(unsigned char *data, qint64 maxSize) override
    {
        if (m_failed)
            return -1;

        const qint64 target = (maxSize / bytesPerFrame) * bytesPerFrame;
        if (target <= 0)
            return 0;

        qint64 size = m_pcm.read(data, target);
        if (size < 0) {
            m_failed = true;
            return -1;
        }
        if (size % bytesPerFrame != 0) {
            qWarning() << "ATARI: incomplete PCM frame";
            m_failed = true;
            size -= size % bytesPerFrame;
        }
        return size;
    }

private:
    bool start()
    {
        const auto cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        const auto directory = QDir(cacheRoot).filePath(QStringLiteral("atari"));
        const auto program = QFile::encodeName(helperPath()).toStdString();
        std::vector<std::string> args;
        for (const auto &argument : helperArguments(QStringLiteral("play"), m_path, m_loops, m_threshold,
                                                    m_info.fade ? LoopPolicy::ForceOn : LoopPolicy::ForceOff))
            args.push_back(argument.toUtf8().toStdString());

        if (!cacheRoot.isEmpty() && QDir().mkpath(directory) &&
            m_pcm.start(program, args, QFile::encodeName(directory).toStdString(), debugEnabled()))
            return true;
        return m_pcm.start(program, args, QFile::encodeName(QDir::tempPath()).toStdString(),
                           debugEnabled());
    }

    QString m_path;
    int m_loops = defaultLoops;
    int m_threshold = defaultAutoFadeSeconds;
    TrackMetadata m_info;
    bool m_failed = false;
    PcmProcess m_pcm;
};

class AtariMetadataModel final : public MetaDataModel
{
public:
    explicit AtariMetadataModel(const TrackMetadata &metadata)
        : MetaDataModel(true), m_data(metadata) {}

    QList<MetaDataItem> extraProperties() const override
    {
        QList<MetaDataItem> items;
        if (!m_data.arranger.isEmpty())
            items << MetaDataItem(QStringLiteral("Arranger"), m_data.arranger.toHtmlEscaped());

        if (!m_data.memoEn.isEmpty() && m_data.memoEn != m_data.memo) {
            // Qmmp's Summary dialog renders extra property values as HTML.
            const auto translation = m_data.memoEn.toHtmlEscaped()
                                         .replace(QLatin1Char('\n'), QStringLiteral("<br/>"));
            items << MetaDataItem(QStringLiteral("Comment (English translation)"), translation);
        }

        const auto add = [&](const QString &label, const QString &value) {
            if (!value.isEmpty()) items << MetaDataItem(label, value.toHtmlEscaped());
        };
        add(QStringLiteral("System"), m_data.system);
        add(QStringLiteral("Ripper"), m_data.ripper);
        if (!m_data.creator.isEmpty() && m_data.creator != m_data.memo)
            add(QStringLiteral("Converter"), m_data.creator);
        if (m_data.subsongCount > 1)
            add(QStringLiteral("Subsong"), QStringLiteral("%1 / %2").arg(m_data.subsong).arg(m_data.subsongCount));
        if (m_data.tickRate > 0)
            items << MetaDataItem(QStringLiteral("Player frequency"), m_data.tickRate, QStringLiteral("Hz"));
        if (m_data.clock > 0)
            items << MetaDataItem(QStringLiteral("YM2149 clock"), m_data.clock, QStringLiteral("Hz"));
        if (m_data.loop > 0)
            items << MetaDataItem(QStringLiteral("Loop length"), m_data.loop, QStringLiteral("ms"));
        QString fadeReason;
        switch (m_data.fadeReason) {
        case FadeReason::ExplicitLoop: fadeReason = QStringLiteral("Explicit YM loop"); break;
        case FadeReason::DetectedLoop: fadeReason = QStringLiteral("Detected audio recurrence"); break;
        case FadeReason::OverrideOn: fadeReason = QStringLiteral("Enabled by metadata"); break;
        case FadeReason::OverrideOff: fadeReason = QStringLiteral("Disabled by metadata"); break;
        case FadeReason::BelowThreshold: fadeReason = QStringLiteral("Below automatic fade threshold"); break;
        case FadeReason::Uncertain: fadeReason = QStringLiteral("No confident loop detection"); break;
        default: break;
        }
        add(QStringLiteral("Loop fade-out"), m_data.fade ? QStringLiteral("5 seconds") :
            QStringLiteral("Disabled"));
        add(QStringLiteral("Fade-out reason"), fadeReason);
        if (m_data.estimated)
            add(QStringLiteral("Duration"), QStringLiteral("Estimated (no timing information)"));
        return items;
    }

    QString coverPath() const override { return m_data.cover; }

private:
    TrackMetadata m_data;
};
}

bool AtariFactory::canDecode(QIODevice *input) const
{
    return isAtariHeader(input);
}

DecoderProperties AtariFactory::properties() const
{
    DecoderProperties result;
    result.name = tr("Atari YM / SNDH (AtariAudio)");
    result.shortName = QStringLiteral("atariaudio");
    result.filters = {QStringLiteral("*.ym"), QStringLiteral("*.YM"),
                      QStringLiteral("*.sndh"), QStringLiteral("*.SNDH"),
                      QStringLiteral("*.snd"), QStringLiteral("*.SND")};
    result.protocols = {QStringLiteral("atariaudio")};
    result.priority = -100;
    result.description = tr("Atari YM / SNDH music files");
    result.noInput = true;
    result.hasAbout = true;
    result.hasSettings = true;
    return result;
}

Decoder *AtariFactory::create(const QString &path, QIODevice *)
{
    return new DecoderAtari(path);
}

AtariTrackList AtariFactory::createPlayList(const QString &path, TrackInfo::Parts parts,
                                            QStringList *)
{
    TrackMetadata metadata;
    if (!probe(path, loopCount(), autoFadeThreshold(), metadata))
        return {};

    const auto makeItem = [&](const QString &itemPath, const TrackMetadata &track) {
        TrackInfo info(itemPath);
        info.setDuration(track.duration);
        if (parts & TrackInfo::MetaData)
            info.setValues(track.tags);
        if (parts & TrackInfo::Properties) {
            info.setValue(Qmmp::FORMAT_NAME, track.format);
            info.setValue(Qmmp::SAMPLERATE, track.rate);
            info.setValue(Qmmp::CHANNELS, channels);
            info.setValue(Qmmp::BITS_PER_SAMPLE, bitsPerSample);
            info.setValue(Qmmp::BITRATE, track.rate * bitsPerSample * channels / 1000);
        }
#if QMMP_VERSION_INT >= 0x020400
        return info;
#else
        return new TrackInfo(info);
#endif
    };
    int requested = 0;
    sourcePath(path, &requested);
    if (requested || metadata.subsongCount == 1) return {makeItem(path, metadata)};
    AtariTrackList items;
    // Qmmp's virtual-track protocol preserves the selected subsong in playlists.
    for (int sub = 1; sub <= metadata.subsongCount; ++sub) {
        const auto itemPath = subsongPath(path, sub);
        TrackMetadata track;
        if (sub == metadata.subsong) track = metadata;
        else if (!probe(itemPath, loopCount(), autoFadeThreshold(), track)) continue;
        items << makeItem(itemPath, track);
    }
    return items;
}

MetaDataModel *AtariFactory::createMetaDataModel(const QString &path, bool)
{
    TrackMetadata metadata;
    return probe(path, loopCount(), autoFadeThreshold(), metadata)
               ? new AtariMetadataModel(metadata) : nullptr;
}

QDialog *AtariFactory::createSettings(QWidget *parent)
{
    auto *dialog = new QDialog(parent);
    dialog->setWindowTitle(tr("Atari settings"));
    auto *form = new QFormLayout(dialog);

    auto *count = new QSpinBox(dialog);
    count->setRange(minLoops, maxLoops);
    count->setValue(loopCount());
    form->addRow(tr("Loop count (explicit YM loop points)"), count);

    auto *threshold = new QSpinBox(dialog);
    threshold->setRange(0, maxAutoFadeSeconds);
    threshold->setSuffix(tr(" s"));
    threshold->setValue(autoFadeThreshold());
    threshold->setToolTip(tr("Tracks shorter than this are not automatically faded. "
                             "Explicit YM loop points and metadata overrides take precedence."));
    form->addRow(tr("Minimum duration for automatic fade-out"), threshold);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [dialog, count, threshold]() {
        QSettings settings;
        settings.setValue(QStringLiteral("Atari/loops"), count->value());
        settings.setValue(QStringLiteral("Atari/auto_fade_min_seconds"), threshold->value());
        dialog->accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return dialog;
}

void AtariFactory::showAbout(QWidget *parent)
{
    QMessageBox::about(parent, tr("Atari ST for Qmmp"),
        tr("Atari ST for Qmmp %1 — AtariAudio 1.31 by Arnaud Carré. GPL-2.0.\n\nDeveloped with the assistance of ChatGPT (OpenAI).")
            .arg(QStringLiteral(ATARI_PLUGIN_VERSION)));
}

QString AtariFactory::translation() const
{
    return {};
}
