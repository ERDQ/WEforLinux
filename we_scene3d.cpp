// we_scene3d.cpp — bkz. we_scene3d.h
#include "we_scene3d.h"
#include "we_performance.h"
#include "we_model.h"
#include "we_frameclock.h"
#include "we_audio.h"
#include <QStandardPaths>
#include <QProcess>
#include <QCryptographicHash>
#include "helpers.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QHash>
#include <rhi/qrhi.h>
#include <rhi/qshader.h>
#include <rhi/qshaderdescription.h>
#include <cmath>
#include <iostream>

namespace WeScene3DData {

struct Shader {
    struct Member { int offset = 0; int size = 0; int arrayStride = 0; int arrayDim = 0; QShaderDescription::VariableType type = QShaderDescription::Unknown; };
    QShader vs, fs;
    QHash<QString, Member> members;
    int blockSize = 0;
    QStringList samplers;                    // binding = index + 1
    QHash<QString, QVector<float>> constants;   // shader varsayılanları (uniform adı -> değer)
    QHash<QString, QString> keyToUniform;       // materyal anahtarı -> uniform adı
    bool usesTexCoordVec4 = false;
};

struct Mesh {
    QString name;
    std::shared_ptr<WeModelData::Model> model;
    int submesh = 0;
    QMatrix4x4 world;
    std::shared_ptr<Shader> shader;
    std::vector<QImage> textures;            // g_TextureN (boş = varsayılan)
    std::vector<QString> textureNames;       // materyaldeki adlar ("_rt_Reflection" vb.)
    std::vector<int> textureFlags;
    QHash<QString, QVector<float>> values;      // materyal/kullanıcı değerleri (uniform adıyla)
    enum Blend { Opaque, Translucent, Additive } blend = Opaque;
    bool depthTest = true, depthWrite = true, cull = false, alphaWrite = false;
};

struct CamKey { double t = 0; QVector3D eye, center, up; };
struct CamPath { double duration = 0; std::vector<CamKey> keys; };

struct Scene {
    std::vector<Mesh> meshes;
    QVector3D eye{0, 0, 1}, center{0, 0, 0}, up{0, 1, 0};
    std::vector<CamPath> paths;
    double fov = 50, nearZ = 0.01, farZ = 10000;
    QVector3D lightPos[4];
    QVector4D lightColorRadius[4];
    QVector3D ambient{0.2f, 0.2f, 0.2f}, skylight{0.3f, 0.3f, 0.3f};
    QColor clear = Qt::black;
};

} // namespace WeScene3DData

using namespace WeScene3DData;

