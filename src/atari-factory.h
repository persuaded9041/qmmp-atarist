// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <qmmp/decoderfactory.h>
#include <utility>

using AtariTrackList = decltype(std::declval<DecoderFactory &>().createPlayList(
    QString(), TrackInfo::Parts(), nullptr));

class AtariFactory final : public QObject, public DecoderFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qmmp.qmmp.DecoderFactoryInterface.1.0")
    Q_INTERFACES(DecoderFactory)

public:
    bool canDecode(QIODevice *input) const override;
    DecoderProperties properties() const override;
    Decoder *create(const QString &path, QIODevice *input) override;
    AtariTrackList createPlayList(const QString &path, TrackInfo::Parts parts,
                                     QStringList *ignored) override;
    MetaDataModel *createMetaDataModel(const QString &path, bool readOnly) override;
    QDialog *createSettings(QWidget *parent) override;
    void showAbout(QWidget *parent) override;
    QString translation() const override;
};
