// we_particles.h — Wallpaper Engine partikül sistemlerinin doğrudan simülasyonu ve çizimi.
//
// Eskiden sahnedeki her partikül sistemi QtQuick.Particles ile "glowdot" sprite'ı, sabit yukarı
// hız ve 60px'lik bir daire emitter olarak çiziliyordu; preset'in dokusu, emitter'ı, initializer
// ve operator'ları, renderer'ı (rope/trail) ve blend modu yok sayılıyordu.
//
// WeParticles bir QQuickItem: preset JSON'unu (children dahil) kendisi okur, partikülleri CPU'da
// WE'nin modeline göre simüle eder ve tek bir QSG düğüm ağacıyla (sistem başına bir geometri
// düğümü, kendi shader'ı) çizer.
//
// Koordinatlar: partiküller sistemin YEREL uzayında (WE: x sağ, y yukarı) yaşar; çizimde objenin
// dünya matrisi (origin/angles/scale/parent zinciri) uygulanır, sonra canvas -> item pikseli
// (y aşağı) dönüşümü yapılır. Item, QML'de sahne canvas'ını kaplayan konteynerin içine konur.
//
// Hata ayıklama ortam değişkenleri:
//   WE_PARTICLE_DEBUG=1  saniyede bir sistem başına parçacık/vertex/doku bilgisi yazar
//   WE_PARTICLE_FLAT=1   dokular yerine opak beyaz kareler çizer (geometri görünüyor mu?)
//   WE_PARTICLE_SKIP=a,b preset yolu bu parçalardan birini içeren sistemleri yüklemez (hangi sistem ne çiziyor?)
//
// Kaynak semantik: WE'nin kendi shader'ları (assets/shaders/genericparticle.*, common_particles.h).
// Shader'ın göremediği kısımlar (operator/initializer davranışları) [YAKLAŞIK] olarak işaretli.
#pragma once

#include <QQuickItem>
#include <QVariantMap>
#include <QJsonObject>
#include <QJsonArray>
#include <QVector3D>
#include <QMatrix4x4>
#include <QImage>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <vector>
#include <memory>
#include "we_keyframes.h"