namespace {

QString assetsDir() {
    static QString cached;
    static bool done = false;
    if (done) return cached;
    done = true;
    QStringList c;
    const QString env = qEnvironmentVariable("WE_ASSETS_DIR");
    if (!env.isEmpty()) c << env;
    const QString h = QDir::homePath();
    c << h + "/.local/share/Steam/steamapps/common/wallpaper_engine/assets"
      << h + "/.steam/steam/steamapps/common/wallpaper_engine/assets"
      << h + "/.steam/SteamApps/common/wallpaper_engine/assets"
      << h + "/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/wallpaper_engine/assets";
    for (const QString &p : c) if (QDir(p).exists()) { cached = p; break; }
    return cached;
}

QString findIn(const QStringList &roots, const QString &rel) {
    if (rel.isEmpty()) return QString();
    for (const QString &r : roots) if (QFile::exists(r + "/" + rel)) return r + "/" + rel;
    return QString();
}

// WE json'ları bazen "//" yorum satırı içeriyor
QJsonObject readJson(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QString t = QString::fromUtf8(f.readAll());
    static const QRegularExpression comment(R"(^\s*//[^\n]*$)", QRegularExpression::MultilineOption);
    t.remove(comment);
    return QJsonDocument::fromJson(t.toUtf8()).object();
}

QJsonValue unwrapValue(const QJsonValue &v) {
    if (v.isObject() && v.toObject().contains("value")) return v.toObject().value("value");
    return v;
}

QVector<float> floatsOf(const QJsonValue &vIn) {
    const QJsonValue v = unwrapValue(vIn);
    QVector<float> r;
    if (v.isString()) for (const QString &t : v.toString().split(' ', Qt::SkipEmptyParts)) r << t.toFloat();
    else if (v.isDouble()) r << float(v.toDouble());
    else if (v.isBool()) r << (v.toBool() ? 1.f : 0.f);
    return r;
}

QVector3D vec3Of(const QJsonValue &v, const QVector3D &def) {
    const QVector<float> f = floatsOf(v);
    if (f.size() >= 3) return QVector3D(f[0], f[1], f[2]);
    if (f.size() == 1) return QVector3D(f[0], f[0], f[0]);
    return def;
}

QVector<float> parseVariantFloats(const QVariant &v) {
    QVector<float> r;
    if (v.typeId() == QMetaType::QString) for (const QString &t : v.toString().split(' ', Qt::SkipEmptyParts)) r << t.toFloat();
    else if (v.canConvert<double>()) r << float(v.toDouble());
    return r;
}

QString sceneJsonPath(const QString &dir) {
    if (QFile::exists(dir + "/scene.json")) return dir + "/scene.json";
    const QJsonObject pj = readJson(dir + "/project.json");
    const QString f = pj.value("file").toString();
    if (f.endsWith(".json", Qt::CaseInsensitive) && QFile::exists(dir + "/" + f)) return dir + "/" + f;
    return QString();
}

// WE shader'ını mesh girdileriyle çevirip derler (sonuç önbellekli)
std::shared_ptr<Shader> buildShader(const QStringList &roots, const QString &shaderName,
                                    const QMap<QString, int> &combos, QString *err) {
    static QHash<QString, std::shared_ptr<Shader>> cache;
    QString key = shaderName;
    for (auto it = combos.constBegin(); it != combos.constEnd(); ++it) key += QString("|%1=%2").arg(it.key()).arg(it.value());
    key += "|" + roots.join(";");
    if (auto it = cache.constFind(key); it != cache.constEnd()) {
        if (!it.value()) *err = "önceki derleme başarısız";
        return it.value();
    }
    cache.insert(key, nullptr);

    const QString vPath = findIn(roots, "shaders/" + shaderName + ".vert");
    const QString fPath = findIn(roots, "shaders/" + shaderName + ".frag");
    if (vPath.isEmpty() || fPath.isEmpty()) { *err = "shader dosyası yok: " + shaderName; return nullptr; }
    QFile vf(vPath), ff(fPath);
    if (!vf.open(QIODevice::ReadOnly) || !ff.open(QIODevice::ReadOnly)) { *err = "shader okunamadı"; return nullptr; }
    QString vert = QString::fromUtf8(vf.readAll()), frag = QString::fromUtf8(ff.readAll());
    static const QRegularExpression precRe(R"(\b(lowp|mediump|highp)\s+)");
    vert.remove(precRe);
    frag.remove(precRe);

    // Vertex girdileri sabit konumlara: 0 konum, 1 normal, 2 tangent4, 3 uv (vec4: uv + ikinci uv)
    static const QHash<QString, QPair<int, QString>> known = {
        {"a_Position", {0, "vec3"}}, {"a_Normal", {1, "vec3"}}, {"a_Tangent4", {2, "vec4"}},
        {"a_TexCoord", {3, "vec2"}}, {"a_TexCoordVec4", {3, "vec4"}},
    };
    static const QRegularExpression attrRe(R"(attribute\s+(?:float|vec2|vec3|vec4)\s+(\w+)\s*;)");
    QStringList attrs;
    for (auto it = attrRe.globalMatch(vert); it.hasNext();) {
        const QString n = it.next().captured(1);
        if (!attrs.contains(n)) attrs << n;
    }
    vert.remove(attrRe);
    for (const QString &n : attrs) vert.replace(QRegularExpression("\\b" + n + "\\b"), "we_in_" + n);

    QStringList includeDirs;
    for (const QString &r : roots) includeDirs << r + "/shaders";
    auto tr = ShaderTranspiler::transpile(vert, frag, combos, includeDirs);
    if (!tr.success) { *err = "çeviri: " + tr.error; return nullptr; }

    QString v = tr.vertGlsl, f = tr.fragGlsl;
    static const QRegularExpression qtInputsRe(R"(layout\(location = [01]\) in (vec4 qt_Vertex|vec2 qt_MultiTexCoord0);\n)");
    static const QRegularExpression wePosRe(R"(#define WE_POS [^\n]*\n)");
    static const QRegularExpression weMvpRe(R"(#define WE_MVP [^\n]*\n)");
    static const QRegularExpression weClipRe(R"(#define WE_CLIPPOS [^\n]*\n)");
    v.remove(qtInputsRe);
    v.remove(wePosRe);
    v.remove(weClipRe);
    QString inputs = "#define WE_MVP (qt_Matrix)\n";
    auto sh = std::make_shared<Shader>();
    for (const QString &n : attrs) {
        // kelime sınırıyla: "we_in_a_TexCoord" adı "we_in_a_TexCoordVec4" içinde de geçiyor
        if (!v.contains(QRegularExpression("\\bwe_in_" + n + "\\b"))) continue;
        if (!known.contains(n)) { *err = "bilinmeyen vertex girdisi: " + n; return nullptr; }
        if (n == "a_TexCoordVec4") sh->usesTexCoordVec4 = true;
        inputs += QString("layout(location = %1) in %2 we_in_%3;\n").arg(known[n].first).arg(known[n].second, n);
    }
    if (weMvpRe.match(v).hasMatch()) v.replace(weMvpRe, inputs);
    else { *err = "WE_MVP tanımı bulunamadı"; return nullptr; }

    QString qe;
    const QString vq = ShaderTranspiler::compileWithQsb(v, "mvert", &qe);
    if (vq.isEmpty()) { *err = "VERT " + qe.left(800); return nullptr; }
    const QString fq = ShaderTranspiler::compileWithQsb(f, "mfrag", &qe);
    if (fq.isEmpty()) { *err = "FRAG " + qe.left(800); return nullptr; }
    auto loadQsb = [](const QString &path) { QFile q(path); q.open(QIODevice::ReadOnly); return QShader::fromSerialized(q.readAll()); };
    sh->vs = loadQsb(vq);
    sh->fs = loadQsb(fq);
    if (!sh->vs.isValid() || !sh->fs.isValid()) { *err = "qsb yüklenemedi"; return nullptr; }
    for (const QShader *s : {&sh->vs, &sh->fs}) {
        for (const QShaderDescription::UniformBlock &b : s->description().uniformBlocks()) {
            if (b.binding != 0) continue;
            sh->blockSize = qMax(sh->blockSize, b.size);
            for (const QShaderDescription::BlockVariable &m : b.members) {
                Shader::Member mm;
                mm.offset = m.offset; mm.size = m.size; mm.type = m.type;
                mm.arrayStride = m.arrayStride;
                mm.arrayDim = m.arrayDims.isEmpty() ? 0 : m.arrayDims.first();
                // Yansıma bazı dizilerde adımı 0 veriyor: std140'ta float/vec dizileri 16, mat4 64 bayt
                if (mm.arrayDim > 0 && mm.arrayStride <= 0)
                    mm.arrayStride = (m.type == QShaderDescription::Mat4) ? 64 : (m.type == QShaderDescription::Mat3 ? 48 : 16);
                sh->members.insert(QString::fromUtf8(m.name), mm);
            }
        }
    }
    sh->samplers = tr.samplerNames;
    for (auto it = tr.uniformDefaultByName.constBegin(); it != tr.uniformDefaultByName.constEnd(); ++it)
        sh->constants.insert(it.key(), parseVariantFloats(it.value()));
    for (auto it = tr.uniformNameByMaterialKey.constBegin(); it != tr.uniformNameByMaterialKey.constEnd(); ++it)
        sh->keyToUniform.insert(it.key(), it.value());
    cache[key] = sh;
    return sh;
}

QMatrix4x4 objectMatrix(const QJsonObject &o) {
    const QVector3D t = vec3Of(o.value("origin"), QVector3D());
    const QVector3D a = vec3Of(o.value("angles"), QVector3D());
    const QVector3D s = vec3Of(o.value("scale"), QVector3D(1, 1, 1));
    QMatrix4x4 m;
    m.translate(t);
    // WE açıları radyan; Z * Y * X sırası
    m.rotate(qRadiansToDegrees(a.z()), 0, 0, 1);
    m.rotate(qRadiansToDegrees(a.y()), 0, 1, 0);
    m.rotate(qRadiansToDegrees(a.x()), 1, 0, 0);
    m.scale(s);
    return m;
}

std::shared_ptr<Scene> loadScene(const QString &dir) {
    const QString sp = sceneJsonPath(dir);
    if (sp.isEmpty()) return nullptr;
    const QJsonObject sj = readJson(sp);
    auto scene = std::make_shared<Scene>();
    QStringList roots{dir};
    if (!assetsDir().isEmpty()) roots << assetsDir();

    const QJsonObject gen = sj.value("general").toObject();
    {
        const QVector3D cc = vec3Of(gen.value("clearcolor"), QVector3D(0, 0, 0));
        scene->clear = QColor::fromRgbF(cc.x(), cc.y(), cc.z(), 1);
        scene->ambient = vec3Of(gen.value("ambientcolor"), QVector3D(0.2f, 0.2f, 0.2f));
        scene->skylight = vec3Of(gen.value("skylightcolor"), QVector3D(0.3f, 0.3f, 0.3f));
        const QVector<float> fov = floatsOf(gen.value("fov"));
        if (!fov.isEmpty() && fov[0] > 1) scene->fov = fov[0];
        const QVector<float> nz = floatsOf(gen.value("nearz")), fz = floatsOf(gen.value("farz"));
        if (!nz.isEmpty() && nz[0] > 0) scene->nearZ = nz[0];
        if (!fz.isEmpty() && fz[0] > scene->nearZ) scene->farZ = fz[0];
    }
    const QJsonObject cam = sj.value("camera").toObject();
    scene->eye = vec3Of(cam.value("eye"), QVector3D(0, 0, 1));
    scene->center = vec3Of(cam.value("center"), QVector3D(0, 0, 0));
    scene->up = vec3Of(cam.value("up"), QVector3D(0, 1, 0));
    for (const QJsonValue &pv : cam.value("paths").toArray()) {
        const QJsonObject pj = readJson(findIn(roots, pv.toString()));
        for (const QJsonValue &p : pj.value("paths").toArray()) {
            CamPath path;
            path.duration = p.toObject().value("duration").toDouble(0);
            for (const QJsonValue &k : p.toObject().value("transforms").toArray()) {
                const QJsonObject ko = k.toObject();
                path.keys.push_back({ko.value("timestamp").toDouble(), vec3Of(ko.value("eye"), scene->eye),
                                     vec3Of(ko.value("center"), scene->center), vec3Of(ko.value("up"), scene->up)});
            }
            if (path.duration > 0 && !path.keys.empty()) scene->paths.push_back(path);
        }
    }

    const QJsonObject userProps = readJson(dir + "/project.json").value("general").toObject().value("properties").toObject();
    int lightCount = 0;
    for (int i = 0; i < 4; ++i) { scene->lightPos[i] = QVector3D(0, 0, 0); scene->lightColorRadius[i] = QVector4D(0, 0, 0, 1); }

    for (const QJsonValue &ov : sj.value("objects").toArray()) {
        const QJsonObject o = ov.toObject();
        const QJsonValue vis = unwrapValue(o.value("visible"));
        if (vis.isBool() && !vis.toBool()) continue;
        if (o.value("light").isString() && lightCount < 4) {
            const QVector3D col = vec3Of(o.value("color"), QVector3D(1, 1, 1));
            const QVector<float> in = floatsOf(o.value("intensity")), rad = floatsOf(o.value("radius"));
            const float intensity = in.isEmpty() ? 1.f : in[0];
            scene->lightPos[lightCount] = vec3Of(o.value("origin"), QVector3D());
            scene->lightColorRadius[lightCount] = QVector4D(col * intensity, rad.isEmpty() ? 10.f : rad[0]);
            ++lightCount;
            continue;
        }
        const QString modelRel = o.value("model").toString();
        if (modelRel.isEmpty()) continue;
        const QString mdlPath = findIn(roots, modelRel);
        if (mdlPath.isEmpty()) { std::cerr << "[3D] model bulunamadı: " << modelRel.toStdString() << std::endl; continue; }
        const auto model = WeModelData::load(mdlPath);
        if (!model->error.isEmpty() && model->submeshes.empty()) continue;
        const QMatrix4x4 world = objectMatrix(o);
        for (int si = 0; si < int(model->submeshes.size()); ++si) {
            const WeModelData::Submesh &sm = model->submeshes[size_t(si)];
            // Skin: modelin json'undaki "skins" listesinin indeksi (sahne objesinde "skin");
            // .mdl her alt ağ için skin başına bir materyal yolu taşıyor.
            const int skin = int(floatsOf(o.value("skin")).value(0, 0));
            const QString matPath = (skin > 0 && skin < sm.materials.size()) ? sm.materials[skin] : sm.material;
            const QJsonObject mat = readJson(findIn(roots, matPath));
            const QJsonObject pass = mat.value("passes").toArray().first().toObject();
            const QString shaderName = pass.value("shader").toString();
            if (shaderName.isEmpty()) continue;
            Mesh mesh;
            mesh.name = o.value("name").toString() + "/" + QFileInfo(matPath).baseName();
            // Hata ayıklama: WE_3D_ONLY=ad parçası -> sadece eşleşen alt ağlar
            if (qEnvironmentVariableIsSet("WE_3D_ONLY") && !mesh.name.contains(qEnvironmentVariable("WE_3D_ONLY"), Qt::CaseInsensitive)) continue;
            mesh.model = model;
            mesh.submesh = si;
            mesh.world = world;
            const QString blending = pass.value("blending").toString("normal");
            mesh.blend = blending == "additive" ? Mesh::Additive : blending == "translucent" ? Mesh::Translucent : Mesh::Opaque;
            mesh.cull = pass.value("cullmode").toString("normal") != "nocull";
            mesh.depthTest = pass.value("depthtest").toString("enabled") != "disabled";
            // WE: translucent ve additive'de derinlik yazma HER ZAMAN kapalı;
            // normal/alphatocoverage pass'ın depthwrite ayarını kullanır (varsayılan enabled).
            mesh.depthWrite = mesh.blend == Mesh::Opaque && pass.value("depthwrite").toString("enabled") != "disabled";
            // WE yazma maskesi varsayılan yalnız RGB; alfa yalnızca alphawriting "enabled" iken yazılır.
            mesh.alphaWrite = pass.value("alphawriting").toString() == "enabled";

            // Dokular (g_TextureN = textures[N]); biçim combo'ları (TEXnFORMAT) doku biçiminden
            QMap<QString, int> combos;
            const QJsonArray texs = pass.value("textures").toArray();
            for (int ti = 0; ti < texs.size(); ++ti) {
                const QString tn = texs.at(ti).toString();
                QImage img;
                int flags = 0;
                if (!tn.isEmpty() && !tn.startsWith("_rt_")) {
                    const QString tp = findIn(roots, "materials/" + tn + ".tex");
                    if (!tp.isEmpty()) {
                        const TexDecoder::Result r = TexDecoder::decode(tp);
                        if (r.success && !r.isVideo) {
                            img = r.image.convertToFormat(QImage::Format_RGBA8888);
                            flags = r.flags;
                            combos[QString("TEX%1FORMAT").arg(ti)] = r.format;
                        }
                    } else {
                        std::cerr << "[3D] doku bulunamadı: " << tn.toStdString() << std::endl;
                    }
                }
                if (qEnvironmentVariableIsSet("WE_3D_DUMP") && !img.isNull())
                    img.save(qEnvironmentVariable("WE_3D_DUMP") + "/" + QFileInfo(tn).baseName() + ".png");
                mesh.textures.push_back(img);
                mesh.textureNames.push_back(tn);
                mesh.textureFlags.push_back(flags);
            }
            const QJsonObject mc = pass.value("combos").toObject();
            // Materyaldeki combo adları küçük harfli olabiliyor ("lightmap"); shader'lar büyük harfli makro
            // bekliyor. Küçük harfli hali tanımlanmaz: "vec3 lightmap = ..." gibi değişkenleri bozuyordu.
            for (auto it = mc.begin(); it != mc.end(); ++it) combos[it.key().toUpper()] = it.value().toInt();
            if (qEnvironmentVariableIsSet("WE_3D_NONORMAL")) combos.remove("NORMALMAP");

            if (qEnvironmentVariableIsSet("WE_3D_DUMP")) {
                std::cerr << "[3D-DUMP] " << mesh.name.toStdString() << " bayrak " << sm.flags << " v0 uv("
                          << sm.vertices[0].uv.x() << "," << sm.vertices[0].uv.y() << ") pos(" << sm.vertices[0].pos.x()
                          << "," << sm.vertices[0].pos.y() << "," << sm.vertices[0].pos.z() << ")";
                for (auto it = combos.constBegin(); it != combos.constEnd(); ++it) std::cerr << " " << it.key().toStdString() << "=" << it.value();
                std::cerr << std::endl;
            }
            QString err;
            mesh.shader = buildShader(roots, shaderName, combos, &err);
            if (!mesh.shader) {
                std::cerr << "[3D] shader '" << shaderName.toStdString() << "' (" << mesh.name.toStdString()
                          << "): " << err.toStdString() << std::endl;
                continue;
            }
            // Materyal değerleri: constantshadervalues < usershadervalues (proje özelliği)
            auto uniformFor = [&](const QString &k) {
                return mesh.shader->keyToUniform.value(k, k.startsWith("g_") ? k : QString());
            };
            const QJsonObject csv = pass.value("constantshadervalues").toObject();
            for (auto it = csv.begin(); it != csv.end(); ++it) {
                const QString un = uniformFor(it.key());
                if (!un.isEmpty()) mesh.values.insert(un, floatsOf(it.value()));
            }
            // usershadervalues: { "<kullanıcı özelliği>": "<materyal anahtarı>" }
            const QJsonObject usv = pass.value("usershadervalues").toObject();
            for (auto it = usv.begin(); it != usv.end(); ++it) {
                const QString un = uniformFor(it.value().toString());
                const QJsonValue prop = userProps.value(it.key());
                if (!un.isEmpty() && prop.isObject()) mesh.values.insert(un, floatsOf(prop.toObject().value("value")));
            }
            scene->meshes.push_back(std::move(mesh));
        }
    }
    std::cerr << "[3D] " << scene->meshes.size() << " alt ağ, " << lightCount << " ışık, " << scene->paths.size()
              << " kamera yolu: " << dir.toStdString() << std::endl;
    return scene;
}

} // namespace

