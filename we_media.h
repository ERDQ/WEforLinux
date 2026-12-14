// we_media.h — Çalan medyanın bilgisi (WE "media integration" SceneScript olayları için).
//
// Kaynak: playerctl (MPRIS) alt süreç olarak, "-F" (takip) modunda. Değişiklikler sinyal olarak
// yayılır; WeSceneScripts bunları script'lerin mediaPlaybackChanged / mediaPropertiesChanged /
// mediaThumbnailChanged / mediaTimelineChanged fonksiyonlarına iletir.
#pragma once

#include <QObject>
#include <QProcess>
#include <QVariantMap>
#include <QColor>

class WeMedia : public QObject {
    Q_OBJECT
public:
    static WeMedia *instance();
    void acquire();
    void release();

    // Son bilinen durum: state (0 durdu, 1 çalıyor, 2 duraklatıldı), title, artist, albumTitle,
    // albumArtist, artUrl, position (sn), duration (sn), hasThumbnail, primaryColor... (r,g,b listeleri)
    QVariantMap state() const { return m_state; }

signals:
    void playbackChanged();
    void propertiesChanged();
    void thumbnailChanged();
    void timelineChanged();

private:
    explicit WeMedia(QObject *parent = nullptr);
    void onLine(const QString &line);
    void updateThumbnail(const QString &artUrl);

    QProcess *m_proc = nullptr;
    int m_refs = 0;
    QByteArray m_buf;
    QVariantMap m_state;
};