namespace WeParticle {

// ---------------------------------------------------------------- tanımlar (preset'ten okunur)

struct Range1 { double min = 0, max = 0, exponent = 1; };
struct Range3 { QVector3D min, max; double exponent = 1; };

// "audioprocessing*" alanları (ses tepkisi). WE kuralı:
//   v = max(bant[start..end])   kaynak: sahnenin 16 bantlık yumuşatılmış spektrumu
//       mode 1 sol, 2 sağ, 3 stereo ((L+R)·0.5), diğerleri: tepki yok
//   t = clamp((v − lo) / (hi − lo), 0, 1);  çarpan = clamp(pow(t²·(3 − 2t), exponent), 0, 1)
// Varsayılanlar: mode 0, exponent 2, bounds "0.8 1.0", frequencystart 0, frequencyend 1
// (ikisi de 0..15'e kırpılır, ters verilirse yer değiştirir).
struct AudioResponse {
    int mode = 0;
    double exponent = 2, lo = 0.8, hi = 1.0;
    int start = 0, end = 1;
    bool active() const { return mode >= 1 && mode <= 3; }
};

struct EmitterDef {
    enum Kind { Sphere, Box } kind = Sphere;
    AudioResponse audio;         // sesle çarpılan: rate
    double rate = 0;
    QVector3D origin;
    QVector3D directions{1, 1, 1};
    QVector3D sign;              // 0: iki yön, +1/-1: sadece o yön
    QVector3D distMin, distMax;  // küre: x kullanılır; kutu: eksen bazında
    double speedMin = 0, speedMax = 0;   // merkezden dışa başlangıç hızı (küre ve kutu)
    double cone = 0;             // küre: koni (0 tam küre, 0.5 yarım küre, 1 tek yön +x)
    int instantaneous = 0;       // başlangıçta bir kerede üretilen sayı
    double delay = 0, duration = 0;      // duration 0 = sonsuz
    int controlPoint = -1;       // emitter bir kontrol noktasına bağlıysa
};

struct OperatorDef {
    // Her karede her partikül için çalışır: parametreler yüklemede bir kez sayıya çevrilir
    // (eskiden her çağrıda JSON'dan okunuyordu; yüzlerce partikülde GUI iş parçacığı %90+).
    enum Kind { Unknown, Movement, AngularMovement, AlphaFade, SizeChange, AlphaChange, ColorChange,
                OscillateAlpha, OscillateSize, OscillatePosition, Turbulence, Vortex, ControlPointAttract, CapVelocity,
                ReduceMovement };
    Kind kind = Unknown;
    QString name;
    QJsonObject json;
    QVector3D v0, v1, mask{1, 1, 0};
    double p[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    int cp = 0;
    AudioResponse audio;         // turbulence / vortex: hız sesle çarpılır
    // WE yaş penceresi: blendinstart/end, blendoutstart/end (varsayılan 0 0 1 1 → w = 1)
    double win[4] = {-0.0001, 0, 1, 1.0001};
    double window(double f) const {
        auto c = [](double x) { return x < 0 ? 0.0 : x > 1 ? 1.0 : x; };
        return c((f - win[0]) / (win[1] - win[0])) * c((win[3] - f) / (win[3] - win[2]));
    }
};

struct InitializerDef {
    QString name;
    QJsonObject json;
    AudioResponse audio;         // turbulentvelocityrandom: faz aralığı sesle çarpılır
    // Sık kullanılanların parametreleri yüklemede bir kez sayıya çevrilir (saniyede binlerce partikül
    // doğan sistemlerde her doğumda JSON'dan okumak ve adla karşılaştırmak CPU'nun büyük kısmını yiyordu).
    enum Kind { Other, Lifetime, Size, Alpha, Color, Velocity, Rotation, AngularVelocity, TurbulentVelocity };
    Kind kind = Other;
    double ex = 1;               // exponent
    QVector3D a, b;              // min/max (vektör ya da x bileşeni sayı)
    QVector3D fwd, axis;         // turbulentvelocityrandom
    double t[7] = {0, 0, 0, 0, 0, 0, 0};   // turbulentvelocityrandom: scale, timescale, offset, phmin, phmax, speedmin, speedmax
};

struct SpriteFrame { float u0, v0, u1, v1, frameTime; };

struct CustomShader;             // we_particles.cpp: paketin kendi partikül shader'ı (çevrilmiş)

struct MaterialDef {
    QString texturePath;         // çözülmüş .tex yolu
    QImage image;                // RGBA, R8/RG88 dönüşümü yapılmış (yerleşik genericparticle yolu için)
    QImage rawImage;             // TexDecoder'ın ham çıktısı (özel shader dokuyu kendisi yorumlar)
    std::vector<QImage> extraImages;     // özel shader: g_Texture1.. (yoksa beyaz)
    std::shared_ptr<CustomShader> custom; // null = yerleşik genericparticle eşdeğeri
    QImage normalImage;          // REFRACT: normal map (g_Texture1, ham)
    int normalFormat = 0;        // 0 rgba, 1 rg88, 2 dxt/bc (WE DecompressNormalWithMask)
    double refractAmount = 0.05; // g_RefractAmount
    int texFlags = 0;            // TEXI bayrakları: 1 = NoInterpolation (en yakın piksel), 2 = ClampUVs
    bool additive = false;
    bool opaque = false;
    double overbright = 1.0;
    std::vector<SpriteFrame> frames;     // boşsa sprite sheet yok
    double sheetDuration = 0;
    double textureRatio = 1.0;   // kare yükseklik/genişlik
};

struct ChildDef;

struct SystemDef {
    QString presetPath;
    int maxCount = 1000;
    int flags = 0;               // 1 = dünya uzayı, 4 = perspektif (z derinliği kamerayla izdüşürülür)
    // Materyal REFRACT=1: WE bu partikülleri arkadaki görüntüyü normal map'le bükerek çizer
    // (renk = sahne × şablon doku). Arkadaki görüntüye erişimimiz olmadığından düz çizmek
    // gürültülü beyaz/siyah lekeler veriyordu; WE'de neredeyse görünmez oldukları için çizilmez.
    bool refract = false;
    double startTime = 0;
    // Sahne ortografik (2B) mi: WE eksik ayarların varsayılanlarını buna göre seçer
    // (2B/3B ayrımı sahne bayrağından; ör. turbulence timescale 2B'de 20, 3B'de 1).
    bool ortho = true;
    QVector3D presetColor{1, 1, 1};   // override renk kaydırmasının referansı (preset colorn ya da colorrandom ortası)
    std::vector<EmitterDef> emitters;
    std::vector<InitializerDef> initializers;
    std::vector<OperatorDef> operators;
    enum Renderer { Sprite, SpriteTrail, Rope, RopeTrail } renderer = Sprite;
    // "renderer": [] -> sistem görünmez (sadece eventfollow çocuklarını taşır; Pac-Man hayaletleri)
    bool invisible = false;
    double trailLength = 0.05, trailMaxLength = 10, trailMinLength = 0;
    int ropeSegments = 10;       // ropetrail: iz uzunluğu (örnek sayısı)
    int subdivision = 0;
    enum AnimMode { Sequence, RandomFrame, Once } animMode = Sequence;
    double sequenceMultiplier = 1.0;
    MaterialDef material;
    QVector3D cpOffset[8];
    int cpFlags[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::vector<ChildDef> children;
};

struct ChildDef {
    enum Type { Static, EventFollow, EventSpawn, EventDeath } type = Static;
    QVector3D origin;
    QVector3D scale{1, 1, 1};
    double angleZ = 0;           // radyan
    double probability = 1.0;
    int maxCount = -1;
    std::shared_ptr<SystemDef> def;
};

// Sahne objesinin instanceoverride çarpanları
struct InstanceOverride {
    double rate = 1, lifetime = 1, size = 1, speed = 1, alpha = 1, count = 1, brightness = 1;
    // "color"/"colorn": preset'te colorrandom varsa onun min/max renkleri
    // HSV'de (override − preset'in "colorn"u [yoksa colorrandom min/max ortalaması]) kadar kaydırılır (hue döner, doygunluk ve
    // parlaklık 0..1'e kırpılır). Renk initializer'ı yoksa override taban renk olur.
    // Eskiden rengi doğrudan değiştiriyordu: gri duman + colorn "1 1 1" saf beyaz pus oluyordu (A Lonely Winter);
    // WE'de referans dumanın kendi grisi (~0.51) olduğundan beyaza kayar; renkli override'larda ton da kayar.
    bool hasColor = false;
    QVector3D color{1, 1, 1};
    // "controlpointN": preset'teki kontrol noktası ofsetinin yerine geçer (aynı bayrak anlamıyla;
    // ör. bayrak 2 = dünya uzayı). Sadece kök sisteme uygulanır.
    bool hasCp[8] = {false, false, false, false, false, false, false, false};
    QVector3D cp[8];
};

// ---------------------------------------------------------------- çalışma zamanı

struct Particle {
    QVector3D pos, vel;
    QVector3D rot, angVel;
    QVector3D osc;               // oscillateposition ofseti (pos'a eklenmeden çizilir)
    QVector3D color{1, 1, 1}, baseColor{1, 1, 1};
    double alpha = 1, baseAlpha = 1;
    double size = 20, baseSize = 20;
    double age = 0, life = 1;
    float seed[4];               // operator'ların parçacık başına rastgele değerleri
    int frame = 0;               // randomframe
    int followIndex = -1;        // eventfollow: izlenen ebeveyn parçacık
    quint32 followSerial = 0;
    quint32 serial = 0;
    std::vector<QVector3D> trail; // ropetrail geçmişi
    std::vector<double> trailT;   // her geçmiş noktasının zamanı (sistem saati)
};

struct SystemRuntime {
    QVector3D cpSim[8];          // kontrol noktaları (simülasyon uzayında), karede bir hesaplanır
    std::shared_ptr<SystemDef> def;
    QMatrix4x4 local;            // ebeveyn sistem uzayından bu sistemin uzayına (children için)
    std::vector<Particle> particles;
    std::vector<double> emitAccum;
    double time = 0;
    quint32 nextSerial = 1;
    quint64 sequenceCounter = 0;
    ChildDef::Type childType = ChildDef::Static;
    double childProbability = 1.0;
    int parentIndex = -1;        // runtimes içindeki ebeveyn
    std::vector<int> childIndices;
    // ebeveyn olayları (bu karede doğan / ölen parçacık konumları)
    std::vector<QVector3D> spawnedThisStep, diedThisStep;
    std::vector<double> opAudio;      // operatör başına ses çarpanı (karede bir hesaplanır)
    std::vector<char> deadScratch;    // stepSystem: bu adımda ölenler (paralel faz → sıralı temizlik)
};

} // namespace WeParticle

class WeParticlesItem : public QQuickItem {
    Q_OBJECT
    // C++ (WallpaperManager::resolveParticleSystems) tarafından üretilen sistem tanımı:
    //   presetPath, roots (arama kökleri: paket + WE assets), matrix (16 sayı, sütun-ana),
    //   canvasW, canvasH, override (instanceoverride haritası), name
    Q_PROPERTY(QVariantMap config READ config WRITE setConfig NOTIFY configChanged)
    // İmlecin item koordinatlarındaki konumu (kontrol noktası "fare" bayrağı için)
    Q_PROPERTY(qreal mouseX READ mouseX WRITE setMouseX)
    Q_PROPERTY(qreal mouseY READ mouseY WRITE setMouseY)
    Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
    // REFRACT partikülleri için arkadaki görüntü: QML'in verdiği ShaderEffectSource (doku sağlayıcı)
    Q_PROPERTY(QQuickItem *backgroundTexture MEMBER m_bgTexture)
    // 3B sahne (WeScene3D): partiküller dünya biriminde; kameraya bakan kareler bu matrisle çizilir
    Q_PROPERTY(bool scene3D MEMBER m_scene3D)
    Q_PROPERTY(QMatrix4x4 viewProjection MEMBER m_viewProj)
    Q_PROPERTY(QVector3D cameraRight MEMBER m_camRight)
    Q_PROPERTY(QVector3D cameraUp MEMBER m_camUp)
    Q_PROPERTY(bool hasRefract READ hasRefract NOTIFY configChanged)
public:
    explicit WeParticlesItem(QQuickItem *parent = nullptr);
    ~WeParticlesItem() override;