// Kamera yollarını zamana göre değerlendirir (yollar art arda oynatılır, her yol içinde doğrusal)
static void evalCamera(const Scene &sc, double t, QVector3D &eye, QVector3D &center, QVector3D &up) {
    eye = sc.eye; center = sc.center; up = sc.up;
    if (sc.paths.empty()) return;
    double total = 0;
    for (const CamPath &p : sc.paths) total += p.duration;
    if (total <= 0) return;
    double tt = std::fmod(t, total);
    for (const CamPath &p : sc.paths) {
        if (tt > p.duration) { tt -= p.duration; continue; }
        const auto &k = p.keys;
        if (k.size() == 1 || tt <= k.front().t) { eye = k.front().eye; center = k.front().center; up = k.front().up; return; }
        for (size_t i = 1; i < k.size(); ++i) {
            if (tt <= k[i].t || i + 1 == k.size()) {
                const double span = qMax(1e-6, k[i].t - k[i - 1].t);
                const float f = float(qBound(0.0, (tt - k[i - 1].t) / span, 1.0));
                eye = k[i - 1].eye + (k[i].eye - k[i - 1].eye) * f;
                center = k[i - 1].center + (k[i].center - k[i - 1].center) * f;
                up = (k[i - 1].up + (k[i].up - k[i - 1].up) * f).normalized();
                return;
            }
        }
        return;
    }
}

