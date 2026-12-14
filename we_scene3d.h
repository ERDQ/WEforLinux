// we_scene3d.h — Wallpaper Engine 3B sahneleri (model objeleri) için çizici.
//
// Sahne klasörünü (scene.json) kendisi okur: "model" objeleri (.mdl, bkz. we_model.h), her alt ağın
// materyali (WE shader'ı + dokular + sabitler), "light" objeleri, genel ortam renkleri ve kamera
// (eye/center/up + scripts/camera_*.json yolları). Materyallerin WE shader'ları partiküllerdeki gibi
// ShaderTranspiler ile GLSL 440'a çevrilip qsb ile derlenir ve QRhi ile, kendi renk + derinlik
// hedefine (QQuickRhiItem) çizilir. Böylece aydınlatma, araba boyası, kayan dokular vb. WE'nin
// kendi shader kodundan gelir.
//
// Uniform'lar WE adlarıyla doldurulur: g_ModelMatrix (mat4/mat3), g_ModelMatrixInverse,
// g_ViewProjectionMatrix, g_ModelViewProjectionMatrix, g_EyePosition, g_Time, g_LightsPosition[4],
// g_LightsColorRadius[4] (rgb = renk × yoğunluk, w = yarıçap), g_LightAmbientColor,
// g_LightSkylightColor, g_ViewRight/Up, g_Orientation*, g_TextureNResolution, materyal sabitleri.
#pragma once

#include <QQuickRhiItem>
#include <QImage>
#include <QMatrix4x4>
#include <QVector3D>
#include <QVector4D>
#include <memory>
#include <vector>

namespace WeScene3DData { struct Scene; }

class WeScene3D : public QQuickRhiItem {
    Q_OBJECT
    // Sahne klasörü (pkg_cache/<id>); scene.json ya da project.json "file" burada aranır
    Q_PROPERTY(QString sceneDir READ sceneDir WRITE setSceneDir NOTIFY sceneDirChanged)
    // Sahnede çizilebilen en az bir model var mı (QML yedek önizlemeyi buna göre gizler)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    // Kamera (her karede): 3B sahnedeki partiküllerin aynı kamerayla çizilmesi için. viewProjection
    // dünya -> GL kırpma uzayı (clip-space düzeltmesi yok); cameraRight/Up dünya uzayında birim vektör.
    Q_PROPERTY(QMatrix4x4 viewProjection READ viewProjection NOTIFY cameraChanged)
    Q_PROPERTY(QVector3D cameraRight READ cameraRight NOTIFY cameraChanged)
    Q_PROPERTY(QVector3D cameraUp READ cameraUp NOTIFY cameraChanged)
public:
    explicit WeScene3D(QQuickItem *parent = nullptr);
    ~WeScene3D() override;
    QString sceneDir() const { return m_sceneDir; }
    void setSceneDir(const QString &d);
    bool ready() const { return m_ready; }

    // Sahne klasörü 3B model objesi içeriyor mu (çizim desteklensin ya da desteklenmesin)
    static bool sceneHasModels(const QString &sceneDir);

    std::shared_ptr<WeScene3DData::Scene> scene() const { return m_scene; }
    QMatrix4x4 viewProjection() const { return m_viewProj; }
    QVector3D cameraRight() const { return m_camRight; }
    QVector3D cameraUp() const { return m_camUp; }
    double time() const { return m_time; }

signals:
    void sceneDirChanged();
    void readyChanged();
    void cameraChanged();

protected:
    QQuickRhiItemRenderer *createRenderer() override;

private:
    QString m_sceneDir;
    std::shared_ptr<WeScene3DData::Scene> m_scene;
    bool m_ready = false;
    double m_time = 0;
    QMetaObject::Connection m_frameConn;
    QMatrix4x4 m_viewProj;
    QVector3D m_camRight{1, 0, 0}, m_camUp{0, 1, 0};
    void updateCamera();
};