    QVariantMap config() const { return m_config; }
    void setConfig(const QVariantMap &c);
    qreal mouseX() const { return m_mouseX; }
    qreal mouseY() const { return m_mouseY; }
    void setMouseX(qreal v) { m_mouseX = v; }
    void setMouseY(qreal v) { m_mouseY = v; }
    bool running() const { return m_running; }
    bool hasRefract() const;
    void setRunning(bool r);

    // Diğer kodun da kullanabilmesi için: .tex -> QImage (R8/RG88 WE semantiğiyle) + sprite kareleri
    static bool loadParticleTexture(const QString &texPath, WeParticle::MaterialDef &out);

signals:
    void configChanged();
    void runningChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    void rebuild();
    void step(double dt);
    void stepSystem(int index, double dt);
    void emitParticle(WeParticle::SystemRuntime &rt, int emitterIndex, const QVector3D *at);
    void applyInitializers(WeParticle::SystemRuntime &rt, WeParticle::Particle &p);
    void applyOperators(WeParticle::SystemRuntime &rt, WeParticle::Particle &p, double dt);
    QVector3D controlPoint(const WeParticle::SystemRuntime &rt, int id) const;
    QVector3D controlPointSim(const WeParticle::SystemRuntime &rt, int id) const;
    QVector3D mouseLocal(const WeParticle::SystemRuntime &rt) const;
    QMatrix4x4 systemMatrix(int index) const;     // sistem yerel -> dünya (canvas, y yukarı)
    void onFrame(double dt);
    double rnd() { return m_rng.generateDouble(); }
    double audioFactor(const WeParticle::AudioResponse &a) const;   // WE ses tepkisi çarpanı
    void updateAudioUse();