// ================================================================== öğe

WeScene3D::WeScene3D(QQuickItem *parent) : QQuickRhiItem(parent) {
    setSampleCount(4);
    setAlphaBlending(false);
    m_frameConn = connect(WeFrameClock::instance(), &WeFrameClock::tick, this, [this](double dt) {
        if (!m_ready || !isVisible() || weItemPaused(this)) return;
        m_time += dt;
        updateCamera();
        update();
    });
}

void WeScene3D::updateCamera() {
    if (!m_scene || width() <= 0 || height() <= 0) return;
    QVector3D eye, center, up;
    evalCamera(*m_scene, m_time, eye, center, up);
    QMatrix4x4 view;
    view.lookAt(eye, center, up);
    QMatrix4x4 proj;
    proj.perspective(float(m_scene->fov), float(width() / height()), float(m_scene->nearZ), float(m_scene->farZ));
    m_viewProj = proj * view;
    const QVector3D fwd = (center - eye).normalized();
    m_camRight = QVector3D::crossProduct(fwd, up).normalized();
    m_camUp = QVector3D::crossProduct(m_camRight, fwd).normalized();
    emit cameraChanged();
}

WeScene3D::~WeScene3D() = default;

bool WeScene3D::sceneHasModels(const QString &dir) {
    const QString sp = sceneJsonPath(dir);
    if (sp.isEmpty()) return false;
    for (const QJsonValue &ov : readJson(sp).value("objects").toArray()) {
        const QJsonObject o = ov.toObject();
        if (o.value("model").isString() && !o.value("model").toString().isEmpty()) return true;
    }
    return false;
}

void WeScene3D::setSceneDir(const QString &d) {
    QString dir = d;
    if (dir.startsWith("file:")) dir = QUrl(dir).toLocalFile();
    if (dir == m_sceneDir) return;
    m_sceneDir = dir;
    m_scene = dir.isEmpty() ? nullptr : loadScene(dir);
    // Hata ayıklama: WE_3D_TIME=saniye ile kamera/animasyon zamanı ileri sarılır
    m_time = qEnvironmentVariableIsSet("WE_3D_TIME") ? qEnvironmentVariable("WE_3D_TIME").toDouble() : 0;
    const bool r = m_scene && !m_scene->meshes.empty();
    if (r != m_ready) { m_ready = r; emit readyChanged(); }
    updateCamera();
    emit sceneDirChanged();
    update();
}

// ================================================================== çizici

namespace {

struct GpuMesh {
    const Mesh *mesh = nullptr;
    QRhiBuffer *vbuf = nullptr, *ibuf = nullptr, *ubuf = nullptr;
    std::vector<QRhiTexture *> textures;
    std::vector<QRhiSampler *> samplers;
    QRhiShaderResourceBindings *srb = nullptr;
    QRhiGraphicsPipeline *pipeline = nullptr;
    int indexCount = 0;
    // _rt_Reflection: bu ağ yansıma dokusunu örnekliyor mu; örneklemiyorsa yansıma geçişinde çizilir
    bool usesReflection = false;
    QRhiBuffer *reflUbuf = nullptr;
    QRhiShaderResourceBindings *reflSrb = nullptr;
    QRhiGraphicsPipeline *reflPipeline = nullptr;
    QVector<QRhiShaderResourceBinding> binds;   // ubuf hariç (indeks 0 yeniden kurulurken değişir)
};

class Renderer : public QQuickRhiItemRenderer {
public:
    ~Renderer() override { releaseAll(); }

