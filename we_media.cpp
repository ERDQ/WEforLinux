// we_media.cpp — bkz. we_media.h
#include "we_media.h"

#include <QCoreApplication>
#include <QStandardPaths>
#include <QImage>
#include <QUrl>
#include <QDebug>
#include <cmath>

WeMedia *WeMedia::instance() {
    static WeMedia *inst = new WeMedia(qApp);
    return inst;
}

WeMedia::WeMedia(QObject *parent) : QObject(parent) {
    m_state = {{"state", 0}, {"title", ""}, {"artist", ""}, {"albumTitle", ""}, {"albumArtist", ""},
               {"artUrl", ""}, {"position", 0.0}, {"duration", 0.0}, {"hasThumbnail", false}};
}

void WeMedia::acquire() {
    if (m_refs++ > 0) return;
    const QString exe = QStandardPaths::findExecutable("playerctl");
    if (exe.isEmpty()) { qWarning().noquote() << "[MEDIA] playerctl bulunamadı; medya olayları gelmeyecek"; return; }
    m_proc = new QProcess(this);
    m_proc->setStandardErrorFile(QProcess::nullDevice());
    connect(m_proc, &QProcess::readyReadStandardOutput, this, [this]() {
        m_buf += m_proc->readAllStandardOutput();
        int nl;
        while ((nl = m_buf.indexOf('\n')) >= 0) {
            onLine(QString::fromUtf8(m_buf.left(nl)));
            m_buf.remove(0, nl + 1);
        }
    });
    // Alanlar sekmeyle ayrılır; konum/süre mikro saniye
    m_proc->start(exe, {"-F", "metadata", "--format",
                        "{{status}}\t{{title}}\t{{artist}}\t{{album}}\t{{xesam:albumArtist}}\t{{mpris:artUrl}}\t{{position}}\t{{mpris:length}}"});
}

void WeMedia::release() {
    if (m_refs > 0 && --m_refs == 0 && m_proc) {
        m_proc->kill();
        m_proc->waitForFinished(300);
        m_proc->deleteLater();
        m_proc = nullptr;
    }
}

void WeMedia::onLine(const QString &line) {
    const QStringList f = line.split('\t');
    if (f.size() < 8) return;
    const int st = f[0] == "Playing" ? 1 : f[0] == "Paused" ? 2 : 0;
    const bool stateChanged = st != m_state.value("state").toInt();
    const bool propsChanged = f[1] != m_state.value("title").toString() || f[2] != m_state.value("artist").toString()
                              || f[3] != m_state.value("albumTitle").toString();
    const bool artChanged = f[5] != m_state.value("artUrl").toString();
    m_state["state"] = st;
    m_state["title"] = f[1];
    m_state["artist"] = f[2];
    m_state["albumTitle"] = f[3];
    m_state["albumArtist"] = f[4];
    m_state["position"] = f[6].toDouble() / 1e6;
    m_state["duration"] = f[7].toDouble() / 1e6;
    if (artChanged) updateThumbnail(f[5]);
    if (stateChanged) emit playbackChanged();
    if (propsChanged) emit propertiesChanged();
    if (artChanged) emit thumbnailChanged();
    emit timelineChanged();
}

// WE, kapaktan birkaç renk çıkarıp script'e veriyor (birincil/ikincil/üçüncül, metin, yüksek
// kontrast). [YAKLAŞIK] Kapağın baskın renkleri doygunluk ağırlıklı ton histogramından.
void WeMedia::updateThumbnail(const QString &artUrl) {
    m_state["artUrl"] = artUrl;
    const QString path = artUrl.startsWith("file:") ? QUrl(artUrl).toLocalFile() : QString();
    QImage img = path.isEmpty() ? QImage() : QImage(path);
    m_state["hasThumbnail"] = !img.isNull();
    auto toList = [](const QColor &c) { return QVariantList{c.redF(), c.greenF(), c.blueF()}; };
    if (img.isNull()) {
        for (const char *k : {"primaryColor", "secondaryColor", "tertiaryColor", "textColor", "highContrastColor"})
            m_state[k] = QVariantList{0.0, 0.0, 0.0};
        return;
    }
    img = img.scaled(48, 48, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    double bins[36] = {0};
    double sumR[36] = {0}, sumG[36] = {0}, sumB[36] = {0};
    double avgR = 0, avgG = 0, avgB = 0;
    for (int y = 0; y < img.height(); ++y) for (int x = 0; x < img.width(); ++x) {
        const QColor c(img.pixel(x, y));
        avgR += c.redF(); avgG += c.greenF(); avgB += c.blueF();
        const double w = c.hsvSaturationF() * c.valueF() + 0.02;
        const int b = qBound(0, int(c.hsvHueF() * 36), 35);
        bins[b] += w; sumR[b] += c.redF() * w; sumG[b] += c.greenF() * w; sumB[b] += c.blueF() * w;
    }
    const double n = img.width() * img.height();
    QColor picks[3];
    bool used[36] = {false};
    for (int k = 0; k < 3; ++k) {
        int best = -1;
        for (int b = 0; b < 36; ++b) if (!used[b] && (best < 0 || bins[b] > bins[best])) best = b;
        if (best < 0 || bins[best] <= 0) { picks[k] = QColor::fromRgbF(float(avgR / n), float(avgG / n), float(avgB / n)); continue; }
        for (int d = -2; d <= 2; ++d) used[(best + d + 36) % 36] = true;
        picks[k] = QColor::fromRgbF(float(sumR[best] / bins[best]), float(sumG[best] / bins[best]), float(sumB[best] / bins[best]));
    }
    const double lum = 0.299 * picks[0].redF() + 0.587 * picks[0].greenF() + 0.114 * picks[0].blueF();
    m_state["primaryColor"] = toList(picks[0]);
    m_state["secondaryColor"] = toList(picks[1]);
    m_state["tertiaryColor"] = toList(picks[2]);
    m_state["textColor"] = lum > 0.5 ? QVariantList{0.0, 0.0, 0.0} : QVariantList{1.0, 1.0, 1.0};
    m_state["highContrastColor"] = lum > 0.5 ? QVariantList{0.0, 0.0, 0.0} : QVariantList{1.0, 1.0, 1.0};
}