    bool m_audioAcquired = false;
    float m_audio16[3][16] = {};     // karede bir: sol, sağ, ortalama (WeAudio 16 bant)

    QVariantMap m_config;
    QStringList m_roots;
    QJsonObject m_userProps;     // project.json general.properties (materyal usershadervalues için)
    QMatrix4x4 m_objectMatrix;
    QMatrix4x4 m_objectMatrixBase;   // animasyonsuz hali
    QVariantMap m_originAnim;        // keyframe'li origin (we_keyframes.h)
    std::shared_ptr<WeKeyframes::Animation> m_originAnimParsed;
    double m_animTime = 0;
    double m_canvasW = 1920, m_canvasH = 1080;
    WeParticle::InstanceOverride m_override;
    std::vector<WeParticle::SystemRuntime> m_runtimes;
    QElapsedTimer m_clock;
    qint64 m_lastMs = -1;
    qreal m_mouseX = -1, m_mouseY = -1;
    bool m_running = true;
    bool m_texturesDirty = true;
    QRandomGenerator m_rng;
    QMetaObject::Connection m_frameConn;
    QQuickItem *m_bgTexture = nullptr;
    // WE_PARTICLE_PROF: simülasyon/geometri süre ölçümü
    qint64 m_profSimNs = 0, m_profPaintNs = 0;
    int m_profSimN = 0, m_profPaintN = 0;
    QSGNode *updatePaintNodeImpl(QSGNode *old);
    bool m_scene3D = false;
    QMatrix4x4 m_viewProj;
    QVector3D m_camRight{1, 0, 0}, m_camUp{0, 1, 0};
};