    void initialize(QRhiCommandBuffer *) override {
        if (m_rp && renderTarget()->renderPassDescriptor() != m_rp) {
            // render hedefi değişti (yeniden boyutlandırma): sadece pipeline'lar yeniden kurulur
            for (GpuMesh &g : m_gpu) { delete g.pipeline; g.pipeline = nullptr; }
        }
        m_rp = renderTarget()->renderPassDescriptor();
        if (!m_audioTex) {
            m_audioTex = rhi()->newTexture(QRhiTexture::RGBA8, QSize(64, 6));
            m_audioTex->create();
            m_whiteTex = rhi()->newTexture(QRhiTexture::RGBA8, QSize(4, 4));
            m_whiteTex->create();
            m_blackTex = rhi()->newTexture(QRhiTexture::RGBA8, QSize(4, 4));
            m_blackTex->create();
            m_nearest = rhi()->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                          QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
            m_nearest->create();
            m_defaultsPending = true;
        }
    }

    void synchronize(QQuickRhiItem *item) override {
        auto *it = static_cast<WeScene3D *>(item);
        if (it->scene() != m_scene) {
            releaseMeshes();
            m_scene = it->scene();
            if (m_scene) {
                m_gpu.resize(m_scene->meshes.size());
                for (size_t i = 0; i < m_scene->meshes.size(); ++i) m_gpu[i].mesh = &m_scene->meshes[i];
            }
        }
        m_time = it->time();
        m_usesAudio = false;
    }

    void render(QRhiCommandBuffer *cb) override {
        QRhiResourceUpdateBatch *u = rhi()->nextResourceUpdateBatch();
        if (m_defaultsPending) {
            QImage w(4, 4, QImage::Format_RGBA8888); w.fill(Qt::white);
            QImage b(4, 4, QImage::Format_RGBA8888); b.fill(Qt::transparent);
            u->uploadTexture(m_whiteTex, w);
            u->uploadTexture(m_blackTex, b);
            m_defaultsPending = false;
        }
        const QSize px = renderTarget()->pixelSize();
        const QColor clear = m_scene ? m_scene->clear : QColor(Qt::black);
        if (!m_scene || px.isEmpty()) {
            cb->beginPass(renderTarget(), clear, {1.0f, 0}, u);
            cb->endPass();
            return;
        }

        // --- Kamera (yollar varsa zamana göre)
        QVector3D eye = m_scene->eye, center = m_scene->center, up = m_scene->up;
        cameraAt(m_time, eye, center, up);
        if (qEnvironmentVariableIsSet("WE_3D_DEBUG")) {
            static int n = 0;
            if (n++ % 60 == 0)
                std::cerr << "[3D] t=" << m_time << " eye(" << eye.x() << "," << eye.y() << "," << eye.z() << ") center("
                          << center.x() << "," << center.y() << "," << center.z() << ") yol=" << m_scene->paths.size() << std::endl;
        }
        QMatrix4x4 view;
        view.lookAt(eye, center, up);
        QMatrix4x4 persp;
        persp.perspective(float(m_scene->fov), float(px.width()) / float(px.height()), float(m_scene->nearZ), float(m_scene->farZ));
        const QMatrix4x4 proj = rhi()->clipSpaceCorrMatrix() * persp;
        const QMatrix4x4 vp = proj * view;
        const QVector3D fwd = (center - eye).normalized();
        const QVector3D right = QVector3D::crossProduct(fwd, up).normalized();
        const QVector3D camUp = QVector3D::crossProduct(right, fwd).normalized();

        // Ses dokusu (g_AudioSpectrum* dizileri çeviricide we_AudioTex'ten okunuyor)
        {
            QImage img(64, 6, QImage::Format_RGBA8888);
            img.fill(Qt::black);
            if (m_audioActive) {
                const int sizes[3] = {16, 32, 64};
                for (int r = 0; r < 6; ++r) {
                    const QVector<float> sp = WeAudio::instance()->spectrum(sizes[r / 2], r % 2);
                    uchar *line = img.scanLine(r);
                    for (int i = 0; i < sp.size() && i < 64; ++i) line[i * 4] = uchar(qBound(0.f, sp[i], 1.f) * 255.f);
                }
            }
            u->uploadTexture(m_audioTex, img);
        }

        // Yansıma hedefi (_rt_Reflection isteyen materyal varsa): ekranın yarı çözünürlüğü
        bool needRefl = false;
        for (const Mesh &m : m_scene->meshes)
            for (const QString &n : m.textureNames) if (n == "_rt_Reflection") needRefl = true;
        if (needRefl) ensureReflectionTarget(QSize(qMax(1, px.width() / 2), qMax(1, px.height() / 2)));

        // Zemin düzlemi (y = 0) etrafında aynalanmış görüş
        QMatrix4x4 mirror;
        mirror.scale(1, -1, 1);
        // Yansıma: düzlemin altında kalan (aynalanınca üste çıkan, ör. kubbe tabanı) geometri eğik yakın
        // düzlemle kırpılır (Lengyel). Düzlem orijinal dünya koordinatında: y >= 0 olan geometri kalır
        // (görüş matrisi view * mirror orijinal dünyayı görüş uzayına taşır).
        QMatrix4x4 vpRefl;
        {
            const QMatrix4x4 viewM = view * mirror;
            const QVector4D planeWorld(0, 1, 0, -0.001f);                // y - 0.001 >= 0
            const QVector4D pv = viewM.inverted().transposed() * planeWorld;   // görüş uzayına
            QMatrix4x4 obl = persp;
            const QVector4D q = obl.inverted() * QVector4D(pv.x() > 0 ? 1.f : (pv.x() < 0 ? -1.f : 0.f),
                                                           pv.y() > 0 ? 1.f : (pv.y() < 0 ? -1.f : 0.f), 1.f, 1.f);
            const float dq = QVector4D::dotProduct(pv, q);
            if (std::abs(dq) > 1e-8f) {
                const QVector4D c = pv * (2.0f / dq);
                obl.setRow(2, c - obl.row(3));
            }
            vpRefl = rhi()->clipSpaceCorrMatrix() * obl * viewM;
        }
        const QVector3D eyeRefl(eye.x(), -eye.y(), eye.z());

        m_dist.clear();
        for (GpuMesh &g : m_gpu) {
            const Mesh &m = *g.mesh;
            if (m.model && m.submesh < int(m.model->submeshes.size())) {
                const auto &sm = m.model->submeshes[size_t(m.submesh)];
                m_dist.insert(&g, (m.world.map((sm.boundsMin + sm.boundsMax) * 0.5f) - eye).length());
            }
            if (!ensureMesh(g, u)) continue;
            if (qEnvironmentVariableIsSet("WE_3D_SHOWREFL")) writeUniforms(g.ubuf, g, u, vpRefl, eyeRefl, right, -camUp, fwd, px);
            else writeUniforms(g.ubuf, g, u, vp, eye, right, camUp, fwd, px);
            if (needRefl && !g.usesReflection && ensureReflectionMesh(g))
                writeUniforms(g.reflUbuf, g, u, vpRefl, eyeRefl, right, -camUp, fwd, m_reflSize);
        }

        if (needRefl && m_reflRt) {
            cb->beginPass(m_reflRt, clear, {1.0f, 0}, u);
            u = nullptr;
            cb->setViewport({0, 0, float(m_reflSize.width()), float(m_reflSize.height())});
            drawAll(cb, true);
            cb->endPass();
        }

        cb->beginPass(renderTarget(), clear, {1.0f, 0}, u);
        cb->setViewport({0, 0, float(px.width()), float(px.height())});
        drawAll(cb, false);
        cb->endPass();
        if (m_usesAudio && !m_audioActive) { WeAudio::instance()->acquire(); m_audioActive = true; }
    }

private:
    // Önce opak, sonra saydam/toplamalı (her grup sahne sırasıyla)
    void drawAll(QRhiCommandBuffer *cb, bool reflection) {
        // Saydam/toplamalı ağlar kameradan uzaklığa göre arkadan öne (WE de böyle sıralıyor; derinlik
        // yazan saydam bir dörtgen arkasındakileri yoksa örtüyordu: Neon Sunset'te güneş)
        std::vector<GpuMesh *> order;
        for (GpuMesh &g : m_gpu) order.push_back(&g);
        std::stable_sort(order.begin(), order.end(), [this](const GpuMesh *a, const GpuMesh *b) {
            const bool ao = a->mesh->blend == Mesh::Opaque, bo = b->mesh->blend == Mesh::Opaque;
            if (ao || bo) return false;
            return m_dist.value(a, 0) > m_dist.value(b, 0);
        });
        for (int pass = 0; pass < 2; ++pass) {
            for (GpuMesh *gp : order) {
                GpuMesh &g = *gp;
                QRhiGraphicsPipeline *ps = reflection ? g.reflPipeline : g.pipeline;
                QRhiShaderResourceBindings *srb = reflection ? g.reflSrb : g.srb;
                if (!ps || !srb || (reflection && g.usesReflection)) continue;
                const bool opaque = g.mesh->blend == Mesh::Opaque;
                if ((pass == 0) != opaque) continue;
                cb->setGraphicsPipeline(ps);
                cb->setShaderResources(srb);
                const QRhiCommandBuffer::VertexInput vin(g.vbuf, 0);
                cb->setVertexInput(0, 1, &vin, g.ibuf, 0, QRhiCommandBuffer::IndexUInt16);
                cb->drawIndexed(quint32(g.indexCount));
            }
        }
    }

    void ensureReflectionTarget(const QSize &size) {
        if (m_reflRt && m_reflSize == size) return;
        const bool recreate = m_reflTex != nullptr;
        if (!m_reflTex) {
            m_reflTex = rhi()->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget);
            m_reflDepth = rhi()->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1);
            m_reflSampler = rhi()->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                              QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
            m_reflSampler->create();
        }
        m_reflTex->setPixelSize(size);
        m_reflTex->create();
        m_reflDepth->setPixelSize(size);
        m_reflDepth->create();
        if (!m_reflRt) {
            QRhiTextureRenderTargetDescription desc{QRhiColorAttachment(m_reflTex)};
            desc.setDepthStencilBuffer(m_reflDepth);
            m_reflRt = rhi()->newTextureRenderTarget(desc);
            m_reflRp = m_reflRt->newCompatibleRenderPassDescriptor();
            m_reflRt->setRenderPassDescriptor(m_reflRp);
        }
        m_reflRt->create();
        m_reflSize = size;
        // Doku yeniden oluşturulduysa onu örnekleyen bağlamalar tazelenir
        if (recreate) for (GpuMesh &g : m_gpu) if (g.usesReflection && g.srb) g.srb->create();
    }

    bool ensureReflectionMesh(GpuMesh &g) {
        if (g.reflPipeline) return true;
        if (!g.pipeline || !m_reflRp) return false;
        const Mesh &m = *g.mesh;
        g.reflUbuf = rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, quint32(qMax(16, m.shader->blockSize)));
        g.reflUbuf->create();
        QVector<QRhiShaderResourceBinding> binds = g.binds;
        binds[0] = QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, g.reflUbuf);
        g.reflSrb = rhi()->newShaderResourceBindings();
        g.reflSrb->setBindings(binds.cbegin(), binds.cend());
        g.reflSrb->create();
        g.reflPipeline = makePipeline(m, g.reflSrb, m_reflRp, 1);
        return g.reflPipeline != nullptr;
    }

    QRhiGraphicsPipeline *makePipeline(const Mesh &m, QRhiShaderResourceBindings *srb, QRhiRenderPassDescriptor *rp, int samples) {
        auto *ps = rhi()->newGraphicsPipeline();
        QRhiGraphicsPipeline::TargetBlend tb;
        if (m.blend != Mesh::Opaque) {
            tb.enable = true;
            tb.srcColor = QRhiGraphicsPipeline::SrcAlpha;
            tb.dstColor = m.blend == Mesh::Additive ? QRhiGraphicsPipeline::One : QRhiGraphicsPipeline::OneMinusSrcAlpha;
            tb.srcAlpha = m.blend == Mesh::Additive ? QRhiGraphicsPipeline::Zero : QRhiGraphicsPipeline::One;
            tb.dstAlpha = m.blend == Mesh::Additive ? QRhiGraphicsPipeline::One : QRhiGraphicsPipeline::OneMinusSrcAlpha;
            // WE: translucent alfa = SRC_ALPHA/INV_SRC_ALPHA, additive alfa = SRC_ALPHA/ONE; ama alfa ancak
            // alphawriting enabled iken yazılır (varsayılan maske 0x7 = RGB).
            tb.srcAlpha = QRhiGraphicsPipeline::SrcAlpha;
            if (!m.alphaWrite) tb.colorWrite = QRhiGraphicsPipeline::R | QRhiGraphicsPipeline::G | QRhiGraphicsPipeline::B;
        } else if (m.alphaWrite) {
            // alphawriting enabled: opak ağ alfayı da yazar (WE maske 0xf)
        } else {
            // Opak ağ alfa yazmaz: shader'ın alfası (dokunun alfası) karışımsız yazılınca öğenin dokusu yarı
            // saydam kalıyor, öğe alfa karışımı kapalı kopyalandığı için pencere de saydamlaşıp arkadaki
            // duvar kağıdı görünüyordu (Arsenal ~0.51 alfa). Temizlemeden gelen 1 korunur.
            tb.colorWrite = QRhiGraphicsPipeline::R | QRhiGraphicsPipeline::G | QRhiGraphicsPipeline::B;
        }
        ps->setTargetBlends({tb});
        ps->setDepthTest(m.depthTest);
        ps->setDepthWrite(m.depthWrite);
        ps->setDepthOp(QRhiGraphicsPipeline::LessOrEqual);
        ps->setCullMode(QRhiGraphicsPipeline::None);
        ps->setSampleCount(samples);
        ps->setShaderStages({{QRhiShaderStage::Vertex, m.shader->vs}, {QRhiShaderStage::Fragment, m.shader->fs}});
        QRhiVertexInputLayout il;
        il.setBindings({{14 * sizeof(float)}});
        il.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                          {0, 1, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)},
                          {0, 2, QRhiVertexInputAttribute::Float4, 6 * sizeof(float)},
                          {0, 3, QRhiVertexInputAttribute::Float4, 10 * sizeof(float)}});
        ps->setVertexInputLayout(il);
        ps->setShaderResourceBindings(srb);
        ps->setRenderPassDescriptor(rp);
        if (!ps->create()) {
            std::cerr << "[3D] pipeline oluşturulamadı: " << m.name.toStdString() << std::endl;
            delete ps;
            return nullptr;
        }
        return ps;
    }

    void cameraAt(double t, QVector3D &eye, QVector3D &center, QVector3D &up) const {
        evalCamera(*m_scene, t, eye, center, up);
    }

    bool ensureMesh(GpuMesh &g, QRhiResourceUpdateBatch *u) {
        const Mesh &m = *g.mesh;
        if (!m.shader || !m.model || m.submesh >= int(m.model->submeshes.size())) return false;
        const WeModelData::Submesh &sm = m.model->submeshes[size_t(m.submesh)];
        if (!g.vbuf) {
            // konum3 normal3 tangent4 uv4 = 14 float
            QByteArray vb(qsizetype(sm.vertices.size() * 14 * sizeof(float)), Qt::Uninitialized);
            float *o = reinterpret_cast<float *>(vb.data());
            for (const WeModelData::Vertex &v : sm.vertices) {
                const float vals[14] = {v.pos.x(), v.pos.y(), v.pos.z(), v.normal.x(), v.normal.y(), v.normal.z(),
                                        v.tangent.x(), v.tangent.y(), v.tangent.z(), v.tangent.w(),
                                        v.uv.x(), v.uv.y(), v.uv2.x(), v.uv2.y()};
                memcpy(o, vals, sizeof(vals));
                o += 14;
            }
            g.vbuf = rhi()->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, quint32(vb.size()));
            g.vbuf->create();
            u->uploadStaticBuffer(g.vbuf, vb.constData());
            const quint32 ibBytes = quint32(sm.indices.size() * sizeof(quint16));
            g.ibuf = rhi()->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::IndexBuffer, qMax<quint32>(4, ibBytes));
            g.ibuf->create();
            u->uploadStaticBuffer(g.ibuf, 0, ibBytes, sm.indices.data());
            g.indexCount = int(sm.indices.size());
            g.ubuf = rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, quint32(qMax(16, m.shader->blockSize)));
            g.ubuf->create();

            // Dokular: shader'ın sampler listesi sırasıyla (binding = i + 1)
            QVector<QRhiShaderResourceBinding> binds;
            const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
            binds << QRhiShaderResourceBinding::uniformBuffer(0, stages, g.ubuf);
            for (int i = 0; i < m.shader->samplers.size(); ++i) {
                const QString &name = m.shader->samplers[i];
                QRhiTexture *tex = m_whiteTex;
                QRhiSampler *smp = nullptr;
                if (name == "we_AudioTex") {
                    tex = m_audioTex; smp = m_nearest; m_usesAudio = true;
                } else {
                    static const QRegularExpression slotRe(R"(^g_Texture(\d+)$)");
                    const auto mt = slotRe.match(name);
                    const int slot = mt.hasMatch() ? mt.captured(1).toInt() : -1;
                    if (slot >= 0 && slot < int(m.textures.size()) && !m.textures[size_t(slot)].isNull()) {
                        const QImage &img = m.textures[size_t(slot)];
                        tex = rhi()->newTexture(QRhiTexture::RGBA8, img.size(), 1,
                                                QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips);
                        tex->create();
                        u->uploadTexture(tex, img);
                        u->generateMips(tex);
                        g.textures.push_back(tex);
                        const int fl = m.textureFlags[size_t(slot)];
                        const auto wrap = (fl & 2) ? QRhiSampler::ClampToEdge : QRhiSampler::Repeat;
                        const auto filt = (fl & 1) ? QRhiSampler::Nearest : QRhiSampler::Linear;
                        smp = rhi()->newSampler(filt, filt, QRhiSampler::Linear, wrap, wrap);
                        smp->create();
                        g.samplers.push_back(smp);
                    } else if (slot >= 0 && slot < int(m.textureNames.size()) && m.textureNames[size_t(slot)] == "_rt_Reflection") {
                        ensureReflectionTarget(QSize(qMax(1, renderTarget()->pixelSize().width() / 2),
                                                     qMax(1, renderTarget()->pixelSize().height() / 2)));
                        tex = m_reflTex; smp = m_reflSampler;
                        g.usesReflection = true;
                    } else if (slot >= 0 && slot < int(m.textures.size())) {
                        tex = m_blackTex;   // diğer _rt_* hedefleri henüz yok
                    }
                }
                if (!smp) {
                    smp = rhi()->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                            QRhiSampler::Repeat, QRhiSampler::Repeat);
                    smp->create();
                    g.samplers.push_back(smp);
                }
                binds << QRhiShaderResourceBinding::sampledTexture(i + 1, QRhiShaderResourceBinding::FragmentStage
                                                                   | QRhiShaderResourceBinding::VertexStage, tex, smp);
            }
            g.binds = binds;
            g.srb = rhi()->newShaderResourceBindings();
            g.srb->setBindings(binds.cbegin(), binds.cend());
            g.srb->create();
        }
        if (!g.pipeline) {
            g.pipeline = makePipeline(m, g.srb, m_rp, renderTarget()->sampleCount());
            if (!g.pipeline) return false;
        }
        return true;
    }

    void writeUniforms(QRhiBuffer *ubuf, GpuMesh &g, QRhiResourceUpdateBatch *u, const QMatrix4x4 &vp, const QVector3D &eye,
                       const QVector3D &right, const QVector3D &camUp, const QVector3D &fwd, const QSize &px) {
        const Mesh &m = *g.mesh;
        const Shader &sh = *m.shader;
        QByteArray buf(qMax(16, sh.blockSize), 0);
        auto put = [&](const QString &name, const float *v, int n, int index = 0) {
            auto it = sh.members.constFind(name);
            if (it == sh.members.constEnd()) return;
            const Shader::Member &mm = it.value();
            int off = mm.offset + (mm.arrayDim > 0 ? index * mm.arrayStride : 0);
            if (mm.arrayDim > 0 && index >= mm.arrayDim) return;
            using T = QShaderDescription::VariableType;
            if (mm.type == T::Mat3) {
                // std140: 3 sütun, her biri vec4 hizalı; v 16'lık (mat4) dizi olarak gelir
                for (int c = 0; c < 3; ++c) memcpy(buf.data() + off + c * 16, v + c * 4, 3 * sizeof(float));
                return;
            }
            int cap = mm.arrayDim > 0 ? qMin(mm.arrayStride, 16) / 4 : mm.size / 4;
            if (mm.type == T::Float) cap = 1;
            else if (mm.type == T::Vec2) cap = 2;
            else if (mm.type == T::Vec3) cap = 3;
            else if (mm.type == T::Vec4) cap = 4;
            else if (mm.type == T::Mat4) cap = 16;
            if (off + cap * 4 > buf.size()) return;
            memcpy(buf.data() + off, v, sizeof(float) * size_t(qMin(n, cap)));
        };
        auto putVec = [&](const QString &n, const QVector<float> &v) { if (!v.isEmpty()) put(n, v.constData(), int(v.size())); };
        auto putMat = [&](const QString &n, const QMatrix4x4 &mat) { put(n, mat.constData(), 16); };
        auto put3 = [&](const QString &n, const QVector3D &v, int idx = 0) { const float f[3] = {v.x(), v.y(), v.z()}; put(n, f, 3, idx); };
        auto put4 = [&](const QString &n, const QVector4D &v, int idx = 0) { const float f[4] = {v.x(), v.y(), v.z(), v.w()}; put(n, f, 4, idx); };
        auto put1 = [&](const QString &n, float v) { put(n, &v, 1); };

        // Materyal sabitleri: önce shader varsayılanları, sonra materyal/kullanıcı değerleri
        for (auto it = sh.constants.constBegin(); it != sh.constants.constEnd(); ++it) putVec(it.key(), it.value());
        for (auto it = m.values.constBegin(); it != m.values.constEnd(); ++it) putVec(it.key(), it.value());

        const QMatrix4x4 model = m.world;
        putMat("qt_Matrix", vp * model);
        put1("qt_Opacity", 1.f);
        putMat("g_ModelMatrix", model);
        putMat("g_ModelMatrixInverse", model.inverted());
        putMat("g_ViewProjectionMatrix", vp);
        put3("g_EyePosition", eye);
        put1("g_Time", float(m_time));
        put1("g_Alpha", 1.f);
        put3("g_ViewRight", right);
        put3("g_ViewUp", camUp);
        put3("g_OrientationRight", right);
        put3("g_OrientationUp", camUp);
        put3("g_OrientationForward", fwd);
        put3("g_LightAmbientColor", m_scene->ambient);
        put3("g_LightSkylightColor", m_scene->skylight);
        put3("g_AmbientColor", m_scene->ambient);
        for (int i = 0; i < 4; ++i) {
            put3("g_LightsPosition", m_scene->lightPos[i], i);
            put4("g_LightsColorRadius", m_scene->lightColorRadius[i], i);
        }
        for (size_t i = 0; i < m.textures.size(); ++i) {
            const QImage &img = m.textures[i];
            const float w = img.isNull() ? 4.f : float(img.width()), h = img.isNull() ? 4.f : float(img.height());
            put4(QString("g_Texture%1Resolution").arg(i), QVector4D(w, h, w, h));
        }
        put4("g_RenderVar0", QVector4D(1.f / px.width(), 1.f / px.height(), 0, 0));
        { const float ts[2] = {1.f / px.width(), 1.f / px.height()}; put("g_TexelSize", ts, 2); }
        { const float th[2] = {0.5f / px.width(), 0.5f / px.height()}; put("g_TexelSizeHalf", th, 2); }
        if (qEnvironmentVariableIsSet("WE_3D_UDUMP")) {
            static QSet<QString> done;
            if (!done.contains(m.name)) {
                done.insert(m.name);
                std::cerr << "[3D-U] " << m.name.toStdString();
                for (const char *nm : {"g_LightsPosition", "g_LightsColorRadius", "g_LightSkylightColor", "g_Roughness", "g_Light"}) {
                    auto it = sh.members.constFind(nm);
                    if (it == sh.members.constEnd()) continue;
                    const float *f = reinterpret_cast<const float *>(buf.constData() + it->offset);
                    std::cerr << " " << nm << "@" << it->offset << "/" << it->arrayStride << "/" << it->arrayDim << "=(" << f[0] << "," << f[1] << "," << f[2] << "," << f[3] << ")";
                }
                std::cerr << std::endl;
            }
        }
        u->updateDynamicBuffer(ubuf, 0, quint32(buf.size()), buf.constData());
    }

    void releaseMeshes() {
        for (GpuMesh &g : m_gpu) {
            delete g.pipeline; delete g.srb; delete g.vbuf; delete g.ibuf; delete g.ubuf;
            delete g.reflPipeline; delete g.reflSrb; delete g.reflUbuf;
            for (QRhiTexture *t : g.textures) delete t;
            for (QRhiSampler *s : g.samplers) delete s;
        }
        m_gpu.clear();
    }
    void releaseAll() {
        releaseMeshes();
        delete m_audioTex; delete m_whiteTex; delete m_blackTex; delete m_nearest;
        delete m_reflRt; delete m_reflRp; delete m_reflTex; delete m_reflDepth; delete m_reflSampler;
        if (m_audioActive) WeAudio::instance()->release();
    }

    std::shared_ptr<Scene> m_scene;
    std::vector<GpuMesh> m_gpu;
    QRhiRenderPassDescriptor *m_rp = nullptr;
    QRhiTexture *m_audioTex = nullptr, *m_whiteTex = nullptr, *m_blackTex = nullptr;
    QRhiSampler *m_nearest = nullptr;
    QRhiTexture *m_reflTex = nullptr;
    QRhiRenderBuffer *m_reflDepth = nullptr;
    QRhiTextureRenderTarget *m_reflRt = nullptr;
    QRhiRenderPassDescriptor *m_reflRp = nullptr;
    QRhiSampler *m_reflSampler = nullptr;
    QSize m_reflSize;
    QHash<const GpuMesh *, float> m_dist;   // bu karede kameraya uzaklık (saydam sıralaması)
    bool m_defaultsPending = false, m_usesAudio = false, m_audioActive = false;
    double m_time = 0;
};

} // namespace

QQuickRhiItemRenderer *WeScene3D::createRenderer() { return new Renderer; }
