#include <QDesktopServices>
#include <QQmlApplicationEngine>
#include <QCryptographicHash>
#include <QColor>
#include <QImage>
#include <cmath>
#include <QQuickWindow>
#include <LayerShellQt/Shell>
#include <LayerShellQt/Window>
#include <QQmlContext>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QVariantMap>
#include <QDataStream>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSettings>
#include <QProcess>
#include <memory>
#include <QStandardPaths>
#include <QDebug>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <zlib.h>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QRandomGenerator>
#include <QImageReader>
#include "scene_geom.h"
#include "scene_script.h"
#include <QUrl>
#include <QSet>
#include <QTextStream>
#include <QUrl>
#include <QDirIterator>
#include <QTimer>
#include <QScreen>
#include <QGuiApplication>
#include <QFontDatabase>
#include <QCursor>
#include <QQmlComponent>
#include <qqml.h>
#include <QPointer>
#include <QSocketNotifier>
#include <iostream>
#include "helpers.h"
#include "render_test.h"
#include "we_particles.h"
#include "we_puppet.h"
#include "we_scenescript.h"
#include "we_frameclock.h"
#include "we_globalcursor.h"
#include "we_performance.h"
#include "we_audiotexture.h"
#include "we_scene3d.h"
#include "we_texture.h"
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <cstdlib>
#include <thread>
#include <chrono>

// Steam workshop ve duvar kağıdı yönetimi
// ---------------------------------------------------------------------------
// Tema (accent) rengi: wallpaper'ın preview görselinden hesaplanır ve
// ~/.cache/qs_theme_accent dosyasına yazılır. Quickshell bu dosyayı izliyor.
// Böylece renk, wallpaper hangi yoldan (uygulama / Quickshell picker / açılış)
// uygulanırsa uygulansın aynı şekilde güncellenir.
//
// Yöntem: 1x1'e ortalamak yerine (çamurlu/gri sonuç verir) hue histogramı:
//  - Her piksel doygunluk ve parlaklığına göre ağırlıklandırılır
//    (gri / çok koyu pikseller sayılmaz)
//  - En baskın renk tonu (hue) bulunur, komşu binlerle birlikte ortalanır
//  - Sonuç, koyu arka planda okunacak şekilde canlılığa normalize edilir
// ---------------------------------------------------------------------------
// scene.json her zaman kökte olmayabilir (veya farklı adda olabilir): önce standart yol, sonra
// kökteki ve scenes/ altındaki .json dosyalarından "objects" içereni dene.
static QString findSceneJson(const QString &dir) {
    const QString standard = dir + "/scene.json";
    if (QFile::exists(standard)) return standard;
    {
        // project.json'ın "file" alanı sahne dosyasını adıyla söyler (ör. audiophile.json)
        QFile pj(dir + "/project.json");
        if (pj.open(QIODevice::ReadOnly)) {
            const QString file = QJsonDocument::fromJson(pj.readAll()).object().value("file").toString();
            if (file.endsWith(".json", Qt::CaseInsensitive) && QFile::exists(dir + "/" + file)) return dir + "/" + file;
        }
    }
    for (const QString &sub : {QString(), QString("scenes")}) {
        QDir d(sub.isEmpty() ? dir : dir + "/" + sub);
        for (const QString &f : d.entryList(QStringList() << "*.json", QDir::Files)) {
            QFile jf(d.absoluteFilePath(f));
            if (!jf.open(QIODevice::ReadOnly)) continue;
            if (jf.readAll().contains("\"objects\"")) {
                std::cerr << "[SCENE] scene.json yerine bulundu: " << d.absoluteFilePath(f).toStdString() << std::endl;
                return d.absoluteFilePath(f);
            }
        }
    }
    return standard; // açılamayacak, çağıran hata logunu basar
}

// WE doku bayrakları (TEXI) PNG'nin içine "we_flags" metni olarak yazılır; böylece önbellekten
// okunan dokular da doğru sarma/filtre modunu bilir (1=NoInterpolation, 2=ClampUVs).
static bool saveTexturePng(const TexDecoder::Result &r, const QString &path) {
    QImage img = r.image;
    // Tek kanallı (R8 maskeler vb.) dokular TexDecoder'dan opak gri RGBA olarak geliyor. Gri tonlamalı
    // (8 bit) kaydedilince QML'in görüntü önbelleğinde 4 kat az yer tutar: Scarlet Girl'ün 116 tam ekran
    // pulse maskesi RGBA olarak ~960 MB RAM yiyordu. Shader'lar maskenin .r kanalını okur (WE de R8 tutar).
    if (!img.isNull() && img.format() != QImage::Format_Grayscale8) {
        const QImage rgba = img.convertToFormat(QImage::Format_RGBA8888);
        bool gray = true;
        for (int y = 0; y < rgba.height() && gray; ++y) {
            const uchar *s = rgba.constScanLine(y);
            for (int x = 0; x < rgba.width(); ++x, s += 4)
                if (s[3] != 255 || s[0] != s[1] || s[1] != s[2]) { gray = false; break; }
        }
        if (gray) img = rgba.convertToFormat(QImage::Format_Grayscale8);
    }
    img.setText("we_flags", QString::number(r.flags));
    return img.save(path, "PNG");
}
static int pngTextureFlags(const QString &urlOrPath) {
    QString p = urlOrPath;
    if (p.startsWith("file://")) p = QUrl(p).toLocalFile();
    if (p.isEmpty()) return 0;
    return QImageReader(p).text("we_flags").toInt();
}

// Sahne canvas boyutu (general.orthogonalprojection). "auto": true ya da boyut yoksa WE canvas'ı ekran
// çözünürlüğü alır. Eskiden varsayılan 3840×2160 kullanılıyordu: M.Kemal sahnesinin 1680×1050 bayrağı
// ekranın sol alt köşesinde küçük bir kutuya düşüyordu.
static QSizeF sceneCanvasSize(const QJsonObject &ortho, const QJsonArray &objects = QJsonArray()) {
    const double w = ortho.value("width").toDouble(0), h = ortho.value("height").toDouble(0);
    if (!ortho.value("auto").toBool(false) && w > 0 && h > 0) return QSizeF(w, h);
    // "auto": sahne yazarın ekranında kurulmuş; koordinatlar o ekrana göre. Boyutu olan ilk görsel
    // katmanın boyutu canvas sayılır (M.Kemal: bayrak 1680×1050, merkezi 840,525; WE ekranı dolduruyor).
    for (const QJsonValue &v : objects) {
        const QJsonObject o = v.toObject();
        if (!o.value("image").isString()) continue;
        const QStringList p = o.value("size").toString().split(' ', Qt::SkipEmptyParts);
        if (p.size() >= 2 && p[0].toDouble() > 0 && p[1].toDouble() > 0) return QSizeF(p[0].toDouble(), p[1].toDouble());
    }
    if (const QScreen *sc = QGuiApplication::primaryScreen()) {
        const QSize ss = sc->size();
        if (ss.width() > 0 && ss.height() > 0) return QSizeF(ss);
    }
    return QSizeF(1920, 1080);
}

// Çözülmüş doku önbelleğinin dosya adı: doku adı + kaynak dosyanın yolu/boyutu/zamanı. Sadece ad
// kullanılınca farklı wallpaper'lardaki aynı adlı dokular (ör. "flowmask") birbirinin önbelleğini
// kullanıyordu (Beach, Deep Space'in akış maskesiyle çiziliyor, tepeleri çift görünüyordu).
static QString texCacheName(const QString &texName, const QString &texFilePath) {
    const QFileInfo fi(texFilePath);
    const QString key = QString::fromLatin1(QCryptographicHash::hash(
        (fi.absoluteFilePath() + QString::number(fi.size()) + QString::number(fi.lastModified().toSecsSinceEpoch())).toUtf8(),
        QCryptographicHash::Md5).toHex().left(10));
    return QString(texName).replace('/', '_').replace('\\', '_') + "_" + key;
}

static QColor computeAccentFromImage(const QString &path) {
    QImage img(path);
    if (img.isNull()) return QColor();
    img = img.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation)
             .convertToFormat(QImage::Format_RGB32);

    constexpr int BINS = 36;
    double binW[BINS] = {0}, binR[BINS] = {0}, binG[BINS] = {0}, binB[BINS] = {0};
    double totalW = 0.0;
    const int pixelCount = img.width() * img.height();
    if (pixelCount <= 0) return QColor();

    for (int y = 0; y < img.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QColor c(line[x]);
            const double h = c.hueF();
            if (h < 0.0) continue; // tam gri
            const double sat = c.saturationF();
            const double val = c.valueF();
            const double w = std::pow(sat, 1.5) * qBound(0.0, (val - 0.15) / 0.35, 1.0);
            if (w <= 0.0) continue;
            const int b = qBound(0, int(h * BINS), BINS - 1);
            binW[b] += w;
            binR[b] += w * c.redF();
            binG[b] += w * c.greenF();
            binB[b] += w * c.blueF();
            totalW += w;
        }
    }

    // Neredeyse renksiz (siyah-beyaz / gri) görsel -> çağıran varsayılanı kullanır
    if (totalW / pixelCount < 0.03) return QColor();

    int best = 0;
    double bestScore = -1.0;
    for (int i = 0; i < BINS; ++i) {
        const double score = binW[i] + 0.5 * (binW[(i + BINS - 1) % BINS] + binW[(i + 1) % BINS]);
        if (score > bestScore) { bestScore = score; best = i; }
    }

    double w = 0, r = 0, g = 0, b = 0;
    for (int d = -1; d <= 1; ++d) {
        const int idx = (best + d + BINS) % BINS;
        w += binW[idx]; r += binR[idx]; g += binG[idx]; b += binB[idx];
    }
    if (w <= 0.0) return QColor();

    const QColor avg = QColor::fromRgbF(r / w, g / w, b / w);
    const double hue = avg.hueF();
    if (hue < 0.0) return QColor();
    const double sat = qBound(0.55, avg.saturationF(), 0.95);
    const double val = qBound(0.75, avg.valueF(), 1.0);
    return QColor::fromHsvF(hue, sat, val);
}

// dirs: resim aranacak klasörler, öncelik sırasıyla (ilk resim bulunan klasör kullanılır).
// Klasör içinde: önce "preview.*", sonra herhangi bir jpg/jpeg, sonra png, sonra gif/webp.
// Uzantı ve isim büyük/küçük harfe duyarsızdır (Preview.JPG de bulunur).
static QString findPreviewImage(const QStringList &dirs) {
    for (const QString &dir : dirs) {
        if (dir.isEmpty() || !QDir(dir).exists()) continue;
        const QFileInfoList files = QDir(dir).entryInfoList(QDir::Files, QDir::Name);

        QString bestPath;
        int bestRank = 1000;
        for (const QFileInfo &fi : files) {
            const QString ext = fi.suffix().toLower();
            int extRank;
            if (ext == "jpg" || ext == "jpeg") extRank = 0;
            else if (ext == "png") extRank = 1;
            else if (ext == "gif" || ext == "webp") extRank = 2;
            else continue;
            const bool isPreview = fi.completeBaseName().toLower() == "preview";
            const int rank = (isPreview ? 0 : 10) + extRank;
            if (rank < bestRank) { bestRank = rank; bestPath = fi.absoluteFilePath(); }
        }
        if (!bestPath.isEmpty()) return bestPath;
    }
    return QString();
}

static void writeThemeAccentForFolder(const QStringList &dirs) {
    const QString preview = findPreviewImage(dirs);

    QColor accent = preview.isEmpty() ? QColor() : computeAccentFromImage(preview);
    if (!accent.isValid()) accent = QColor("#FFFFFF");
    const QByteArray out = accent.name(QColor::HexRgb).toUtf8() + "\n";

    const QString path = QDir::homePath() + "/.cache/qs_theme_accent";
    QFile old(path);
    if (old.open(QIODevice::ReadOnly)) {
        const bool same = (old.readAll() == out);
        old.close();
        if (same) return; // değişmediyse Quickshell'i gereksiz tetikleme
    }
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(out);
        f.close();
    }
    std::cerr << "[THEME] Accent: " << accent.name().toStdString()
              << " (kaynak: " << (preview.isEmpty() ? QString("yok") : preview).toStdString() << ")" << std::endl;
}

// --render-test modunda true: kullanıcı durumuna dokunan yan etkiler (geçmiş, monitör ataması,
// Quickshell tema rengi, Quickshell istek dosyası, otomatik Steam girişi) kapatılır.
static bool g_renderTestMode = false;

// Sampler adının doku yuvası: "g_Texture7" -> 7. Çözünürlük uniform'u (g_Texture7Resolution) bu numarayla
// WE kamera parallax'ı: kayma = (kök.origin − P) × amount × kök.parallaxDepth.
// Kök = en üst ata; çocuklar onun değerleriyle kayar. Origin'siz kök canvas merkezinde (World::matrix ile aynı).
static void setParallax(QVariantMap &m, const SceneGeom::World &world, const QJsonObject &obj, double cw, double ch) {
    const QJsonObject r = world.root(obj);
    double pd[3] = {1, 1, 0}, org[3] = {cw / 2, ch / 2, 0};
    SceneGeom::getVec(r, "parallaxDepth", pd);
    SceneGeom::getVec(r, "origin", org);
    m["parallaxDepth"] = QVariantList{pd[0], pd[1]};
    m["parallaxOrigin"] = QVariantList{org[0], org[1]};
}

// eşleşir, sampler listesindeki sırayla değil (blend: [g_Texture0, g_Texture7(maske), g_Texture1...] gibi
// sıralarda ikon dokusuna başka dokunun boyutu gidiyordu; Game of Life ikonları 32/13 kat ölçekleniyordu).
static int samplerSlot(const QString &samplerName, int fallback) {
    static const QRegularExpression re(QStringLiteral("^g_Texture(\\d+)$"));
    const auto m = re.match(samplerName);
    return m.hasMatch() ? m.captured(1).toInt() : fallback;
}


// steamcmd'nin indirdiği/Steam'in kullandığı workshop klasörü adayları (öncelik sırasıyla).
// Arch'taki steamcmd sarmalayıcısı Steam kökü olarak ~/.steam kullanır.
static QStringList steamWorkshopRoots() {
    const QString h = QDir::homePath();
    return {
        h + "/.steam/steamapps/workshop/content/431960",
        h + "/.steam/SteamApps/workshop/content/431960",
        h + "/.local/share/Steam/steamapps/workshop/content/431960",
        h + "/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/workshop/content/431960",
        h + "/.local/share/SteamCMD/steamapps/workshop/content/431960",
    };
}

// Steam istemcisinin kurulu olduğu kök klasörler (yerel paket, ~/.steam bağı, flatpak)
static QStringList steamClientRoots() {
    const QString h = QDir::homePath();
    QStringList out;
    for (const QString &r : {h + "/.local/share/Steam", h + "/.steam/steam",
                             h + "/.var/app/com.valvesoftware.Steam/.local/share/Steam"}) {
        const QString c = QFileInfo(r).canonicalFilePath();
        if (!c.isEmpty() && QFile::exists(c + "/config/loginusers.vdf") && !out.contains(c)) out << c;
    }
    return out;
}

// Steam istemcisinde en son oturum açan hesap (config/loginusers.vdf, "MostRecent" "1").
// steamcmd ile aynı hesapla giriş yapmak istemcinin oturumunu düşürüyor (ve tersi): bu yüzden
// istemci kuruluysa hesap buradan okunur, steamcmd'ye hiç giriş yaptırılmaz.
struct SteamClientAccount { QString accountName, personaName, root; bool valid() const { return !accountName.isEmpty(); } };
static SteamClientAccount detectSteamClientAccount() {
    SteamClientAccount best;
    for (const QString &root : steamClientRoots()) {
        QFile f(root + "/config/loginusers.vdf");
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QString txt = QString::fromUtf8(f.readAll());
        // Her kullanıcı bloğu: "7656..." { "AccountName" "x" "PersonaName" "y" ... "MostRecent" "1" }
        static const QRegularExpression block(QStringLiteral("\"\\d{17}\"\\s*\\{([^{}]*)\\}"));
        static const QRegularExpression kv(QStringLiteral("\"(\\w+)\"\\s*\"([^\"]*)\""));
        for (auto it = block.globalMatch(txt); it.hasNext();) {
            const QString body = it.next().captured(1);
            QMap<QString, QString> m;
            for (auto k = kv.globalMatch(body); k.hasNext();) { const auto km = k.next(); m[km.captured(1).toLower()] = km.captured(2); }
            if (m.value("accountname").isEmpty()) continue;
            const bool recent = m.value("mostrecent") == "1";
            if (!best.valid() || recent) best = {m.value("accountname"), m.value("personaname"), root};
            if (recent) return best;
        }
    }
    return best;
}

// steamcmd çıktısından girişin gerçekten başarılı olup olmadığını anlar.
// Başarılı girişte steamcmd "Logging in user '...' to Steam Public...OK" ve
// "Waiting for user info...OK" yazar ("Logged in OK" yazmaz).
static bool steamLoginSucceeded(const QString &output, int exitCode) {
    if (exitCode != 0) return false;
    static const QRegularExpression ok(R"(to Steam Public\.\.\.(\x1b\[[0-9;]*m)*OK|Waiting for user info\.\.\.(\x1b\[[0-9;]*m)*OK|Logged in OK)");
    return ok.match(output).hasMatch();
}

class WallpaperManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList wallpapers READ wallpapers NOTIFY wallpapersChanged)
    Q_PROPERTY(QStringList categories READ categories NOTIFY categoriesChanged)
    Q_PROPERTY(QString downloadStatus READ downloadStatus NOTIFY downloadStatusChanged)
    Q_PROPERTY(QVariantList searchResults READ searchResults NOTIFY searchResultsChanged)
    Q_PROPERTY(int searchPage READ searchPage NOTIFY searchResultsChanged)
    Q_PROPERTY(int searchTotalPages READ searchTotalPages NOTIFY searchResultsChanged)
    Q_PROPERTY(bool searchLoading READ searchLoading NOTIFY searchResultsChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery NOTIFY searchResultsChanged)
    Q_PROPERTY(bool isLoggedIn READ isLoggedIn NOTIFY loginStatusChanged)
    Q_PROPERTY(QString loginStatus READ loginStatus NOTIFY loginStatusChanged)
    Q_PROPERTY(qreal wallpaperVolume READ wallpaperVolume WRITE setWallpaperVolume NOTIFY wallpaperVolumeChanged)
    Q_PROPERTY(bool hasSavedAccount READ hasSavedAccount NOTIFY loginStatusChanged)
    Q_PROPERTY(bool offlineMode READ offlineMode NOTIFY loginStatusChanged)
    Q_PROPERTY(bool loginCheckInProgress READ loginCheckInProgress NOTIFY loginStatusChanged)
    Q_PROPERTY(QString savedAccountName READ savedAccountName NOTIFY loginStatusChanged)
    Q_PROPERTY(bool usingSteamClient READ usingSteamClient NOTIFY loginStatusChanged)
    Q_PROPERTY(QString steamClientAccount READ steamClientAccount NOTIFY loginStatusChanged)
    Q_PROPERTY(QStringList connectedScreens READ connectedScreens NOTIFY connectedScreensChanged)
    Q_PROPERTY(QVariantMap monitorAssignments READ monitorAssignments NOTIFY monitorAssignmentsChanged)
    // --- Ayarlar penceresi: dil / font ---
    Q_PROPERTY(QString appLanguage READ appLanguage WRITE setAppLanguage NOTIFY appLanguageChanged)
    Q_PROPERTY(QString appFont READ appFont WRITE setAppFont NOTIFY appFontChanged)
    Q_PROPERTY(QStringList availableFonts READ availableFonts CONSTANT)
    // --- İmleç takibi / tıklama yakalama (ekran başına açılıp kapatılabilir) ---
    Q_PROPERTY(QVariantMap interactiveScreens READ interactiveScreens NOTIFY interactiveScreensChanged)

public:
    // Metin objelerinin SceneScript'ini (saat, tarih...) çalıştırıp güncel metni döndürür.
    // Script yüklenemez ya da hata verirse "initial" aynen döner.
    Q_INVOKABLE QString evalTextScript(const QString &script, const QVariantMap &props, const QString &initial) {
        return m_sceneScripts.evalText(script, props, initial);
    }
private:
    SceneScriptRunner m_sceneScripts;
public:

    explicit WallpaperManager(QObject *parent = nullptr) : QObject(parent) {
        // İlk var olan workshop klasörü seçilir; hiçbiri yoksa steamcmd'nin indireceği yer
        // (Arch'ın steamcmd paketi ~/.steam altına indirir).
        const QStringList roots = steamWorkshopRoots();
        m_workshopPath = roots.first();
        for (const QString &r : roots) if (QDir(r).exists()) { m_workshopPath = r; break; }

        std::cerr << "[PATH] SEÇİLEN workshop klasörü: " << m_workshopPath.toStdString() << std::endl;

        m_settings = new QSettings("wallpaper-engine", "settings", this);
        m_networkManager = new QNetworkAccessManager(this);

        
        m_wallpaperVolume = m_settings->value("audio/volume", 0.7).toDouble();
        m_wallpaperVolume = qBound(0.0, m_wallpaperVolume, 1.0);

        m_isLoggedIn = false; 
        m_loginStatus = "Giriş Bekleniyor...";
        m_offlineMode = false;

        
        m_savedUser = m_settings->value("account/savedUser", "").toString();
        m_hasSavedAccount = !m_savedUser.isEmpty();

        
        m_appLanguage = m_settings->value("ui/language", "tr").toString();
        m_appFont = m_settings->value("ui/font", QGuiApplication::font().family()).toString();
        if (!m_appFont.isEmpty() && m_appFont != QGuiApplication::font().family()) {
            QGuiApplication::setFont(QFont(m_appFont));
        }

        loadInteractiveSettings();

        loadHistory();
        loadMonitorAssignments();
        scanDirectory();
        startTimer(3000);

        
        m_connectedScreens = screenNameList();
        connect(qApp, &QGuiApplication::screenAdded, this, [this](QScreen*) {
            m_connectedScreens = screenNameList();
            emit connectedScreensChanged();
        });
        connect(qApp, &QGuiApplication::screenRemoved, this, [this](QScreen*) {
            m_connectedScreens = screenNameList();
            emit connectedScreensChanged();
        });

        
        
        
        
        
        
        
        
        
        
        
        
        
        if (g_renderTestMode) return;   // test modunda Quickshell isteklerini ve oto-girişi atla
        m_requestPollTimer = new QTimer(this);
        connect(m_requestPollTimer, &QTimer::timeout, this, &WallpaperManager::checkWallpaperRequest);
        m_requestPollTimer->start(400);
        checkWallpaperRequest(); 

        
        
        
        // Açılışta steamcmd ile otomatik giriş YAPILMAZ: aynı hesapla steamcmd oturumu Steam istemcisini
        // düşürüyordu. Steam istemcisi kuruluysa hesabı ondan alınır; yoksa kayıtlı steamcmd hesabı
        // doğrulanmadan kullanılır (oturum geçersizse indirme sırasında anlaşılır).
        if (!useSteamClientAccount() && m_hasSavedAccount && !m_settings->value("account/loggedOut", false).toBool()) {
            m_isLoggedIn = true;
            m_loginStatus = "Giriş Başarılı (Hesap: " + m_savedUser + ")";
        }
    }

    QVariantList wallpapers() const { return m_filteredWallpapers; }
    QVariantList allWallpapers() const { return m_allWallpapers; }
    QString workshopPath() const { return m_workshopPath; }
    QStringList categories() const { return m_categories; }
    QString downloadStatus() const { return m_downloadStatus; }
    QVariantList searchResults() const { return m_searchResults; }
    int searchPage() const { return m_searchPage; }
    int searchTotalPages() const { return m_searchTotalPages; }
    bool searchLoading() const { return m_searchLoading; }
    QString searchQuery() const { return m_searchQuery; }
    bool isLoggedIn() const { return m_isLoggedIn; }
    QString loginStatus() const { return m_loginStatus; }
    bool hasSavedAccount() const { return m_hasSavedAccount; }
    bool offlineMode() const { return m_offlineMode; }
    bool loginCheckInProgress() const { return m_loginCheckInProgress; }
    QString savedAccountName() const { return m_savedUser; }
    QStringList connectedScreens() const { return m_connectedScreens; }
    QVariantMap monitorAssignments() const { return m_monitorWallpaperId; }

    
    QString appLanguage() const { return m_appLanguage; }
    void setAppLanguage(const QString &lang) {
        const QString normalized = (lang == "en") ? "en" : "tr";
        if (m_appLanguage == normalized) return;
        m_appLanguage = normalized;
        std::cerr << "[SETTINGS] Dil değiştirildi: " << m_appLanguage.toStdString() << std::endl;
        m_settings->setValue("ui/language", m_appLanguage);
        m_settings->sync();
        emit appLanguageChanged();
    }

    
    QString appFont() const { return m_appFont; }
    Q_INVOKABLE void setAppFont(const QString &family) {
        if (family.isEmpty() || m_appFont == family) return;
        m_appFont = family;
        std::cerr << "[SETTINGS] Font değiştirildi: " << family.toStdString() << std::endl;
        QGuiApplication::setFont(QFont(family));
        m_settings->setValue("ui/font", family);
        m_settings->sync();
        emit appFontChanged();
    }

    static QStringList availableFonts() {
        QStringList families = QFontDatabase::families();
        families.sort(Qt::CaseInsensitive);
        return families;
    }

    
    QVariantMap interactiveScreens() const { return m_interactiveByScreen; }
    Q_INVOKABLE bool isInteractiveForScreen(const QString &screenName) const {
        return m_interactiveByScreen.value(screenName, false).toBool();
    }

    
    static QStringList screenNameList() {
        QStringList names;
        for (QScreen *s : QGuiApplication::screens()) names << s->name();
        return names;
    }

    qreal wallpaperVolume() const { return m_wallpaperVolume; }
    void setWallpaperVolume(qreal v) {
        v = qBound(0.0, v, 1.0);
        if (qFuzzyCompare(v + 1.0, m_wallpaperVolume + 1.0)) return; 
        m_wallpaperVolume = v;
        m_settings->setValue("audio/volume", v);
        m_settings->sync();
        emit wallpaperVolumeChanged();
    }

    
    
    
    
    
    Q_INVOKABLE void loginToSteam(QString user, QString pass, QString guardCode = "") {
        user = user.trimmed();
        std::cerr << "[STEAM] Giriş tetiklendi. Kullanıcı: " << user.toStdString() << std::endl;

        if (user.isEmpty() || pass.isEmpty()) {
            m_isLoggedIn = false;
            m_loginStatus = "Hata: Kullanıcı adı ve şifre boş olamaz!";
            emit loginStatusChanged();
            return;
        }

        const QString steamCmdBin = QStandardPaths::findExecutable("steamcmd");
        if (steamCmdBin.isEmpty()) {
            m_isLoggedIn = false;
            m_loginStatus = "Hata: 'steamcmd' bulunamadı, hesap doğrulanamıyor. Lütfen steamcmd'yi kurun "
                             "(örn. 'sudo pacman -S steamcmd').";
            emit loginStatusChanged();
            return;
        }

        m_settings->remove("account/loggedOut");
        m_loginStatus = "Hesap doğrulanıyor...";
        m_loginCheckInProgress = true;
        emit loginStatusChanged();

        auto *process = new QProcess(this);
        process->setProcessChannelMode(QProcess::MergedChannels);

        QStringList arguments;
        arguments << "@ShutdownOnFailedCommand" << "1" << "@NoPromptForPassword" << "1";
        if (!guardCode.trimmed().isEmpty()) {
            arguments << "+login" << user << pass << guardCode.trimmed();
        } else {
            arguments << "+login" << user << pass;
        }
        arguments << "+quit";

        auto outputBuffer = std::make_shared<QString>();
        connect(process, &QProcess::readyReadStandardOutput, process, [process, outputBuffer]() {
            *outputBuffer += QString::fromUtf8(process->readAllStandardOutput());
        });

        
        auto *timeoutTimer = new QTimer(process);
        timeoutTimer->setSingleShot(true);
        timeoutTimer->start(120000); // ilk çalıştırmada steamcmd kendini güncelliyor, 30 sn yetmiyordu
        connect(timeoutTimer, &QTimer::timeout, process, [process]() {
            if (process->state() != QProcess::NotRunning) process->kill();
        });

        connect(process, static_cast<void(QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
                this, [this, process, outputBuffer, user](int exitCode, QProcess::ExitStatus exitStatus) {
            const QString output = *outputBuffer;
            m_loginCheckInProgress = false;

            // ÖNEMLİ: başarı kontrolü EN ÖNCE yapılmalı. Kodla yapılan başarılı bir girişin
            // çıktısında da "Steam Guard" geçebiliyor; eskiden needsGuard önce kontrol
            // edildiği için steamcmd giriş yapsa bile "kod gerekli" deniyordu.
            const bool loggedInOk = steamLoginSucceeded(output, exitCode);
            const bool badCode = output.contains("Two-factor code mismatch", Qt::CaseInsensitive)
                                  || output.contains("Invalid Login Auth Code", Qt::CaseInsensitive)
                                  || output.contains("InvalidLoginAuthCode", Qt::CaseInsensitive)
                                  || output.contains("TwoFactorCodeMismatch", Qt::CaseInsensitive);
            const bool rateLimited = output.contains("Rate Limit Exceeded", Qt::CaseInsensitive);
            const bool needsGuard = output.contains("Steam Guard", Qt::CaseInsensitive)
                                     || output.contains("Two-factor", Qt::CaseInsensitive)
                                     || output.contains("Please check your email", Qt::CaseInsensitive)
                                     || output.contains("AccountLogonDenied", Qt::CaseInsensitive);
            const bool badPassword = output.contains("Invalid Password", Qt::CaseInsensitive)
                                      || output.contains("InvalidPassword", Qt::CaseInsensitive);

            if (loggedInOk) {
                // Şifreyi saklamıyoruz: steamcmd oturumu (refresh token) ~/.steam/config altında
                // kendisi tutuyor; sonraki girişler/indirmeler sadece "+login <kullanıcı>" ile yapılır.
                // Şifreyi tekrar göndermek her seferinde yeni bir Steam Guard kodu istetir.
                m_savedUser = user;
                m_savedPass.clear();
                m_settings->setValue("account/savedUser", user);
                m_settings->sync();
                m_hasSavedAccount = true;
                m_isLoggedIn = true;
                m_offlineMode = false;
                m_loginStatus = "Giriş Başarılı (Hesap: " + user + ")";
            } else if (rateLimited) {
                m_isLoggedIn = false;
                m_loginStatus = "Steam çok fazla deneme yapıldığını söylüyor (Rate Limit). Biraz bekleyip tekrar dene.";
            } else if (badCode) {
                m_isLoggedIn = false;
                m_loginStatus = "Steam Guard kodu hatalı veya süresi dolmuş. Yeni kodu gir ve tekrar dene.";
            } else if (badPassword) {
                m_isLoggedIn = false;
                m_loginStatus = "Giriş başarısız: kullanıcı adı veya şifre hatalı.";
            } else if (needsGuard) {
                m_isLoggedIn = false;
                m_loginStatus = "Steam Guard kodu gerekli. E-postana/telefonuna gelen kodu gir ve tekrar dene.";
            } else if (exitStatus == QProcess::CrashExit || exitCode == -1) {
                m_isLoggedIn = false;
                m_loginStatus = "steamcmd zaman aşımına uğradı (ilk çalıştırmada güncelleme indiriyor olabilir), tekrar dene.";
            } else {
                m_isLoggedIn = false;
                m_loginStatus = "Giriş doğrulanamadı (beklenmeyen yanıt), tekrar deneyin.";
            }
            if (!loggedInOk)
                std::cerr << "[STEAM] Giriş başarısız, steamcmd çıktısının sonu:\n"
                           << output.right(1500).toStdString() << std::endl;
            emit loginStatusChanged();
            process->deleteLater();
        });

        process->start(steamCmdBin, arguments);
    }

    
    
    
    
    // Steam istemcisinin hesabıyla oturum aç (şifre gerekmez). Bulunamazsa false.
    Q_INVOKABLE bool useSteamClientAccount() {
        const SteamClientAccount a = detectSteamClientAccount();
        m_steamClientAccount = a.accountName;
        m_steamClientPersona = a.personaName;
        if (!a.valid()) { emit loginStatusChanged(); return false; }
        if (m_settings->value("account/loggedOut", false).toBool() && !m_userAskedSteamClient) { emit loginStatusChanged(); return false; }
        m_settings->remove("account/loggedOut");
        m_isLoggedIn = true;
        m_offlineMode = false;
        m_usingSteamClient = true;
        m_savedUser = a.accountName;
        m_loginStatus = "Steam istemcisi: " + (a.personaName.isEmpty() ? a.accountName : a.personaName);
        std::cerr << "[STEAM] Steam istemcisinin hesabı kullanılıyor (steamcmd girişi yapılmıyor)" << std::endl;
        emit loginStatusChanged();
        return true;
    }
    Q_INVOKABLE bool loginWithSteamClient() { m_userAskedSteamClient = true; return useSteamClientAccount(); }
    bool usingSteamClient() const { return m_usingSteamClient; }
    QString steamClientAccount() const { return m_steamClientPersona.isEmpty() ? m_steamClientAccount : m_steamClientPersona; }

    Q_INVOKABLE bool hasAccount() const {
        return m_hasSavedAccount;
    }

    
    Q_INVOKABLE void continueOffline() {
        m_offlineMode = true;
        m_isLoggedIn = false;
        m_loginStatus = "Çevrimdışı mod aktif -- atölye özellikleri kapalı.";
        emit loginStatusChanged();
    }

    
    Q_INVOKABLE void logout() {
        // Steam istemcisinin oturumuna dokunulmaz; sadece bu uygulama bir sonraki açılışta da
        // otomatik giriş yapmasın diye işaretlenir.
        m_settings->setValue("account/loggedOut", true);
        m_usingSteamClient = false;
        m_userAskedSteamClient = false;
        m_isLoggedIn = false;
        m_offlineMode = false;
        m_hasSavedAccount = false;
        m_savedUser.clear();
        m_savedPass.clear();
        m_settings->remove("account/savedUser");
        m_settings->sync();
        m_loginStatus = "Çıkış yapıldı.";
        emit loginStatusChanged();
    }

    Q_INVOKABLE void filterByCategory(const QString &category) {
        m_currentCategory = category;
        applyLibraryFilter();
    }

    
    
    Q_INVOKABLE void searchLibrary(const QString &query) {
        m_currentSearchQuery = query.trimmed();
        std::cerr << "[LIBRARY-SEARCH] sorgu: '" << m_currentSearchQuery.toStdString() << "'" << std::endl;
        applyLibraryFilter();
    }

    
    
    void applyLibraryFilter() {
        m_filteredWallpapers.clear();
        const QString needle = m_currentSearchQuery.trimmed();

        for (const auto &wpVal : m_allWallpapers) {
            QVariantMap wp = wpVal.toMap();
            QStringList tags = wp["tags"].toStringList();

            bool categoryMatch = false;
            if (m_currentCategory == "Hepsi") categoryMatch = true;
            else if (m_currentCategory == "Önerilenler") categoryMatch = isRecommended(tags);
            else categoryMatch = tags.contains(m_currentCategory);

            if (!categoryMatch) continue;

            if (!needle.isEmpty()) {
                const bool titleMatch = wp["title"].toString().contains(needle, Qt::CaseInsensitive);
                const bool idMatch = wp["id"].toString().contains(needle, Qt::CaseInsensitive);
                bool tagMatch = false;
                for (const QString &tag : tags) {
                    if (tag.contains(needle, Qt::CaseInsensitive)) { tagMatch = true; break; }
                }
                if (!titleMatch && !idMatch && !tagMatch) continue;
            }

            m_filteredWallpapers.append(wp);
        }
        emit wallpapersChanged();
    }

    Q_INVOKABLE void searchSteamWorkshop(QString query, int page = 1) {
        m_searchResults.clear();
        m_searchQuery = query;
        m_searchPage = qMax(1, page);
        m_searchLoading = true;
        emit searchResultsChanged();

        // Sayfalama: Steam'in "p" parametresi (sayfa başına 30 öğe)
        QString url = "https://steamcommunity.com/workshop/browse/?appid=431960&searchtext="
                      + QString::fromUtf8(QUrl::toPercentEncoding(query));
        if(query.isEmpty()) {
            url = "https://steamcommunity.com/workshop/browse/?appid=431960&browsesort=trend&section=readytouseitems";
        }
        url += "&numperpage=30&p=" + QString::number(m_searchPage);

        QNetworkRequest request((QUrl(url)));
        request.setHeader(QNetworkRequest::UserAgentHeader, "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36");
        
        QNetworkReply *reply = m_networkManager->get(request);
        connect(reply, &QNetworkReply::finished, [this, reply]() {
            if (reply->error() == QNetworkReply::NoError) {
                QString html = QString::fromUtf8(reply->readAll());
                QRegularExpression itemRegex(
                    "<a[^>]+href=\"https://steamcommunity\\.com/sharedfiles/filedetails/\\?id=(\\d+)\"[^>]*>(.*?)</a>",
                    QRegularExpression::DotMatchesEverythingOption);
                QRegularExpression srcRegex("src=\"([^\"]+)\"");
                QRegularExpression altRegex("alt=\"([^\"]*)\"");

                QRegularExpressionMatchIterator i = itemRegex.globalMatch(html);
                QSet<QString> seenIds;
                while (i.hasNext()) {
                    QRegularExpressionMatch match = i.next();
                    QString id = match.captured(1);
                    QString innerHtml = match.captured(2);

                    if (!innerHtml.contains("<img")) continue;
                    if (seenIds.contains(id)) continue;

                    QRegularExpressionMatch srcMatch = srcRegex.match(innerHtml);
                    if (!srcMatch.hasMatch()) continue;
                    QRegularExpressionMatch altMatch = altRegex.match(innerHtml);

                    QVariantMap item;
                    item["id"] = id;
                    item["preview"] = srcMatch.captured(1);
                    item["title"] = altMatch.hasMatch() ? altMatch.captured(1).trimmed() : ("Workshop #" + id);
                    m_searchResults.append(item);
                    seenIds.insert(id);
                }
                // Toplam sayfa: sayfalama bağlantılarındaki en büyük "p=" değeri (yoksa en az bu sayfa)
                // Steam sayfası verileri gömülü (kaçışlı) JSON olarak taşıyor: \"total_pages\":1000
                int maxPage = m_searchPage;
                static const QRegularExpression totalRe("total_pages\\\\?\"\\s*:\\s*(\\d+)");
                const QRegularExpressionMatch tm = totalRe.match(html);
                if (tm.hasMatch()) maxPage = qMax(maxPage, tm.captured(1).toInt());
                if (m_searchResults.isEmpty()) maxPage = m_searchPage;
                m_searchTotalPages = maxPage;
                m_searchLoading = false;
                emit searchResultsChanged();
            } else {
                m_searchLoading = false;
                emit searchResultsChanged();
            }
            reply->deleteLater();
        });
    }

    Q_INVOKABLE void downloadFromWorkshop(QString itemId, QString user = "", QString pass = "") {
        itemId = itemId.trimmed();
        if (itemId.contains("id=")) itemId = itemId.split("id=").last().split("&").first();

        if (itemId.isEmpty()) {
            m_downloadStatus = "Hata: Gecersiz ID!";
            emit downloadStatusChanged();
            return;
        }

        // Steam istemcisi kuruluysa indirme onun üzerinden: öğenin sayfası Steam'de açılır, kullanıcı
        // "Abone ol"a basar, Steam indirir; scanDirectory indirilen klasörü kütüphaneye bağlar.
        // steamcmd'ye giriş yaptırmak istemcinin oturumunu düşürdüğü için kullanılmaz.
        if (!steamClientRoots().isEmpty()) {
            {
                QStringList hidden = m_settings->value("workshop/hiddenSteamItems").toStringList();
                if (hidden.removeAll(itemId) > 0) m_settings->setValue("workshop/hiddenSteamItems", hidden);
            }
            QStringList pending = m_settings->value("workshop/pendingSteamDownloads").toStringList();
            if (!pending.contains(itemId)) pending << itemId;
            m_settings->setValue("workshop/pendingSteamDownloads", pending);
            m_settings->sync();
            QDesktopServices::openUrl(QUrl("steam://url/CommunityFilePage/" + itemId));
            m_downloadStatus = "Steam'de açıldı: 'Abone ol'a bas, inince kütüphaneye eklenecek (ID: " + itemId + ")";
            emit downloadStatusChanged();
            linkSteamClientDownloads();
            return;
        }

        QString steamCmdBin = QStandardPaths::findExecutable("steamcmd");
        if (steamCmdBin.isEmpty()) {
            m_downloadStatus = "Hata: steamcmd bulunamadi";
            emit downloadStatusChanged();
            return;
        }

        m_downloadStatus = "Indiriliyor (ID: " + itemId + ")...";
        emit downloadStatusChanged();

        QProcess *process = new QProcess(this);
        process->setProcessChannelMode(QProcess::ForwardedChannels);

        QStringList arguments;
        arguments << "@ShutdownOnFailedCommand" << "0" << "@NoPromptForPassword" << "1";

        // Şifre GÖNDERİLMİYOR: steamcmd girişte kaydettiği oturumu (refresh token) kullanır.
        // Şifreyle girmek her indirmede yeni bir Steam Guard kodu istetiyordu.
        const QString targetUser = user.isEmpty() ? m_savedUser : user;
        if (!pass.isEmpty() && !targetUser.isEmpty()) {
            arguments << "+login" << targetUser << pass;
        } else if (!targetUser.isEmpty()) {
            arguments << "+login" << targetUser;
        } else {
            arguments << "+login" << "anonymous";
        }
        arguments << "+workshop_download_item" << "431960" << itemId << "+quit";

        connect(process, &QProcess::finished, [this, process, itemId](int exitCode) {
            if (exitCode == 0) {
                m_downloadStatus = "Basarili!";
                QString downloadedDir;
                for (const QString &root : steamWorkshopRoots()) {
                    if (QDir(root + "/" + itemId).exists()) { downloadedDir = root + "/" + itemId; break; }
                }
                QString targetDir = m_workshopPath + "/" + itemId;
                
                if (QDir(downloadedDir).exists() && !QDir(targetDir).exists()) {
                    QDir().mkpath(m_workshopPath);
                    QFile::link(downloadedDir, targetDir);
                }
                scanDirectory();
            } else {
                m_downloadStatus = "Hata! Kod: " + QString::number(exitCode);
            }
            emit downloadStatusChanged();
            process->deleteLater();
        });

        process->start("steamcmd", arguments);
    }

    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    static QString rgbStringToHex(const QString &rgb, const QString &fallback = "#FFAA55") {
        const QStringList parts = rgb.split(' ', Qt::SkipEmptyParts);
        if (parts.size() < 3) return fallback;
        bool ok1, ok2, ok3;
        int r = parts[0].toInt(&ok1);
        int g = parts[1].toInt(&ok2);
        int b = parts[2].toInt(&ok3);
        if (!ok1 || !ok2 || !ok3) return fallback;
        r = qBound(0, r, 255); g = qBound(0, g, 255); b = qBound(0, b, 255);
        return QString("#%1%2%3")
                   .arg(r, 2, 16, QChar('0'))
                   .arg(g, 2, 16, QChar('0'))
                   .arg(b, 2, 16, QChar('0'))
                   .toUpper();
    }

    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    // Tek bir particle preset dosyasını (.json) bir QVariantMap'e çözer.
    // originX/originY: bu sistemin konumlandırılacağı (obje kökenli) piksel
    // koordinatları. depth: sonsuz döngüye karşı güvenlik sınırı.
    // Sahnedeki partikül objelerini WeParticles item'ına (we_particles.cpp) verilecek tanımlara
    // çevirir. Preset'in kendisi (emitter/initializer/operator/renderer/children/materyal) item
    // tarafında okunur; burada sadece objeye özgü bilgiler toplanır:
    //   presetPath  : objenin "particle" alanı (paket kökü ya da WE assets'e göre göreli)
    //   roots       : dosya arama kökleri (paket, sonra WE assets)
    //   matrix      : objenin dünya matrisi (origin/angles/scale + parent zinciri), sütun-ana 16 sayı
    //   override    : instanceoverride (rate/lifetime/size/speed/alpha/count/color/brightness çarpanları)
    // Materyal sabit değeri: düz sayı/"x y z" ya da kullanıcı özelliğine/SceneScript'e bağlı
    // {"user":..,"script":..,"value":..} sarmalayıcısı. Sarmalayıcı eskiden olduğu gibi QML'e
    // gidiyordu ("[object Object]" -> 0): ör. script'le canlandırılan tint rengi siyah oluyordu.
    // Kayıtlı "value" kullanılır (script'in kendisi henüz çalıştırılmıyor). bool -> 0/1.
    static QVariant shaderValueVariant(const QJsonValue &raw) {
        const QJsonValue v = SceneGeom::unwrap(raw);
        if (v.isBool()) return v.toBool() ? 1.0 : 0.0;
        return v.toVariant();
    }

    // SceneScript thisScene.createLayer(model): model json'undan yeni bir görsel katman tanımı.
    // WE, workshop'tan gelen varlık yollarını script'in workshop ID'sine göre yeniden eşliyor:
    // "models/bar.json" -> "models/workshop/<id>/bar.json".
    Q_INVOKABLE QVariantMap resolveScriptLayer(const QString &extractDir, const QString &model, const QString &workshopId) {
        QStringList cands{model};
        const int slash = model.indexOf('/');
        if (!workshopId.isEmpty() && slash > 0) cands << model.left(slash) + "/workshop/" + workshopId + model.mid(slash);
        QString found;
        for (const QString &c : cands)
            if (QFile::exists(extractDir + "/" + c) || (!weAssetsDir().isEmpty() && QFile::exists(weAssetsDir() + "/" + c))) { found = c; break; }
        QVariantMap layer;
        if (found.isEmpty()) {
            std::cerr << "[SCENESCRIPT] createLayer: model bulunamadı: " << model.toStdString() << std::endl;
            return layer;
        }
        QJsonObject obj{{"image", found}};
        QString texPath;
        const QString resolved = resolveObjectImage(obj, extractDir, &texPath);
        if (resolved.isEmpty() || resolved.startsWith("VIDEO::")) return layer;
        QSize sz = QImageReader(resolved).size();
        if (!sz.isValid()) sz = QSize(16, 16);
        // Sprite sheet: katman bir kare boyutundadır, kareler QML'de oynatılır
        if (!texPath.isEmpty()) {
            const QVariantList frames = readTexSpriteFrames(texPath, sz);
            if (!frames.isEmpty()) {
                layer["spriteFrames"] = frames;
                const QVariantList f0 = frames.first().toList();
                sz = QSize(qMax(1, qRound((f0[2].toDouble() - f0[0].toDouble()) * sz.width())),
                           qMax(1, qRound((f0[3].toDouble() - f0[1].toDouble()) * sz.height())));
            }
        }
        layer["name"] = QFileInfo(found).baseName();
        layer["imagePath"] = "file://" + resolved;
        layer["isVideo"] = false;
        layer["alpha"] = 1.0;
        // Materyalin renk/alfa/parlaklık sabitleri (ör. workshop "tint" shader'ı: color, Alpha, Bright) katman
        // çarpanı olarak uygulanır. Honda Hornet'in script'le çoğaltılan ses çubukları materyal rengi turuncu
        // iken beyaz çiziliyordu: script katmanları materyal shader'ından geçmiyor.
        {
            QString mp = extractDir + "/" + found;
            if (!QFile::exists(mp) && !weAssetsDir().isEmpty()) mp = weAssetsDir() + "/" + found;
            QFile mf(mp);
            if (mf.open(QIODevice::ReadOnly)) {
                const QString matRel = QJsonDocument::fromJson(mf.readAll()).object().value("material").toString();
                QString matPath = extractDir + "/" + matRel;
                if (!QFile::exists(matPath) && !weAssetsDir().isEmpty()) matPath = weAssetsDir() + "/" + matRel;
                QFile matf(matPath);
                if (!matRel.isEmpty() && matf.open(QIODevice::ReadOnly)) {
                    const QJsonObject csv = QJsonDocument::fromJson(matf.readAll()).object().value("passes").toArray()
                                                .first().toObject().value("constantshadervalues").toObject();
                    const QStringList c = SceneGeom::unwrap(csv.value("color")).toString().split(' ', Qt::SkipEmptyParts);
                    if (c.size() >= 3) layer["tint"] = QVariantList{c[0].toDouble(), c[1].toDouble(), c[2].toDouble()};
                    if (csv.contains("Alpha")) layer["alpha"] = qBound(0.0, SceneGeom::unwrap(csv.value("Alpha")).toDouble(1.0), 1.0);
                    if (csv.contains("Bright")) layer["brightness"] = SceneGeom::unwrap(csv.value("Bright")).toDouble(1.0);
                }
            }
        }
        layer["effects"] = QVariantList();
        layer["scripts"] = QVariantList();
        layer["geom"] = QVariantMap{{"origin", QVariantList{0.0, 0.0, 0.0}}, {"scale", QVariantList{1.0, 1.0, 1.0}},
                                    {"angles", QVariantList{0.0, 0.0, 0.0}}, {"size", QVariantList{double(sz.width()), double(sz.height())}},
                                    {"fx", 0.5}, {"fy", 0.5}};
        return layer;
    }

    // Sahne geneli ayarlar (scene.json "general"): QML'deki sahne sonrası işlemler için.
    // Değerler kullanıcı özelliğine bağlı olabilir ({"user":..,"value":..}); kayıtlı değer kullanılır.
    QVariantMap resolveSceneGeneral(const QString &extractDir) {
        QVariantMap g;
        QFile f(findSceneJson(extractDir));
        if (!f.open(QIODevice::ReadOnly)) return g;
        const QJsonObject sceneObj = QJsonDocument::fromJson(f.readAll()).object();
        const QJsonObject gen = sceneObj.value("general").toObject();
        auto num = [&](const char *k, double def) {
            const QJsonValue v = SceneGeom::unwrap(gen.value(QLatin1String(k)));
            return v.isDouble() ? v.toDouble() : (v.isString() ? v.toString().toDouble() : def);
        };
        auto flag = [&](const char *k, bool def) {
            const QJsonValue v = SceneGeom::unwrap(gen.value(QLatin1String(k)));
            return v.isBool() ? v.toBool() : (v.isDouble() ? v.toDouble() != 0 : def);
        };
        auto color = [&](const char *k, const QVariantList &def) {
            const QJsonValue v = SceneGeom::unwrap(gen.value(QLatin1String(k)));
            const QStringList p = v.toString().split(' ', Qt::SkipEmptyParts);
            if (p.size() < 3) return def;
            return QVariantList{p[0].toDouble(), p[1].toDouble(), p[2].toDouble()};
        };
        const bool hdr = flag("hdr", false);
        g["bloom"] = flag("bloom", false);
        g["hdr"] = hdr;
        // HDR sahnelerde WE ayrı (hdr_downsample) bir bloom yolu kullanıyor; biz LDR çalıştığımız
        // için aynı zinciri HDR parametreleriyle çalıştırıyoruz [YAKLAŞIK].
        g["bloomStrength"] = hdr ? num("bloomhdrstrength", 2.0) : num("bloomstrength", 2.0);
        g["bloomThreshold"] = hdr ? qBound(0.0, num("bloomhdrthreshold", 1.0) * 0.65, 0.999) : num("bloomthreshold", 0.65);
        g["bloomTint"] = color("bloomtint", {1.0, 1.0, 1.0});
        // Script'li genel ayarlar (Bunk: bloomstrength = bas frekansa göre 0..2, engine.registerAudioBuffers):
        // QML bloom shader'ının özelliğine bağlanıp her karede WeSceneScripts ile güncellenir.
        {
            QVariantList gs;
            auto addGeneralScript = [&](const char *key, const char *target, const char *prop) {
                const QJsonValue v = gen.value(QLatin1String(key));
                if (!v.isObject() || !v.toObject().value("script").isString()) return;
                const QJsonObject vo = v.toObject();
                QVariantMap sp;
                const QJsonObject spo = vo.value("scriptproperties").toObject();
                for (auto it = spo.begin(); it != spo.end(); ++it) sp.insert(it.key(), SceneGeom::unwrap(it.value()).toVariant());
                gs << QVariantMap{{"target", target}, {"property", prop}, {"script", vo.value("script").toString()}, {"scriptProps", sp}};
            };
            addGeneralScript(hdr ? "bloomhdrstrength" : "bloomstrength", "bloom", "strength");
            if (!hdr) addGeneralScript("bloomthreshold", "bloom", "threshold");
            g["scripts"] = gs;
        }
        g["clearEnabled"] = flag("clearenabled", true);
        g["clearColor"] = color("clearcolor", {0.0, 0.0, 0.0});
        // WE: fare parallax'ı ancak sahne
        // JSON'unda cameraparallax DÜZ bir true ve cameraparallaxmouseinfluence DÜZ, 0 olmayan bir sayı
        // ise var (ham JSON tipine bakılıyor: kullanıcı ayarına bağlı {"user":..,"value":..} nesnesi ya da
        // eksik anahtar geçmez). Yalnız o zaman özellik paneline "Mouse parallax" kutusu eklenir ve
        // hareket bu kutuyla (varsayılan açık) açılır. Persica/Sealed/Windows 11/Angled Waves WE'de
        // fareyle kaymıyor; bizde kayıyordu.
        {
            const QJsonValue rawCp = gen.value(QLatin1String("cameraparallax"));
            const QJsonValue rawMi = gen.value(QLatin1String("cameraparallaxmouseinfluence"));
            g["cameraParallax"] = rawCp.isBool() && rawCp.toBool() && rawMi.isDouble() && rawMi.toDouble() != 0.0;
        }
        g["cameraParallaxAmount"] = num("cameraparallaxamount", 0.5);
        // Katman kaydırması sahne bayrağı 0x100'e (cameraparallax, kullanıcıya bağlıysa değeri)
        // ve ortografik izdüşüme bağlı; fare etkisi ayrıca yukarıdaki cameraParallax'a. P'nin dayanağı kamera
        // göz konumu (scene.json camera.eye).
        g["cameraParallaxLayers"] = SceneGeom::unwrap(gen.value(QLatin1String("cameraparallax"))).toBool();
        {
            double eye[3] = {0, 0, 0};
            SceneGeom::getVec(sceneObj.value("camera").toObject(), "eye", eye);
            g["cameraEye"] = QVariantList{eye[0], eye[1]};
        }
        g["cameraParallaxDelay"] = num("cameraparallaxdelay", 0.1);
        g["cameraParallaxMouseInfluence"] = num("cameraparallaxmouseinfluence", 0.5);   // WE varsayılanı 0.5
        // 3B model objeleri henüz çizilemiyor: bu sahnelerde QML clearcolor'ı çizmez, böylece
        // altta duran yedek preview görseli görünmeye devam eder.
        {
            QFile sf(findSceneJson(extractDir));
            bool has3d = false;
            int first3d = -1;
            if (sf.open(QIODevice::ReadOnly)) {
                int oi = -1;
                for (const QJsonValue &ov : QJsonDocument::fromJson(sf.readAll()).object().value("objects").toArray()) {
                    ++oi;
                    const QJsonObject o = ov.toObject();
                    if (o.value("model").isString() && !o.value("model").toString().isEmpty() && SceneGeom::getBool(o, "visible", true)) {
                        has3d = true;
                        first3d = oi;
                        break;
                    }
                }
            }
            g["hasUnsupported3D"] = has3d;
            // WE: transparentsorting / customsortorder yoksa objeler (perspektifte de) türünden bağımsız
            // scene.json sırasıyla çizilir. 3B modeller tek öğede çizildiği için ilk modelin sırasını alır.
            g["model3dOrder"] = first3d;
            // SceneScript getParent/getChildren/getTransformMatrix için obje hiyerarşisi (id, ebeveyn,
            // yerel dönüşüm). Katman olarak çizilmeyen ebeveynler (gruplar) de burada; script'ler onları
            // durağan değerleriyle görür.
            QVariantList objs;
            sf.seek(0);
            for (const QJsonValue &ov : QJsonDocument::fromJson(sf.readAll()).object().value("objects").toArray()) {
                const QJsonObject o = ov.toObject();
                const QJsonValue id = SceneGeom::unwrap(o.value("id")), par = SceneGeom::unwrap(o.value("parent"));
                if (!id.isDouble()) continue;
                double org[3] = {0, 0, 0}, sc[3] = {1, 1, 1}, an[3] = {0, 0, 0};
                SceneGeom::getVec(o, "origin", org); SceneGeom::getVec(o, "scale", sc); SceneGeom::getVec(o, "angles", an);
                // Özellik script'leri ve keyframe animasyonları: katman olarak çizilmeyen objelerde (gruplar)
                // WeSceneScripts bunları "sanal katman" üzerinde çalıştırır (WE'de her objenin script'i çalışır).
                QVariantList scripts, anims;
                for (const char *prop : {"visible", "origin", "scale", "angles", "alpha", "color"}) {
                    const QJsonValue pv = o.value(QLatin1String(prop));
                    if (!pv.isObject()) continue;
                    const QJsonObject po = pv.toObject();
                    if (po.value("script").isString()) {
                        QVariantMap sp;
                        const QJsonObject spo = po.value("scriptproperties").toObject();
                        for (auto it = spo.begin(); it != spo.end(); ++it) sp.insert(it.key(), SceneGeom::unwrap(it.value()).toVariant());
                        scripts << QVariantMap{{"property", QString(prop)}, {"script", po.value("script").toString()}, {"scriptProps", sp}};
                    } else if (po.value("animation").isObject() && QLatin1String(prop) != QLatin1String("visible")) {
                        anims << QVariantMap{{"property", QString(prop)}, {"data", po.toVariantMap()}};
                    }
                }
                QJsonValue vis = SceneGeom::unwrap(o.value("visible"));
                objs << QVariantMap{{"id", id.toDouble()}, {"parent", par.isDouble() ? par.toDouble() : -1.0},
                                    {"name", o.value("name").toString()}, {"visible", vis.isBool() ? vis.toBool() : true},
                                    {"origin", QVariantList{org[0], org[1], org[2]}}, {"scale", QVariantList{sc[0], sc[1], sc[2]}},
                                    {"angles", QVariantList{an[0], an[1], an[2]}}, {"scripts", scripts}, {"animations", anims},
                                    {"config", o.toVariantMap()}};
            }
            g["objects"] = objs;
            // Ses objeleri ("sound": [dosyalar]) — WE kuralı:
            // volume, mintime, maxtime, playbackmode (loop / random / single), startsilent. Çalma WallpaperOutput.qml'de.
            QVariantList sounds;
            sf.seek(0);
            for (const QJsonValue &ov : QJsonDocument::fromJson(sf.readAll()).object().value("objects").toArray()) {
                const QJsonObject o = ov.toObject();
                if (!o.value("sound").isArray()) continue;
                if (!SceneGeom::getBool(o, "visible", true)) continue;
                QVariantList files;
                for (const QJsonValue &fv : o.value("sound").toArray()) {
                    const QString rel = fv.toString();
                    if (rel.isEmpty()) continue;
                    QString path = extractDir + "/" + rel;
                    if (!QFileInfo::exists(path) && !weAssetsDir().isEmpty()) path = weAssetsDir() + "/" + rel;
                    if (QFileInfo::exists(path)) files << QUrl::fromLocalFile(path).toString();
                }
                if (files.isEmpty()) continue;
                const QString mode = SceneGeom::getString(o, "playbackmode", "loop");
                sounds << QVariantMap{{"files", files},
                                      {"volume", SceneGeom::getNumber(o, "volume", 1.0)},
                                      {"mintime", SceneGeom::getNumber(o, "mintime", 0.0)},
                                      {"maxtime", SceneGeom::getNumber(o, "maxtime", 0.0)},
                                      {"mode", mode == "random" ? 1 : mode == "single" ? 2 : 0},
                                      {"startsilent", SceneGeom::getBool(o, "startsilent", false)}};
            }
            g["sounds"] = sounds;
            if (has3d) std::cerr << "[SCENE] 3B model objeleri var (WeScene3D ile çizilir): " << extractDir.toStdString() << std::endl;
        }
        g["cameraShake"] = flag("camerashake", false);
        g["cameraShakeAmplitude"] = num("camerashakeamplitude", 0.5);
        g["cameraShakeRoughness"] = num("camerashakeroughness", 1.0);
        g["cameraShakeSpeed"] = num("camerashakespeed", 3.0);
        { const QJsonValue op = gen.value("orthogonalprojection"); g["ortho"] = !(op.isNull() || op.isUndefined()); }
        return g;
    }

    QVariantList resolveParticleSystems(const QString &extractDir) {
        QVariantList result;

        QFile sceneFile(findSceneJson(extractDir));
        if (!sceneFile.open(QIODevice::ReadOnly)) {
            std::cerr << "[PARTICLE-RESOLVE] scene.json açılamadı: " << extractDir.toStdString() << std::endl;
            return result;
        }
        const QJsonObject sceneObj = QJsonDocument::fromJson(sceneFile.readAll()).object();
        const QJsonObject ortho = sceneObj.value("general").toObject().value("orthogonalprojection").toObject();
        const QSizeF canvasSz = sceneCanvasSize(ortho, sceneObj.value("objects").toArray());
        double canvasW = canvasSz.width();
        double canvasH = canvasSz.height();

        QStringList roots{extractDir};
        if (!weAssetsDir().isEmpty()) roots << weAssetsDir();

        const QJsonArray objects = sceneObj.value("objects").toArray();
        const SceneGeom::World world(objects, canvasW, canvasH);
        int objIndex = -1;
        for (const QJsonValue &v : objects) {
            ++objIndex;
            const QJsonObject o = v.toObject();
            if (!SceneGeom::getBool(o, "visible", true)) continue;
            const QString particleRel = o.value("particle").toString();
            if (particleRel.isEmpty()) continue;

            const QMatrix4x4 m = world.matrix(o);
            QVariantList ml;
            for (int i = 0; i < 16; ++i) ml << double(m.constData()[i]);

            QVariantMap sys;
            sys["name"] = o.value("name").toString();
            sys["presetPath"] = particleRel;
            sys["roots"] = roots;
            sys["matrix"] = ml;
            sys["canvasW"] = canvasW;
            sys["canvasH"] = canvasH;
            // WE varsayılanları sahne ortografik (2B) mi perspektif (3B) mi diye seçer
            {
                const QJsonValue op = sceneObj.value("general").toObject().value("orthogonalprojection");
                sys["ortho"] = !(op.isNull() || op.isUndefined());
            }
            // instanceoverride değerleri de kullanıcı özelliğine bağlı olabilir ({"user":"count",..})
            {
                QVariantMap ov;
                const QJsonObject io = o.value("instanceoverride").toObject();
                for (auto it = io.begin(); it != io.end(); ++it) ov.insert(it.key(), SceneGeom::unwrap(it.value()).toVariant());
                sys["override"] = ov;
            }
            {
                QVariantMap up;
                const QJsonObject &props = SceneGeom::userProps();
                for (auto it = props.begin(); it != props.end(); ++it)
                    up.insert(it.key(), QVariantMap{{"value", it.value().toVariant()}});
                sys["userProps"] = up;
            }
            // project.json: .pkg'de paketin içinde değil workshop klasöründe durur
            sys["projectJson"] = QStringList{extractDir + "/project.json",
                                             m_workshopPath + "/" + QFileInfo(extractDir).fileName() + "/project.json"};
            sys["zOrder"] = objIndex;
            setParallax(sys, world, o, canvasW, canvasH);
            // Keyframe animasyonlu origin (ör. hareket eden yağmur): item her karede uygular
            {
                const QJsonValue ov = o.value("origin");
                if (ov.isObject() && ov.toObject().value("animation").isObject())
                    sys["originAnimation"] = ov.toObject().toVariantMap();
            }
            result.append(sys);
        }

        std::cerr << "[PARTICLE-RESOLVE] " << result.size() << " particle sistemi bulundu -> "
                   << extractDir.toStdString() << std::endl;
        return result;
    }

    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    QVariantList resolveShaderEffects(const QString &extractDir) {
        QVariantList result;

        QFile sceneFile(findSceneJson(extractDir));
        if (!sceneFile.open(QIODevice::ReadOnly)) {
            std::cerr << "[EFFECT-RESOLVE] scene.json açılamadı: " << extractDir.toStdString() << std::endl;
            return result;
        }
        const QJsonObject sceneObj = QJsonDocument::fromJson(sceneFile.readAll()).object();
        const QJsonArray objects = sceneObj.value("objects").toArray();

        const QJsonObject general = sceneObj.value("general").toObject();
        const QJsonObject ortho = general.value("orthogonalprojection").toObject();
        const QSizeF canvasSz = sceneCanvasSize(ortho, objects);
        double canvasW = canvasSz.width();
        double canvasH = canvasSz.height();
        const SceneGeom::World world(objects, canvasW, canvasH);

        auto readJson = [&](const QString &relPath, bool *ok) -> QJsonObject {
            QFile f(extractDir + "/" + relPath);
            if (!f.open(QIODevice::ReadOnly)) { *ok = false; return {}; }
            *ok = true;
            return QJsonDocument::fromJson(f.readAll()).object();
        };

        for (const QJsonValue &ov : objects) {
            const QJsonObject obj = ov.toObject();
            const QJsonArray effects = obj.value("effects").toArray();

            for (const QJsonValue &ev : effects) {
                const QJsonObject effInstance = ev.toObject();
                if (!SceneGeom::getBool(effInstance, "visible", true)) continue;

                const QString effectFileRel = effInstance.value("file").toString();
                if (effectFileRel.isEmpty()) continue;

                bool ok = false;
                const QJsonObject effectDef = readJson(effectFileRel, &ok);
                if (!ok) {
                    std::cerr << "[EFFECT-RESOLVE] effect.json açılamadı: " << effectFileRel.toStdString() << std::endl;
                    continue;
                }

                const QJsonArray defPasses = effectDef.value("passes").toArray();
                if (defPasses.size() != 1) {
                    
                    
                    std::cerr << "[EFFECT-RESOLVE] Atlandı (tek-pass değil, " << defPasses.size()
                               << " pass): " << effectFileRel.toStdString() << std::endl;
                    continue;
                }

                const QString materialRel = defPasses.first().toObject().value("material").toString();
                if (materialRel.isEmpty()) continue;

                const QJsonObject materialObj = readJson(materialRel, &ok);
                if (!ok) continue;
                const QJsonArray matPasses = materialObj.value("passes").toArray();
                if (matPasses.isEmpty()) continue;

                const QString shaderBaseName = matPasses.first().toObject().value("shader").toString();
                if (shaderBaseName.isEmpty()) continue;

                
                
                
                QJsonArray defaultTextures = matPasses.first().toObject().value("textures").toArray();
                const QJsonArray instanceTextures = effInstance.value("passes").toArray().isEmpty()
                    ? QJsonArray()
                    : effInstance.value("passes").toArray().first().toObject().value("textures").toArray();

                QStringList finalTextureNames; 
                const int texCount = qMax(defaultTextures.size(), instanceTextures.size());
                for (int i = 0; i < texCount; ++i) {
                    QString name;
                    if (i < instanceTextures.size() && !instanceTextures[i].isNull()) {
                        name = instanceTextures[i].toString();
                    } else if (i < defaultTextures.size() && !defaultTextures[i].isNull()) {
                        name = defaultTextures[i].toString();
                    }
                    finalTextureNames << name;
                }

                
                QFile vertFile(extractDir + "/shaders/" + shaderBaseName + ".vert");
                QFile fragFile(extractDir + "/shaders/" + shaderBaseName + ".frag");
                if (!vertFile.open(QIODevice::ReadOnly) || !fragFile.open(QIODevice::ReadOnly)) {
                    std::cerr << "[EFFECT-RESOLVE] shader kaynağı açılamadı: " << shaderBaseName.toStdString() << std::endl;
                    continue;
                }
                const QString vertSrc = QString::fromUtf8(vertFile.readAll());
                const QString fragSrc = QString::fromUtf8(fragFile.readAll());

                // Bkz. resolveSceneLayers'daki aynı düzeltme: JSON "textures" dizisi
                // "hidden":true sampler'ları (ör. framebuffer) İÇERMEZ; doğru eşleme
                // için shader kaynağındaki yorum satırlarını tarayıp gizli/combo/
                // varsayılan-doku bilgisini çıkarıyoruz.
                struct SamplerMeta { QString uniformName; QString materialKey; bool hidden; QString combo; QString defaultTex; };
                QList<SamplerMeta> samplerMetas;
                {
                    static const QRegularExpression re(
                        "uniform\\s+sampler2D\\s+(\\w+)\\s*;\\s*//\\s*(\\{[^\\r\\n]*\\})");
                    QRegularExpressionMatchIterator mit = re.globalMatch(fragSrc);
                    while (mit.hasNext()) {
                        const QRegularExpressionMatch m = mit.next();
                        SamplerMeta sm;
                        sm.uniformName = m.captured(1);
                        const QJsonObject commentObj = QJsonDocument::fromJson(m.captured(2).toUtf8()).object();
                        sm.materialKey = commentObj.value("material").toString();
                        sm.hidden = commentObj.value("hidden").toBool(false);
                        sm.combo = commentObj.value("combo").toString();
                        sm.defaultTex = commentObj.value("default").toString();
                        samplerMetas.append(sm);
                    }
                }
                QStringList visibleUniformOrder;
                for (const auto &sm : samplerMetas) if (!sm.hidden) visibleUniformOrder << sm.uniformName;
                QMap<QString, QString> defaultTexByUniform;
                for (const auto &sm : samplerMetas) defaultTexByUniform[sm.uniformName] = sm.defaultTex;

                // Sadece GERÇEK (json'dan gelen) override'ları taşır — combo tespiti
                // için kullanılır: shader'ın kendi "default" (ör. util/white)
                // yer tutucusu "gerçek bir doku verildi" sayılmamalı.
                QMap<QString, QString> textureNameByUniform;
                if (!samplerMetas.isEmpty()) {
                    // WE'nin "textures" dizisi SAMPLER YUVASINA göre sıralı: [null, "maske", null] ->
                    // g_Texture0 = boş (framebuffer), g_Texture1 = maske. Eskiden dizi sadece gizli olmayan
                    // sampler'lara sırayla dağıtılıyordu; gizli g_Texture0 atlandığı için her şey bir kayıyordu
                    // (maske gürültü yuvasına gidiyor, MASK kapalı kalıp efekt tüm katmana uygulanıyordu).
                    for (const QString &u : visibleUniformOrder) {
                        static const QRegularExpression slotRe(R"(^g_Texture(\d+)$)");
                        const QRegularExpressionMatch sm = slotRe.match(u);
                        if (!sm.hasMatch()) continue;
                        const int slot = sm.captured(1).toInt();
                        if (slot < finalTextureNames.size()) textureNameByUniform[u] = finalTextureNames[slot];
                    }
                }

                // Bağlama (binding) için kullanılan harita: override yoksa shader
                // kaynağının KENDİ beyan ettiği varsayılana (ör. "util/noflow")
                // düşer. Bunu yapmazsak, override verilmeyen sampler'lar (flow,
                // phase gibi) hiçbir dokuya bağlanmadan çöp GPU belleği örnekler.
                QMap<QString, QString> bindingTextureNameByUniform;
                if (!samplerMetas.isEmpty()) {
                    for (const QString &uniformName : visibleUniformOrder) {
                        QString name = textureNameByUniform.value(uniformName);
                        if (name.isEmpty()) name = defaultTexByUniform.value(uniformName);
                        bindingTextureNameByUniform[uniformName] = name;
                    }
                }

                QMap<QString, int> samplerCombos;
                for (const auto &sm : samplerMetas) {
                    if (sm.combo.isEmpty()) continue;
                    samplerCombos[sm.combo] = !textureNameByUniform.value(sm.uniformName).isEmpty() ? 1 : 0;
                }
                if (!samplerCombos.contains("MASK")) {
                    samplerCombos["MASK"] = (finalTextureNames.size() > 1 && !finalTextureNames[1].isEmpty()) ? 1 : 0;
                }
                const QJsonObject instPassForCombos = effInstance.value("passes").toArray().isEmpty()
                    ? QJsonObject() : effInstance.value("passes").toArray().first().toObject();
                const QMap<QString, int> combos = ShaderTranspiler::buildCombos(
                    vertSrc, fragSrc, samplerCombos,
                    matPasses.first().toObject().value("combos").toObject(),
                    instPassForCombos.value("combos").toObject());

                ShaderTranspiler::Result tr = ShaderTranspiler::transpile(vertSrc, fragSrc, combos, shaderIncludeDirs(extractDir));
                if (!tr.success) {
                    std::cerr << "[EFFECT-RESOLVE] transpile başarısız: " << shaderBaseName.toStdString() << std::endl;
                    continue;
                }

                QString qsbErr;
                const QString vertQsb = ShaderTranspiler::compileWithQsb(ShaderTranspiler::premultipliedIO(tr.vertGlsl), "vert", &qsbErr);
                if (vertQsb.isEmpty()) {
                    std::cerr << "[EFFECT-RESOLVE] vert qsb hatası (" << shaderBaseName.toStdString()
                               << "): " << qsbErr.toStdString() << std::endl;
                    continue;
                }
                const QString fragQsb = ShaderTranspiler::compileWithQsb(ShaderTranspiler::premultipliedIO(tr.fragGlsl), "frag", &qsbErr);
                if (fragQsb.isEmpty()) {
                    std::cerr << "[EFFECT-RESOLVE] frag qsb hatası (" << shaderBaseName.toStdString()
                               << "): " << qsbErr.toStdString() << std::endl;
                    continue;
                }

                
                
                
                QVariantList texturePaths;
QList<QSize> textureSizes;
for (int i = 0; i < tr.samplerNames.size(); ++i) {
    const QString uniformName = tr.samplerNames[i];
    QString texName = !samplerMetas.isEmpty()
        ? bindingTextureNameByUniform.value(uniformName)
        : (i < finalTextureNames.size() ? finalTextureNames[i] : QString());
    // Katmanın kendi görüntüsünün render hedefi: boş bırak, efektin "previous" bağlantısı kullanılsın
    if (texName.startsWith("_rt_imageLayerComposite", Qt::CaseInsensitive)) texName.clear();
    if (texName.isEmpty()) { 
        texturePaths << QString(); 
        textureSizes << QSize(); 
        continue; 
    }

    
    if (!texName.endsWith(".tex", Qt::CaseInsensitive)) {
        texName += ".tex";
    }

    
    QString texFilePath = extractDir + "/" + texName;

    
    if (!QFile::exists(texFilePath)) {
        QString alternativePath = extractDir + "/materials/" + texName;
        if (QFile::exists(alternativePath)) {
            texFilePath = alternativePath; 
        } else {
            
            alternativePath = extractDir + "/materials" + (texName.startsWith("/") ? "" : "/") + texName;
            if (QFile::exists(alternativePath)) texFilePath = alternativePath;
        }
    }

    
    if (!QFile::exists(texFilePath)) {
        const QString synth = synthesizeUtilTexture(texName);
        if (!synth.isEmpty()) {
            texturePaths << "file://" + synth;
            textureSizes << QImage(synth).size();
            continue;
        }
        std::cerr << "[EFFECT-RESOLVE] .tex bulunamadı: " << texFilePath.toStdString() << std::endl;
        texturePaths << QString();
        textureSizes << QSize();
        continue;
    }

    
    

                    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                              + "/bg_texture_cache_v5";
                    QDir().mkpath(cacheDir);
                    const QString cachedPng = cacheDir + "/" + texCacheName(texName, texFilePath) + ".png";
                    QSize sz;
                    if (!QFile::exists(cachedPng)) {
                        TexDecoder::Result r = TexDecoder::decode(texFilePath);
                        if (r.success) {
                            QDir().mkpath(QFileInfo(cachedPng).absolutePath());
                            saveTexturePng(r, cachedPng);
                            sz = r.image.size();
                        }
                    } else {
                        sz = QImage(cachedPng).size();
                    }
                    texturePaths << (QFile::exists(cachedPng) ? "file://" + cachedPng : QString());
                    textureSizes << sz;
                }

                
                

                
                
                
                
                
                
                
                
                
                QVariantMap uniformValues;
                for (auto it = tr.uniformDefaultByName.constBegin(); it != tr.uniformDefaultByName.constEnd(); ++it) {
                    if (tr.samplerNames.contains(it.key())) continue;
                    uniformValues[it.key()] = it.value();
                }
                const QJsonObject csv = effInstance.value("passes").toArray().isEmpty()
                    ? QJsonObject()
                    : effInstance.value("passes").toArray().first().toObject().value("constantshadervalues").toObject();
                for (auto it = csv.constBegin(); it != csv.constEnd(); ++it) {
                    const QString materialKey = it.key();
                    if (!tr.uniformNameByMaterialKey.contains(materialKey)) continue;
                    const QString uniformName = tr.uniformNameByMaterialKey[materialKey];
                    if (tr.samplerNames.contains(uniformName)) continue; 
                    uniformValues[uniformName] = shaderValueVariant(it.value());
                }

                
                
                
                
                
                QVariantMap uniformTypes;
                for (auto it = uniformValues.constBegin(); it != uniformValues.constEnd(); ++it) {
                    if (tr.uniformTypeByName.contains(it.key())) {
                        uniformTypes[it.key()] = tr.uniformTypeByName[it.key()];
                    }
                }

                
                
                
                
                
                
                
                
                
                for (int i = 0; i < tr.samplerNames.size() && i < textureSizes.size(); ++i) {
                    const QString resName = QString("g_Texture%1Resolution").arg(samplerSlot(tr.samplerNames[i], i));
                    if (!tr.uniformTypeByName.contains(resName)) continue; 
                    const QSize sz = textureSizes[i];
                    const double w = sz.width() > 0 ? sz.width() : 1024.0;
                    const double h = sz.height() > 0 ? sz.height() : 1024.0;
                    
                    
                    
                    
                    uniformValues[resName] = QString("%1 %2 %3 %4").arg(w).arg(h).arg(w).arg(h);
                    uniformTypes[resName] = "vec4";
                }

                QVariantMap effectOut;
                effectOut["vertQsb"] = "file://" + vertQsb;
                effectOut["fragQsb"] = "file://" + fragQsb;
                effectOut["textures"] = texturePaths;
                {
                    QVariantList texFlags;
                    for (const QVariant &tp : texturePaths) texFlags << pngTextureFlags(tp.toString());
                    effectOut["textureFlags"] = texFlags;
                }
                effectOut["uniformValues"] = uniformValues;
                effectOut["uniformTypes"] = uniformTypes;
                effectOut["samplerNames"] = tr.samplerNames;

                
                
                
                
                
                
                
                
                
                {
                    QVariantMap allTypes;
                    for (auto it = tr.uniformTypeByName.constBegin(); it != tr.uniformTypeByName.constEnd(); ++it) {
                        if (it.value() == "sampler2D") continue;
                        allTypes[it.key()] = it.value();
                    }
                    effectOut["allUniformTypes"] = allTypes;
                }

                
                
                
                
                
                
                {
                    const SceneGeom::Rect r = world.layerRect(obj);
                    effectOut["xFrac"] = r.xFrac; effectOut["yFrac"] = r.yFrac;
                    effectOut["wFrac"] = r.wFrac; effectOut["hFrac"] = r.hFrac;
                    effectOut["rotation"] = r.rotation;
                }

                result.append(effectOut);

                std::cerr << "[EFFECT-RESOLVE] Başarılı: " << shaderBaseName.toStdString()
                           << " (" << tr.samplerNames.size() << " sampler, "
                           << uniformValues.size() << " uniform)" << std::endl;
            }
        }

        return result;
    }

    // resolveWallpaperBackgroundPng ile AYNI mantık, ama TEK bir objeye (verilen
    // QJsonObject) uygulanır. Böylece her katman kendi görselini/videosunu
    // çözebilir; sadece sahnedeki ilk 'image' alanlı obje değil.
    // Wallpaper Engine'in "util/white", "util/noflow" gibi yerleşik yardımcı
    // dokuları her workshop paketinin İÇİNDE bulunmaz — bunlar orijinal WE
    // kurulumunun kendi ortak varlıklarıdır. Paket bunları içermiyorsa (çok
    // sık rastlanan bir durum), gerçek dosyayı aramak yerine görsel olarak
    // DOĞRU sonucu veren küçük bir sentetik doku üretip önbelleğe alıyoruz.
    // Boş dönerse çağıran taraf normal "bulunamadı" davranışına düşer.
    // Gerçek Wallpaper Engine kurulumunun assets klasörü (opsiyonel). Sırayla: WE_ASSETS_DIR
    // ortam değişkeni, sonra yaygın Steam yolları. Bulunamazsa boş döner.
    // Video dokusu (.tex içinde MP4/WEBM): dosyaya yazıp "VIDEO::" yolu döndürür.
    QString saveVideoTexture(const TexDecoder::Result &r, const QString &textureName) {
        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/bg_texture_cache_v5";
        QDir().mkpath(cacheDir);
        const QString out = cacheDir + "/vid_" + QString(textureName).replace('/', '_').replace('\\', '_') + r.videoExt;
        if (!QFile::exists(out)) {
            QFile f(out);
            if (!f.open(QIODevice::WriteOnly) || f.write(r.videoData) != r.videoData.size()) return QString();
        }
        return "VIDEO::" + out;
    }

    // #include arama yolları: önce pkg içindeki shaders/, sonra gerçek WE kurulumunun assets/shaders/.
    QStringList shaderIncludeDirs(const QString &extractDir) {
        QStringList dirs;
        dirs << extractDir + "/shaders";
        if (!weAssetsDir().isEmpty()) dirs << weAssetsDir() + "/shaders";
        return dirs;
    }

    QString weAssetsDir() {
        static QString cached;
        static bool done = false;
        if (done) return cached;
        done = true;
        QStringList cands;
        const QString env = qEnvironmentVariable("WE_ASSETS_DIR");
        if (!env.isEmpty()) cands << env;
        const QString home = QDir::homePath();
        cands << home + "/.local/share/Steam/steamapps/common/wallpaper_engine/assets"
              << home + "/.steam/steam/steamapps/common/wallpaper_engine/assets"
              << home + "/.steam/SteamApps/common/wallpaper_engine/assets"   // Arch steamcmd sarmalayıcısı
              << home + "/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/wallpaper_engine/assets";
        for (const QString &c : cands) {
            if (QDir(c).exists()) { cached = c; break; }
        }
        std::cerr << "[WE-ASSETS] " << (cached.isEmpty() ? "bulunamadı (WE_ASSETS_DIR ayarlanabilir)" : cached.toStdString()) << std::endl;
        return cached;
    }

    // "util/noise.tex" gibi yerleşik dokuyu WE assets içinden çözüp PNG önbelleğe alır.
    QString decodeFromWeAssets(const QString &rawTexName) {
        const QString dir = weAssetsDir();
        if (dir.isEmpty()) return QString();
        QString src = dir + "/materials/" + rawTexName;
        if (!QFile::exists(src)) src = dir + "/" + rawTexName;
        if (!QFile::exists(src)) return QString();
        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/bg_texture_cache_v5";
        QDir().mkpath(cacheDir);
        const QString png = cacheDir + "/we_asset_" + QString(rawTexName).replace('/', '_').replace('\\', '_') + ".png";
        if (QFile::exists(png)) return png;
        TexDecoder::Result r = TexDecoder::decode(src);
        if (!r.success || !saveTexturePng(r, png)) return QString();
        return png;
    }

    QString synthesizeUtilTexture(const QString &rawTexName) {
        const QString lower = rawTexName.toLower();

        // 1) Gerçek WE assets varsa onu kullan (en doğru sonuç).
        {
            const QString fromAssets = decodeFromWeAssets(rawTexName);
            if (!fromAssets.isEmpty()) return fromAssets;
        }

        QColor color;
        bool known = true;

        // 2) "noise": sabit tohumlu 256x256 rastgele doku (efektler hareket/bozulma için örnekler).
        if (lower.contains("noise")) {
            const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/bg_texture_cache_v5";
            QDir().mkpath(cacheDir);
            const QString noisePng = cacheDir + "/synth_noise_256.png";
            if (!QFile::exists(noisePng)) {
                QRandomGenerator rng(1234);
                QImage img(256, 256, QImage::Format_RGBA8888);
                for (int y = 0; y < 256; ++y) {
                    uchar *line = img.scanLine(y);
                    for (int x = 0; x < 256; ++x) {
                        line[x * 4 + 0] = uchar(rng.bounded(256));
                        line[x * 4 + 1] = uchar(rng.bounded(256));
                        line[x * 4 + 2] = uchar(rng.bounded(256));
                        line[x * 4 + 3] = 255;
                    }
                }
                img.save(noisePng, "PNG");
            }
            return QFile::exists(noisePng) ? noisePng : QString();
        }

        // 3) "_rt_..." çalışma zamanı render hedefleri dosya değildir: şeffaf yer tutucu.
        if (lower.contains("_rt_")) {
            color = QColor(0, 0, 0, 0);
        } else if (lower.contains("util/white") || lower.endsWith("/white") || lower == "white") {
            color = QColor(255, 255, 255);
        } else if (lower.contains("util/black") || lower.endsWith("/black") || lower == "black") {
            color = QColor(0, 0, 0);
        } else if (lower.contains("noflow")) {
            // Flow map'lerde (0.498, 0.498) "sıfır ofset" anlamına gelir.
            color = QColor(127, 127, 0);
        } else if (lower.contains("util/normal") || lower.contains("flatnormal")) {
            // Düz normal harita: (0, 0, 1) -> (128, 128, 255)
            color = QColor(128, 128, 255);
        } else if (lower.contains("util/grey") || lower.contains("util/gray")) {
            color = QColor(128, 128, 128);
        } else {
            known = false;
        }

        if (!known) return QString();

        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                  + "/bg_texture_cache_v5";
        QDir().mkpath(cacheDir);
        const QString synthPng = cacheDir + "/synth_" + QString(rawTexName).replace('/', '_').replace('\\', '_') + ".png";
        if (!QFile::exists(synthPng)) {
            QImage img(4, 4, QImage::Format_RGBA8888);
            img.fill(color);
            img.save(synthPng, "PNG");
        }
        return QFile::exists(synthPng) ? synthPng : QString();
    }

    // .tex içindeki TEXS sprite sheet kareleri: [u0, v0, u1, v1, süre(s)] (görüntüye göre normalize)
    static QVariantList readTexSpriteFrames(const QString &texPath, QSize imageSize) {
        QVariantList out;
        QFile f(texPath);
        if (!f.open(QIODevice::ReadOnly) || imageSize.isEmpty()) return out;
        const QByteArray d = f.readAll();
        const int pos = d.lastIndexOf("TEXS000");
        if (pos < 0 || pos + 13 > d.size()) return out;
        const int version = d.mid(pos + 4, 4).toInt();
        qint64 p = pos + 9;
        auto rdI = [&](qint32 &v) { if (p + 4 > d.size()) return false; memcpy(&v, d.constData() + p, 4); p += 4; return true; };
        auto rdF = [&](float &v) { if (p + 4 > d.size()) return false; memcpy(&v, d.constData() + p, 4); p += 4; return true; };
        qint32 count = 0;
        if (!rdI(count) || count <= 1 || count > 4096) return out;
        if (version >= 3) { qint32 gw, gh; rdI(gw); rdI(gh); }
        const float iw = float(imageSize.width()), ih = float(imageSize.height());
        for (int i = 0; i < count; ++i) {
            qint32 imageId; float ft, x, y, w, wy, hx, h;
            if (version <= 1) {
                qint32 xi, yi, wi, a, b, hi;
                if (!rdI(imageId) || !rdF(ft) || !rdI(xi) || !rdI(yi) || !rdI(wi) || !rdI(a) || !rdI(b) || !rdI(hi)) break;
                x = xi; y = yi; w = wi; h = hi;
            } else if (!rdI(imageId) || !rdF(ft) || !rdF(x) || !rdF(y) || !rdF(w) || !rdF(wy) || !rdF(hx) || !rdF(h)) break;
            if (w <= 0 || h <= 0) continue;
            out << QVariant(QVariantList{x / iw, y / ih, (x + w) / iw, (y + h) / ih, double(ft)});
        }
        return out;
    }

    QString resolveObjectImage(const QJsonObject &obj, const QString &extractDir, QString *texPathOut = nullptr) {
        const QString modelRelPath = obj.value("image").toString();
        if (modelRelPath.isEmpty()) return QString();

        // Yerleşik modeller (models/util/solidlayer.json vb.) pkg içinde yoktur: WE assets'ten oku.
        QString modelPath = extractDir + "/" + modelRelPath;
        if (!QFile::exists(modelPath) && !weAssetsDir().isEmpty() && QFile::exists(weAssetsDir() + "/" + modelRelPath))
            modelPath = weAssetsDir() + "/" + modelRelPath;
        QFile modelFile(modelPath);
        if (!modelFile.open(QIODevice::ReadOnly)) {
            std::cerr << "[LAYER-IMG] model dosyası açılamadı: " << modelRelPath.toStdString() << std::endl;
            return QString();
        }
        const QJsonObject modelObj = QJsonDocument::fromJson(modelFile.readAll()).object();
        const QString materialRelPath = modelObj.value("material").toString();
        if (materialRelPath.isEmpty()) return QString();

        QString materialPath = extractDir + "/" + materialRelPath;
        if (!QFile::exists(materialPath) && !weAssetsDir().isEmpty() && QFile::exists(weAssetsDir() + "/" + materialRelPath))
            materialPath = weAssetsDir() + "/" + materialRelPath;
        QFile materialFile(materialPath);
        if (!materialFile.open(QIODevice::ReadOnly)) return QString();
        const QJsonObject materialObj = QJsonDocument::fromJson(materialFile.readAll()).object();
        const QJsonArray passes = materialObj.value("passes").toArray();
        if (passes.isEmpty()) return QString();
        const QJsonArray textures = passes.first().toObject().value("textures").toArray();
        if (textures.isEmpty() || textures.first().toString().isEmpty()) return QString();
        const QString textureName = textures.first().toString();
        // "_rt_..." çalışma zamanı render hedefidir, dosya değildir (post-processing katmanları).
        if (textureName.startsWith("_rt_")) return QString();

        const QString materialDir = QFileInfo(materialPath).absolutePath();
        // WE doku adlarını HER ZAMAN materials/ köküne göre çözer (materyal dosyasının klasörüne göre değil).
        // Eskiden sadece materyal klasörüne bakılıyordu: workshop/<id>/x.tex gibi adlar iki kez ekleniyordu.
        QString texPath = materialDir + "/" + textureName + ".tex";
        if (!QFile::exists(texPath) && QFile::exists(extractDir + "/materials/" + textureName + ".tex"))
            texPath = extractDir + "/materials/" + textureName + ".tex";
        if (!QFile::exists(texPath)) {
            const QString fromAssets = decodeFromWeAssets(textureName + ".tex");
            if (!fromAssets.isEmpty()) return fromAssets;
        }

        if (!QFile::exists(texPath)) {
            for (const QString &videoExt : {".mp4", ".webm", ".m4v"}) {
                const QString videoPath = materialDir + "/" + textureName + videoExt;
                if (QFile::exists(videoPath)) return "VIDEO::" + videoPath;
            }
            std::cerr << "[LAYER-IMG] .tex bulunamadı: " << texPath.toStdString() << std::endl;
            return QString();
        }

        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                  + "/bg_texture_cache_v5";
        QDir().mkpath(cacheDir);
        if (texPathOut) *texPathOut = texPath;
        // Önbellek adı doku adı + kaynak dosyanın yolu/boyutu/zamanı: farklı wallpaper'lardaki aynı adlı
        // dokular (ör. "bg") eskiden birbirinin önbelleğini kullanıyordu.
        const QFileInfo texInfo(texPath);
        const QString texKey = QString::fromLatin1(QCryptographicHash::hash(
            (texInfo.absoluteFilePath() + QString::number(texInfo.size()) + QString::number(texInfo.lastModified().toSecsSinceEpoch())).toUtf8(),
            QCryptographicHash::Md5).toHex().left(10));
        const QString safeCacheName = QString(textureName).replace('/', '_') + "_" + texKey;
        const QString cachedPng = cacheDir + "/" + safeCacheName + ".png";
        if (QFile::exists(cachedPng)) return cachedPng;

        TexDecoder::Result r = TexDecoder::decode(texPath);
        if (!r.success) {
            std::cerr << "[LAYER-IMG] TexDecoder başarısız (" << texPath.toStdString()
                       << "): " << r.error.toStdString() << std::endl;
            return QString();
        }
        if (r.isVideo) return saveVideoTexture(r, textureName);
        if (!saveTexturePng(r, cachedPng)) return QString();
        return cachedPng;
    }

    // ------------------------------------------------------------------
    // YENİ: Sahnedeki HER objeyi kendi görseli + kendi efekt zinciriyle
    // birlikte, obje sırasına göre (alttan üste) bir katman listesi olarak
    // döndürür. Eski resolveShaderEffects() TÜM objelerin efektlerini tek bir
    // düz listede topluyordu; bu da çok objeli duvar kağıtlarında bir objenin
    // efektinin başka bir objenin çıktısını girdi olarak almasına (yanlış
    // efekt render edilmesine) ve ilk obje dışındaki objelerin görsellerinin
    // hiç çizilmemesine yol açıyordu. Bu fonksiyon her objeyi izole tutar;
    // tüketici taraf SceneLayerDelegate.qml'dir.
    // ------------------------------------------------------------------
    // ================== GEÇİCİ TEŞHİS ANAHTARI ==================
    // true yapılırsa TÜM wallpaper'larda TÜM efektler atlanır, sadece çıplak
    // katman görselleri gösterilir. "TV karıncalanması" sorununun gerçekten
    // shader efekt zincirinden mi (ShaderEffect/ShaderEffectSource) yoksa
    // daha temel bir yerden mi (görsel çözümleme/konumlandırma) geldiğini
    // izole etmek için. Test bitince false'a geri al.
    static const bool DEBUG_DISABLE_ALL_EFFECTS = false;
    // ==============================================================

    QVariantList resolveSceneLayers(const QString &extractDir) {
        QVariantList layers;

        QFile sceneFile(findSceneJson(extractDir));
        if (!sceneFile.open(QIODevice::ReadOnly)) {
            std::cerr << "[LAYER-RESOLVE] scene.json açılamadı: " << extractDir.toStdString() << std::endl;
            return layers;
        }
        const QJsonObject sceneObj = QJsonDocument::fromJson(sceneFile.readAll()).object();
        const QJsonArray objects = sceneObj.value("objects").toArray();
        bool sceneHasScripts = false;
        for (const QJsonValue &ov : objects)
            if (QJsonDocument(ov.toObject()).toJson(QJsonDocument::Compact).contains("\"script\":")) { sceneHasScripts = true; break; }
        bool sceneHas3D = false;
        for (const QJsonValue &ov : objects) {
            const QJsonObject o = ov.toObject();
            if (o.value("model").isString() && !o.value("model").toString().isEmpty() && SceneGeom::getBool(o, "visible", true)) { sceneHas3D = true; break; }
        }

        const QJsonObject general = sceneObj.value("general").toObject();
        const QJsonObject ortho = general.value("orthogonalprojection").toObject();
        const QSizeF canvasSz = sceneCanvasSize(ortho, objects);
        double canvasW = canvasSz.width();
        double canvasH = canvasSz.height();
        const SceneGeom::World world(objects, canvasW, canvasH);

        auto readJson = [&](const QString &relPath, bool *ok) -> QJsonObject {
            QFile f(extractDir + "/" + relPath);
            if (!f.open(QIODevice::ReadOnly)) { *ok = false; return {}; }
            *ok = true;
            return QJsonDocument::fromJson(f.readAll()).object();
        };

        // TEK bir JSON pass'ı (bir "materials/effects/....json" dosyası + o pass'a ait
        // instance override'ları) tam bir "shader effect" tanımına (transpile + qsb +
        // doku/uniform çözümü) dönüştürür. Hem tek-pass efektler HEM DE çok-pass
        // efektlerin (blur/godrays/shine gibi) HER BİR alt pass'ı için kullanılıyor —
        // eskiden bu kod sadece tek-pass durumuna özel, döngü içine gömülüydü.
        // Döndürülen QVariantMap boşsa, o pass çözülemedi demektir (çağıran atlar).
        auto resolveMaterialPass = [&](const QString &materialRel,
                                        const QJsonObject &instancePassObj,
                                        const QSize &ownImageSize,
                                        const QString &objName,
                                        bool copyBg,
                                        const QString &logPrefix) -> QVariantMap {
            QVariantMap effectOut;
            if (materialRel.isEmpty()) return effectOut;

            bool ok = false;
            const QJsonObject materialObj = readJson(materialRel, &ok);
            if (!ok) return effectOut;
            const QJsonArray matPasses = materialObj.value("passes").toArray();
            if (matPasses.isEmpty()) return effectOut;
            const QJsonObject matPass0 = matPasses.first().toObject();

            const QString shaderBaseName = matPass0.value("shader").toString();
            if (shaderBaseName.isEmpty()) return effectOut;

            QJsonArray defaultTextures = matPass0.value("textures").toArray();
            const QJsonArray instanceTextures = instancePassObj.value("textures").toArray();

            QStringList finalTextureNames;
            const int texCount = qMax(defaultTextures.size(), instanceTextures.size());
            for (int i = 0; i < texCount; ++i) {
                QString name;
                if (i < instanceTextures.size() && !instanceTextures[i].isNull()) {
                    name = instanceTextures[i].toString();
                } else if (i < defaultTextures.size() && !defaultTextures[i].isNull()) {
                    name = defaultTextures[i].toString();
                }
                finalTextureNames << name;
            }

            // Shader sahnede yoksa WE'nin yerleşik shader'ı (assets/shaders, ör. "flag")
            QString shaderDir = extractDir + "/shaders/";
            if (!QFile::exists(shaderDir + shaderBaseName + ".frag") && !weAssetsDir().isEmpty()
                && QFile::exists(weAssetsDir() + "/shaders/" + shaderBaseName + ".frag"))
                shaderDir = weAssetsDir() + "/shaders/";
            QFile vertFile(shaderDir + shaderBaseName + ".vert");
            QFile fragFile(shaderDir + shaderBaseName + ".frag");
            if (!vertFile.open(QIODevice::ReadOnly) || !fragFile.open(QIODevice::ReadOnly)) {
                std::cerr << logPrefix.toStdString() << " shader kaynağı açılamadı: " << shaderBaseName.toStdString() << std::endl;
                return effectOut;
            }
            const QString vertSrc = QString::fromUtf8(vertFile.readAll());
            const QString fragSrc = QString::fromUtf8(fragFile.readAll());

            struct SamplerMeta { QString uniformName; QString materialKey; bool hidden; QString combo; QString defaultTex; };
            QList<SamplerMeta> samplerMetas;
            {
                static const QRegularExpression re(
                    "uniform\\s+sampler2D\\s+(\\w+)\\s*;\\s*//\\s*(\\{[^\\r\\n]*\\})");
                QRegularExpressionMatchIterator mit = re.globalMatch(fragSrc);
                while (mit.hasNext()) {
                    const QRegularExpressionMatch m = mit.next();
                    SamplerMeta sm;
                    sm.uniformName = m.captured(1);
                    const QJsonObject commentObj = QJsonDocument::fromJson(m.captured(2).toUtf8()).object();
                    sm.materialKey = commentObj.value("material").toString();
                    sm.hidden = commentObj.value("hidden").toBool(false);
                    sm.combo = commentObj.value("combo").toString();
                    sm.defaultTex = commentObj.value("default").toString();
                    samplerMetas.append(sm);
                }
            }

            QStringList visibleUniformOrder;
            for (const auto &sm : samplerMetas) {
                if (!sm.hidden) visibleUniformOrder << sm.uniformName;
            }
            QMap<QString, QString> defaultTexByUniform;
            for (const auto &sm : samplerMetas) defaultTexByUniform[sm.uniformName] = sm.defaultTex;

            QMap<QString, QString> textureNameByUniform;
            if (!samplerMetas.isEmpty()) {
                // WE'nin "textures" dizisi SAMPLER YUVASINA göre sıralı: [null, "maske", null] ->
                // g_Texture0 = boş (framebuffer), g_Texture1 = maske. Eskiden dizi sadece gizli olmayan
                // sampler'lara sırayla dağıtılıyordu; gizli g_Texture0 atlandığı için her şey bir kayıyordu
                // (maske gürültü yuvasına gidiyor, MASK kapalı kalıp efekt tüm katmana uygulanıyordu).
                for (const QString &u : visibleUniformOrder) {
                    static const QRegularExpression slotRe(R"(^g_Texture(\d+)$)");
                    const QRegularExpressionMatch sm = slotRe.match(u);
                    if (!sm.hasMatch()) continue;
                    const int slot = sm.captured(1).toInt();
                    if (slot < finalTextureNames.size()) textureNameByUniform[u] = finalTextureNames[slot];
                }
            }

            QMap<QString, QString> bindingTextureNameByUniform;
            if (!samplerMetas.isEmpty()) {
                for (const QString &uniformName : visibleUniformOrder) {
                    QString name = textureNameByUniform.value(uniformName);
                    if (name.isEmpty()) name = defaultTexByUniform.value(uniformName);
                    bindingTextureNameByUniform[uniformName] = name;
                }
            }

            // Combo öncelik sırası için bkz. ShaderTranspiler::buildCombos().
            QMap<QString, int> samplerCombos;
            for (const auto &sm : samplerMetas) {
                if (sm.combo.isEmpty()) continue;
                samplerCombos[sm.combo] = !textureNameByUniform.value(sm.uniformName).isEmpty() ? 1 : 0;
            }
            if (!samplerCombos.contains("MASK")) {
                samplerCombos["MASK"] = (finalTextureNames.size() > 1 && !finalTextureNames[1].isEmpty()) ? 1 : 0;
            }
            // Materyal JSON'unun "combos"u (ör. blur_gaussian_y.json'daki "VERTICAL":1) ve
            // sahne instance'ındaki "combos" (kullanıcının editörde seçtiği değerler).
            const QMap<QString, int> combos = ShaderTranspiler::buildCombos(
                vertSrc, fragSrc, samplerCombos,
                matPass0.value("combos").toObject(),
                instancePassObj.value("combos").toObject());

            ShaderTranspiler::Result tr = ShaderTranspiler::transpile(vertSrc, fragSrc, combos, shaderIncludeDirs(extractDir));
            if (!tr.success) {
                std::cerr << logPrefix.toStdString() << " transpile başarısız: " << shaderBaseName.toStdString() << std::endl;
                return effectOut;
            }
            {
                // Çok-pass efektte pass/bind "conditions" bu değerlere göre seçilir
                QVariantMap cm;
                for (auto it = combos.constBegin(); it != combos.constEnd(); ++it) cm.insert(it.key(), it.value());
                effectOut["combos"] = cm;
            }

            QString qsbErr;
            const QString vertQsb = ShaderTranspiler::compileWithQsb(ShaderTranspiler::premultipliedIO(tr.vertGlsl), "vert", &qsbErr);
            if (vertQsb.isEmpty()) {
                std::cerr << logPrefix.toStdString() << " vert qsb hatası (" << shaderBaseName.toStdString()
                           << "): " << qsbErr.toStdString() << std::endl;
                return effectOut;
            }
            const QString fragQsb = ShaderTranspiler::compileWithQsb(ShaderTranspiler::premultipliedIO(tr.fragGlsl), "frag", &qsbErr);
            if (fragQsb.isEmpty()) {
                std::cerr << logPrefix.toStdString() << " frag qsb hatası (" << shaderBaseName.toStdString()
                           << "): " << qsbErr.toStdString() << std::endl;
                return effectOut;
            }

            QVariantList texturePaths;
            QList<QSize> textureSizes;
            for (int i = 0; i < tr.samplerNames.size(); ++i) {
                const QString uniformName = tr.samplerNames[i];
                QString texName = !samplerMetas.isEmpty()
                    ? bindingTextureNameByUniform.value(uniformName)
                    : (i < finalTextureNames.size() ? finalTextureNames[i] : QString());

                // "_rt_imageLayerComposite_<id>_a": katmanın efektlerden önceki görüntüsü (WE render hedefi).
                // Dosya değil; boş bırakılınca efektin "bind" listesindeki bağlantı (previous) kullanılır.
                // Eskiden şeffaf yer tutucu konuyordu: Momo's Space Cafe'de godrays combine katmanın kendisi
                // yerine boş dokuyla birleşiyor, arka plan kaybolup gökyüzü mor görünüyordu.
                if (texName.startsWith("_rt_imageLayerComposite", Qt::CaseInsensitive)) texName.clear();
                if (texName.isEmpty()) { texturePaths << QString(); textureSizes << QSize(); continue; }
                if (!texName.endsWith(".tex", Qt::CaseInsensitive)) texName += ".tex";

                QString texFilePath = extractDir + "/" + texName;
                if (!QFile::exists(texFilePath)) {
                    QString alternativePath = extractDir + "/materials/" + texName;
                    if (QFile::exists(alternativePath)) {
                        texFilePath = alternativePath;
                    } else {
                        alternativePath = extractDir + "/materials" + (texName.startsWith("/") ? "" : "/") + texName;
                        if (QFile::exists(alternativePath)) texFilePath = alternativePath;
                    }
                }
                if (!QFile::exists(texFilePath)) {
                    const QString synth = synthesizeUtilTexture(texName);
                    if (!synth.isEmpty()) {
                        texturePaths << "file://" + synth;
                        textureSizes << QImage(synth).size();
                        continue;
                    }
                    std::cerr << logPrefix.toStdString() << " .tex bulunamadı: " << texFilePath.toStdString() << std::endl;
                    texturePaths << QString();
                    textureSizes << QSize();
                    continue;
                }

                const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                          + "/bg_texture_cache_v5";
                QDir().mkpath(cacheDir);
                const QString cachedPng = cacheDir + "/" + texCacheName(texName, texFilePath) + ".png";
                QSize sz;
                if (!QFile::exists(cachedPng)) {
                    TexDecoder::Result r = TexDecoder::decode(texFilePath);
                    if (r.success) {
                        QDir().mkpath(QFileInfo(cachedPng).absolutePath());
                        saveTexturePng(r, cachedPng);
                        sz = r.image.size();
                    }
                } else {
                    sz = QImage(cachedPng).size();
                }
                texturePaths << (QFile::exists(cachedPng) ? "file://" + cachedPng : QString());
                textureSizes << sz;
            }

            QVariantMap uniformValues;
            for (auto it = tr.uniformDefaultByName.constBegin(); it != tr.uniformDefaultByName.constEnd(); ++it) {
                if (tr.samplerNames.contains(it.key())) continue;
                uniformValues[it.key()] = it.value();
            }
            QVariantList scriptedUniforms;
            // Materyalin kendi sabit değerleri temel; sahnedeki instance değerleri üstüne yazılır
            // (katman materyalinde instance yok: Deep Space'in Speed0..2'si hiç uygulanmıyordu)
            QJsonObject csv = matPass0.value("constantshadervalues").toObject();
            {
                const QJsonObject inst = instancePassObj.value("constantshadervalues").toObject();
                for (auto it = inst.constBegin(); it != inst.constEnd(); ++it) csv[it.key()] = it.value();
            }
            for (auto it = csv.constBegin(); it != csv.constEnd(); ++it) {
                const QString materialKey = it.key();
                if (!tr.uniformNameByMaterialKey.contains(materialKey)) continue;
                const QString uniformName = tr.uniformNameByMaterialKey[materialKey];
                if (tr.samplerNames.contains(uniformName)) continue;
                uniformValues[uniformName] = shaderValueVariant(it.value());
                // Script'e / keyframe'e bağlı efekt değeri (ör. gökkuşağı renk döngüsü): QML efekt
                // öğesi oluşunca WeSceneScripts her karede günceller
                if (it.value().isObject()) {
                    const QJsonObject vo = it.value().toObject();
                    QVariantMap sd{{"uniform", uniformName}, {"type", tr.uniformTypeByName.value(uniformName)}};
                    if (vo.value("script").isString()) {
                        QVariantMap sp;
                        const QJsonObject spo = vo.value("scriptproperties").toObject();
                        for (auto si = spo.begin(); si != spo.end(); ++si) sp.insert(si.key(), SceneGeom::unwrap(si.value()).toVariant());
                        sd["script"] = vo.value("script").toString();
                        sd["scriptProps"] = sp;
                        scriptedUniforms << sd;
                    } else if (vo.value("animation").isObject()) {
                        sd["animation"] = vo.toVariantMap();
                        scriptedUniforms << sd;
                    }
                }
            }

            // usershadervalues: {"<kullanıcı özelliği>": "<materyal anahtarı>"} (Eagle Flag: flagcolor1 -> color2).
            // Değer project.json general.properties'ten (kullanıcının seçimi) gelir.
            for (const QJsonObject &usv : {matPass0.value("usershadervalues").toObject(),
                                           instancePassObj.value("usershadervalues").toObject()}) {
                const QJsonObject &props = SceneGeom::userProps();
                for (auto it = usv.constBegin(); it != usv.constEnd(); ++it) {
                    const QString materialKey = it.value().toString();
                    if (!props.contains(it.key()) || !tr.uniformNameByMaterialKey.contains(materialKey)) continue;
                    const QString uniformName = tr.uniformNameByMaterialKey[materialKey];
                    if (tr.samplerNames.contains(uniformName)) continue;
                    uniformValues[uniformName] = shaderValueVariant(props.value(it.key()));
                }
            }

            QVariantMap uniformTypes;
            for (auto it = uniformValues.constBegin(); it != uniformValues.constEnd(); ++it) {
                if (tr.uniformTypeByName.contains(it.key())) {
                    uniformTypes[it.key()] = tr.uniformTypeByName[it.key()];
                }
            }

            for (int i = 0; i < tr.samplerNames.size() && i < textureSizes.size(); ++i) {
                const QString resName = QString("g_Texture%1Resolution").arg(samplerSlot(tr.samplerNames[i], i));
                if (!tr.uniformTypeByName.contains(resName)) continue;
                const QSize sz = textureSizes[i];
                // Dosyaya bağlı doku: kendi boyutu (TexDecoder zaten gerçek görüntü boyutuna
                // kırpıyor, yani pad yok -> xy == zw). Dosyasız (framebuffer/previous) sampler:
                // katmanın kendi görsel boyutu. Eskiden .xy HER ZAMAN katman boyutuydu; bu,
                // maske/normal map UV düzeltmelerini (.zw/.xy) bozuyordu.
                const double tw = sz.width() > 0 ? sz.width() : ownImageSize.width();
                const double th = sz.height() > 0 ? sz.height() : ownImageSize.height();
                uniformValues[resName] = QString("%1 %2 %3 %4").arg(tw).arg(th).arg(tw).arg(th);
                uniformTypes[resName] = "vec4";
                if (qEnvironmentVariable("WE_DEBUG_FX") == objName)
                    std::cerr << "[FX-DEBUG] " << objName.toStdString() << " " << resName.toStdString() << " = "
                              << uniformValues[resName].toString().toStdString() << std::endl;
            }

            effectOut["vertQsb"] = "file://" + vertQsb;
            effectOut["fragQsb"] = "file://" + fragQsb;
            effectOut["textures"] = texturePaths;
                {
                    QVariantList texFlags;
                    for (const QVariant &tp : texturePaths) texFlags << pngTextureFlags(tp.toString());
                    effectOut["textureFlags"] = texFlags;
                }
            effectOut["uniformValues"] = uniformValues;
            {
                // SceneScript IMaterial: materyal anahtarı (ör. "channelMask", "color") → shader uniform'u
                QVariantMap mk;
                for (auto it = tr.uniformNameByMaterialKey.constBegin(); it != tr.uniformNameByMaterialKey.constEnd(); ++it)
                    if (!tr.samplerNames.contains(it.value())) mk[it.key()] = it.value();
                effectOut["materialKeys"] = mk;
            }
            effectOut["scriptedUniforms"] = scriptedUniforms;
            effectOut["uniformTypes"] = uniformTypes;
            effectOut["samplerNames"] = tr.samplerNames;
            {
                QVariantMap allTypes;
                for (auto it = tr.uniformTypeByName.constBegin(); it != tr.uniformTypeByName.constEnd(); ++it) {
                    if (it.value() == "sampler2D") continue;
                    allTypes[it.key()] = it.value();
                }
                effectOut["allUniformTypes"] = allTypes;
            }

            std::cerr << logPrefix.toStdString() << " Obje '" << objName.toStdString()
                       << "' -> efekt eklendi: " << shaderBaseName.toStdString()
                       << " (" << tr.samplerNames.size() << " sampler, copybg="
                       << (copyBg ? "evet" : "hayır") << ")" << std::endl;

            return effectOut;
        };

        int layerObjIndex = -1;
        for (const QJsonValue &ov : objects) {
            ++layerObjIndex;
            QJsonObject obj = ov.toObject();
            // Şekil katmanı ("shape": "quad", WE 2.x; ör. Light shafts hazır ayarı): görseli yok,
            // efektleri için bir tuval. Şeffaf düz katman olarak ele alınır (efektler DIRECTDRAW
            // ile kendi içeriklerini çiziyor). Boyutu yoksa canvas boyutu.
            const bool isShape = !obj.contains("image") && obj.value("shape").isString();
            if (isShape) {
                obj["image"] = "models/util/solidlayer.json";
                if (!obj.contains("size")) obj["size"] = QString("%1 %2").arg(canvasW).arg(canvasH);
            }

            // Özelliklere bağlı SceneScript'ler (we_scenescript.cpp çalıştırır)
            QVariantList objScripts;
            for (const char *prop : {"visible", "origin", "scale", "angles", "alpha", "color", "text"}) {
                const QJsonValue pv = obj.value(QLatin1String(prop));
                if (!pv.isObject() || !pv.toObject().value("script").isString()) continue;
                QVariantMap sp;
                const QJsonObject spo = pv.toObject().value("scriptproperties").toObject();
                for (auto it = spo.begin(); it != spo.end(); ++it) sp.insert(it.key(), SceneGeom::unwrap(it.value()).toVariant());
                objScripts << QVariantMap{{"property", QString(prop)}, {"script", pv.toObject().value("script").toString()},
                                          {"scriptProps", sp}};
            }
            // Keyframe animasyonlu özellikler (we_keyframes.h)
            QVariantList objAnims;
            for (const char *prop : {"origin", "scale", "angles", "alpha", "color"}) {
                const QJsonValue pv = obj.value(QLatin1String(prop));
                if (pv.isObject() && pv.toObject().value("animation").isObject())
                    objAnims << QVariantMap{{"property", QString(prop)}, {"data", pv.toObject().toVariantMap()}};
            }
            // Görünürlüğü script'e bağlı objeler atlanmaz: script init()'te kendini gizleyip yerine
            // çubuklar/kopyalar oluşturabilir (ses görselleştiricileri). init() gizliyorsa
            // başlangıçta gizli çizilir ki script çalışmazsa da ekranda boş şablon görünmesin.
            bool scriptHidden = false;
            {
                const QJsonValue vv = obj.value("visible");
                const bool visScripted = vv.isObject() && vv.toObject().value("script").isString();
                if (visScripted) {
                    const QJsonValue stored = SceneGeom::unwrap(vv);
                    // WE: kayıtlı değer false ise obje gizli başlar ama script'leri (diğer özelliklerinkiler de)
                    // çalışır; script onu gösterebilir ya da shared üzerinden başka katmanlara veri sağlar
                    // (Katana Girl'ün medya paneli "Holder": renk script'i shared.miPrimaryColor'ı kurar).
                    scriptHidden = (stored.isBool() && !stored.toBool())
                                   || SceneGeom::initHidesLayer(vv.toObject().value("script").toString());
                } else if (!SceneGeom::getBool(obj, "visible", true)) {
                    // Görünmez obje: script'li sahnelerde script onu sonradan gösterebilir
                    // (ör. dino_run'ın zıplama karesi) -> gizli olarak eklenir; yoksa atlanır.
                    if (!sceneHasScripts) continue;
                    scriptHidden = true;
                }
                // WE: görünürlük ebeveynden miras alınır; gizli atanın çocukları çizilmez. Script'li sahnelerde
                // katman yine eklenir (ata script'le görünür olabilir; WeSceneScripts scriptParentHidden'ı yönetir).
                bool ancScripted = false;
                if (world.ancestorHidden(obj, &ancScripted) && !sceneHasScripts && !ancScripted) continue;
            }
            // Script'lerin katmanı hareket ettirebilmesi için ham (yerel) geometri
            auto layerGeom = [&](double w, double h) {
                // origin yoksa: ebeveynsiz obje canvas merkezinde, ebeveynli obje ebeveyninin (0,0,0) noktasında
                // (SceneGeom::World::matrix ile aynı kural; Game of Life'ın origin'siz RedBtn'i canvas merkezi
                // kadar kayıp ekran dışında kalıyordu)
                const bool hasPar = SceneGeom::unwrap(obj.value("parent")).isDouble();
                double o[3] = {hasPar ? 0.0 : canvasW / 2, hasPar ? 0.0 : canvasH / 2, 0}, sc[3] = {1, 1, 1}, an[3] = {0, 0, 0}, sz[3] = {w, h, 0};
                SceneGeom::getVec(obj, "origin", o);
                SceneGeom::getVec(obj, "scale", sc);
                SceneGeom::getVec(obj, "angles", an);
                if (SceneGeom::getVec(obj, "size", sz) && (sz[0] <= 0 || sz[1] <= 0)) { sz[0] = w; sz[1] = h; }
                double fx = 0.5, fy = 0.5;
                SceneGeom::alignFactors(SceneGeom::getString(obj, "alignment", "center"), fx, fy);
                const QJsonValue oid = SceneGeom::unwrap(obj.value("id"));
                // Ebeveynin dünya matrisi (2B afin: a b c d tx ty; WE uzayı, y yukarı): script yerel origin/scale/
                // angles yazınca katman ebeveyne göre yerleşsin (Katana Girl'ün medya paneli sola kayıyordu).
                QVariantList pw;
                QMatrix4x4 pm;
                if (world.parentMatrix(obj, pm))
                    pw = {double(pm(0, 0)), double(pm(1, 0)), double(pm(0, 1)), double(pm(1, 1)), double(pm(0, 3)), double(pm(1, 3))};
                return QVariantMap{{"objId", oid.isDouble() ? oid.toDouble() : -1.0}, {"parentWorld", pw},
                                   {"origin", QVariantList{o[0], o[1], o[2]}}, {"scale", QVariantList{sc[0], sc[1], sc[2]}},
                                   {"angles", QVariantList{an[0], an[1], an[2]}}, {"size", QVariantList{sz[0], sz[1]}},
                                   {"fx", fx}, {"fy", fy}, {"canvasW", canvasW}, {"canvasH", canvasH}};
            };

            // --- METİN objeleri ---
            // DOĞRULANDI (koddan): fabrikada "text" anahtarı olan obje (tipine bakılmadan) metin
            // objesi olur ve image/particle'dan sonra gelir. Metin içeriği çoğu sahnede script'le
            // (saat, tarih) güncellenir; SceneScript çalışmadığı için "value" alanı gösterilir.
            // DOĞRULANMADI: pointsize'ın piksel mi punto mu olduğu (şimdilik piksel sayılıyor).
            if (obj.contains("text") && !obj.value("text").isNull()
                && !(obj.value("image").isString() && !obj.value("image").toString().isEmpty())) {
                QVariantMap tl;
                tl["name"] = obj.value("name").toString();
                tl["isText"] = true;
                tl["isVideo"] = false;
                tl["imagePath"] = QString();
                tl["text"] = SceneGeom::getString(obj, "text");
                if (obj.value("text").isObject()) {
                    const QJsonObject textObj = obj.value("text").toObject();
                    // Metin script'i artık WeSceneScripts'te (layerData.scripts) çalışıyor; eski tek
                    // başına değerlendirici (evalTextScript) kullanılmıyor.
                    QVariantMap sp;
                    const QJsonObject spo = textObj.value("scriptproperties").toObject();
                    for (auto it = spo.begin(); it != spo.end(); ++it)
                        sp[it.key()] = SceneGeom::unwrap(it.value()).toVariant();
                    tl["scriptProps"] = sp;
                }
                tl["colorHex"] = SceneGeom::colorHex(obj, "color");
                tl["alpha"] = qBound(0.0, SceneGeom::getNumber(obj, "alpha", 1.0), 1.0);
                // DOĞRULANDI (veri): WE metni 300 DPI'da çiziyor: piksel = pointsize × 300/72. Kaydedilen
                // kutu boyutu (size) = metin + 2×padding ile birebir uyuyor (Porsche saati: 96pt -> 400px,
                // "12:34" 996×482 + 2×32 = 1060×546, sahnede 1057×544). Üstüne objenin ölçeği uygulanır.
                {
                    const QMatrix4x4 wm = world.matrix(obj);
                    const double sy = wm.column(1).toVector3D().length();
                    const double ptPx = SceneGeom::getNumber(obj, "pointsize", 32.0) * 300.0 / 72.0;
                    tl["pointFrac"] = ptPx * sy / canvasH;
                    // Eşit olmayan ölçek (Bunk saati 0.85 × 1.0): WE metin dörtgenini ölçekliyor, glifler
                    // yatayda sıkışıyor. Font boyutu dikey ölçekten; yatay oran ayrıca uygulanır.
                    const double sxT = wm.column(0).toVector3D().length();
                    tl["textScaleX"] = sy > 1e-9 ? sxT / sy : 1.0;
                    tl["paddingFrac"] = SceneGeom::getNumber(obj, "padding", 0.0) * sy / canvasH;
                }
                tl["halign"] = SceneGeom::getString(obj, "horizontalalign", "center");
                tl["valign"] = SceneGeom::getString(obj, "verticalalign", "center");
                // WE metin düzeni:
                //   limitwidth → maxwidth (int'e kesilir) genişlikte son boşluktan kaydırma; limitrows → maxrows satır,
                //   limituseellipsis → son satır sondaki boşluklar atılıp "…" ile kesilir; blockalign → kaydırılan satırlar
                //   iki yana yaslanır; opaquebackground → kutu backgroundcolor ile doldurulur (alfa = obje alfası).
                {
                    const double sy = world.matrix(obj).column(1).toVector3D().length();
                    tl["limitWidth"] = SceneGeom::getBool(obj, "limitwidth", false);
                    tl["maxWidthFrac"] = double(int(SceneGeom::getNumber(obj, "maxwidth", 500.0))) * sy / canvasH;
                    tl["limitRows"] = SceneGeom::getBool(obj, "limitrows", false);
                    tl["maxRows"] = qMax(1, int(SceneGeom::getNumber(obj, "maxrows", 1.0)));
                    tl["ellipsis"] = SceneGeom::getBool(obj, "limituseellipsis", false);
                    tl["blockAlign"] = SceneGeom::getBool(obj, "blockalign", false);
                    tl["opaqueBackground"] = SceneGeom::getBool(obj, "opaquebackground", false);
                    tl["backgroundHex"] = SceneGeom::colorHex(obj, "backgroundcolor", QStringLiteral("#000000"));
                }
                const QString fontRel = SceneGeom::getString(obj, "font");
                if (fontRel.startsWith("systemfont_")) {
                    tl["fontFamily"] = fontRel.mid(11);
                } else if (!fontRel.isEmpty() && QFileInfo::exists(extractDir + "/" + fontRel)) {
                    tl["fontFile"] = "file://" + extractDir + "/" + fontRel;
                } else if (!fontRel.isEmpty() && !weAssetsDir().isEmpty() && QFileInfo::exists(weAssetsDir() + "/" + fontRel)) {
                    // WE'nin yerleşik fontları (assets/fonts): paketlere eklenmiyor
                    tl["fontFile"] = "file://" + weAssetsDir() + "/" + fontRel;
                }
                // Metin kutusu origin'e hizalamaya göre bağlanır: sola hizalı metnin kutusu origin'den
                // sağa, sağa hizalınınki sola açılır (üst/alt için de aynı). WE karesiyle ölçüldü:
                // Porsche 911 saati (left, origin.x 1182 / 3840) WE'de ekran ortasında; kutuyu origin'e
                // ortalayınca ~860 birim sola kayıyordu.
                QJsonObject textObj = obj;
                {
                    const QString ha = SceneGeom::getString(obj, "horizontalalign", "center");
                    const QString va = SceneGeom::getString(obj, "verticalalign", "center");
                    QString al = (va == "top" ? "top" : va == "bottom" ? "bottom" : "")
                                 + (ha == "left" ? QString("left") : ha == "right" ? QString("right") : QString());
                    textObj["alignment"] = al.isEmpty() ? QString("center") : al;
                }
                SceneGeom::Rect tr = world.layerRect(textObj);
                {
                    // Origin'e padding'li kutunun değil METNİN kenarı denk gelir (911 saati: kutu kenarıyla
                    // tam bir padding kadar sağdaydı): kutu padding kadar geri çekilir.
                    const QMatrix4x4 wm = world.matrix(obj);
                    const double pad = SceneGeom::getNumber(obj, "padding", 0.0);
                    const double px = pad * wm.column(0).toVector3D().length() / canvasW;
                    const double py = pad * wm.column(1).toVector3D().length() / canvasH;
                    const QString ha = SceneGeom::getString(obj, "horizontalalign", "center");
                    const QString va = SceneGeom::getString(obj, "verticalalign", "center");
                    if (ha == "left") tr.xFrac -= px; else if (ha == "right") tr.xFrac += px;
                    if (va == "top") tr.yFrac -= py; else if (va == "bottom") tr.yFrac += py;
                }
                tl["xFrac"] = tr.xFrac; tl["yFrac"] = tr.yFrac;
                tl["wFrac"] = tr.wFrac; tl["hFrac"] = tr.hFrac;
                tl["rotation"] = tr.rotation;
                tl["zOrder"] = layerObjIndex;
                tl["blendMode"] = int(SceneGeom::getNumber(obj, "colorBlendMode", 0));
                tl["geom"] = layerGeom(100, 100);
                setParallax(tl, world, obj, canvasW, canvasH);
                tl["scripts"] = objScripts;
                tl["animations"] = objAnims;
                tl["scriptHidden"] = scriptHidden;
                tl["effects"] = QVariantList();
                layers.append(tl);
                continue;
            }

            // Görsel/video taşımayan objeler (parçacık objeleri, ses objeleri vb.)
            // zaten resolveParticleSystems gibi başka yollarla işleniyor.
            if (!obj.contains("image") || obj.value("image").toString().isEmpty()) continue;

            QVariantMap layer;
            layer["name"] = obj.value("name").toString();
            layer["zOrder"] = layerObjIndex;
            layer["alpha"] = qBound(0.0, SceneGeom::getNumber(obj, "alpha", 1.0), 1.0);
            // DOĞRULANDI (veri): models/util/solidlayer.json düz renkli katmandır, rengi objenin "color"ı.
            layer["isSolid"] = obj.value("image").toString().endsWith("/solidlayer.json");
            if (layer["isSolid"].toBool()) {
                layer["colorHex"] = SceneGeom::colorHex(obj, "color");
                // WE: düz katmanın boyutu "size"; "0 0" ise hiçbir şey çizilmez (SandBlack "Player Options":
                // bizde tam canvas boyutuna düşüp beyaz dikdörtgen olarak görünüyordu)
                double zs[3] = {1, 1, 0};
                if (SceneGeom::getVec(obj, "size", zs) && (zs[0] <= 0 || zs[1] <= 0)) layer["zeroSize"] = true;
            }
            if (isShape) { layer["colorHex"] = "#00000000"; layer["isShape"] = true; }
            // genericimage2: rgb *= brightness; (sürüm 2'de) renk *= color. Düz katmanda renk zaten
            // dolgu rengi. colorBlendMode: arkadaki görüntüyle karışım (common_blending.h).
            layer["brightness"] = SceneGeom::getNumber(obj, "brightness", 1.0);
            // Kompozisyon / son işlem katmanları (models/util/composelayer, projectlayer,
            // fullscreenlayer: "passthrough"): kendi görselleri yok; girdileri altlarındaki o ana
            // kadar çizilmiş sahne. QML'de segment yakalamasıyla beslenir.
            {
                const QString mrel = obj.value("image").toString();
                QString mpath = extractDir + "/" + mrel;
                if (!QFile::exists(mpath) && !weAssetsDir().isEmpty()) mpath = weAssetsDir() + "/" + mrel;
                QFile mf2(mpath);
                if (mf2.open(QIODevice::ReadOnly)) {
                    const QJsonObject mo = QJsonDocument::fromJson(mf2.readAll()).object();
                    if (mo.value("passthrough").toBool(false)) layer["isCompose"] = true;
                    // WE: model "fullscreen" bayrağı (passthrough olsun olmasın) katmanı kırpma uzayında
                    // çizer, görünür ekranı kaplar (cloudsbg gibi kendi shader'lı tam ekran katmanlar dahil).
                    if (mo.value("fullscreen").toBool(false)) {
                        layer["_modelFullscreen"] = true;
                        layer["isFullscreen"] = true;
                    }
                }
            }
            // Puppet warp: model json'unda "puppet" varsa katman iskelete bağlı bir ağ olarak çizilir
            {
                QFile mf(extractDir + "/" + obj.value("image").toString());
                if (mf.open(QIODevice::ReadOnly)) {
                    const QString puppet = QJsonDocument::fromJson(mf.readAll()).object().value("puppet").toString();
                    QString pp = puppet.isEmpty() ? QString() : extractDir + "/" + puppet;
                    if (!pp.isEmpty() && !QFile::exists(pp) && !weAssetsDir().isEmpty()) pp = weAssetsDir() + "/" + puppet;
                    if (!pp.isEmpty() && QFile::exists(pp)) {
                        layer["puppetPath"] = pp;
                        QVariantList al;
                        for (const QJsonValue &av : obj.value("animationlayers").toArray()) {
                            QVariantMap m;
                            const QJsonObject ao = av.toObject();
                            for (auto it = ao.begin(); it != ao.end(); ++it) m.insert(it.key(), SceneGeom::unwrap(it.value()).toVariant());
                            al << m;
                        }
                        layer["animationLayers"] = al;
                        double sz[3] = {0, 0, 0};
                        SceneGeom::getVec(obj, "size", sz);
                        layer["meshSize"] = QSizeF(sz[0], sz[1]);
                        std::cerr << "[LAYER-RESOLVE] puppet: '" << obj.value("name").toString().toStdString() << "' ("
                                   << al.size() << " animasyon katmanı)" << std::endl;
                    }
                }
            }
            {
                double c[3] = {1, 1, 1};
                if (!layer["isSolid"].toBool()) SceneGeom::getVec(obj, "color", c);
                layer["tint"] = QVariantList{c[0], c[1], c[2]};
            }
            {
                const int bm = int(SceneGeom::getNumber(obj, "colorBlendMode", 0));
                layer["blendMode"] = bm;
                // 0 normal; 9/31 doğrudan toplama; diğerleri QML'de arkadaki görüntü yakalanarak
                // (WallpaperOutput.qml segment yapısı + layer_blend.frag) karıştırılıyor.
            }

            // --- Görsel / video çözümü (SADECE bu objeye ait) ---
            QString ownTexPath;
            const QString resolved = resolveObjectImage(obj, extractDir, &ownTexPath);
            // DENEME: g_Texture{i}Resolution hesaplamasında kullanılacak, bu
            // katmanın KENDİ (g_Texture0) gerçek piksel boyutu. Video için
            // gerçek boyutu bilmiyoruz; makul bir varsayılana düşüyoruz.
            QSize ownImageSize(1024, 1024);
            if (resolved.startsWith("VIDEO::")) {
                layer["isVideo"] = true;
                layer["imagePath"] = "file://" + resolved.mid(7);
            } else if (!resolved.isEmpty()) {
                layer["isVideo"] = false;
                layer["imagePath"] = "file://" + resolved;
                // TEXI bayrağı 1 = NoInterpolation: piksel sanatı en yakın piksel ile büyütülür (Dino Run:
                // 343x193 canvas, ekranda ~5.5 kat; doğrusal filtreyle kenarlar bulanıklaşıyordu)
                layer["noInterpolation"] = (pngTextureFlags(resolved) & 1) != 0;
                const QSize sz = QImageReader(resolved).size();   // tüm görseli çözmeden boyut
                if (sz.isValid() && sz.width() > 0 && sz.height() > 0) ownImageSize = sz;
                // Animasyonlu sprite sheet doku (TEXS): QML kareleri sırayla gösterir
                if (!ownTexPath.isEmpty()) {
                    const QVariantList frames = readTexSpriteFrames(ownTexPath, ownImageSize);
                    if (!frames.isEmpty()) {
                        layer["spriteFrames"] = frames;
                        // WE: sprite sheet katmanın efekt girdisi tek kare boyutundadır
                        // (g_Texture0Resolution.zw = kare). Game of Life LargeBtn 51x17, 3 kare 17x17:
                        // blend TRANSFORMUV ikonu tüm sayfa boyutuyla ölçekleyince yatayda eziliyordu.
                        const QVariantList f0 = frames.first().toList();
                        const int fw = qRound((f0[2].toDouble() - f0[0].toDouble()) * ownImageSize.width());
                        const int fh = qRound((f0[3].toDouble() - f0[1].toDouble()) * ownImageSize.height());
                        if (fw > 0 && fh > 0) ownImageSize = QSize(fw, fh);
                    }
                }
            } else {
                layer["isVideo"] = false;
                layer["imagePath"] = QString();
            }

            // --- Konum/boyut (canvas'a göre oransal, mevcut mantıkla aynı) ---
            {
                // Objede "size" yoksa (eski sahneler, ör. Retro) katman boyutu modelin width/height'ı,
                // o da yoksa autosize modelde dokunun boyutu. Eskiden canvas boyutu kullanılıyordu:
                // 2048×2048 kare görsel 2520×1080'e gerilip basıklaşıyordu.
                QJsonObject sizedObj = obj;
                if (!obj.contains("size")) {
                    QString mp = extractDir + "/" + obj.value("image").toString();
                    if (!QFile::exists(mp) && !weAssetsDir().isEmpty()) mp = weAssetsDir() + "/" + obj.value("image").toString();
                    QFile mf(mp);
                    if (mf.open(QIODevice::ReadOnly)) {
                        const QJsonObject mo = QJsonDocument::fromJson(mf.readAll()).object();
                        const double mw = mo.value("width").toDouble(), mh = mo.value("height").toDouble();
                        if (mw > 0 && mh > 0)
                            sizedObj["size"] = QString("%1 %2").arg(mw).arg(mh);
                        else if (mo.value("autosize").toBool(false) && !resolved.isEmpty() && !resolved.startsWith("VIDEO::")
                                 && ownImageSize.width() > 0 && ownImageSize != QSize(1024, 1024))
                            sizedObj["size"] = QString("%1 %2").arg(ownImageSize.width()).arg(ownImageSize.height());
                    }
                }
                const SceneGeom::Rect r = world.layerRect(sizedObj);
                layer["xFrac"] = r.xFrac; layer["yFrac"] = r.yFrac;
                layer["wFrac"] = r.wFrac; layer["hFrac"] = r.hFrac;
                layer["rotation"] = r.rotation;
                layer["mirrorX"] = r.mirrorX;
            }

            // --- Bu objeye ait efekt zinciri (SADECE bu objenin efektleri) ---
            // GERÇEK VERİDEN DOĞRULANDI: "copybackground" bir efekt/material pass
            // alanı DEĞİL, doğrudan sahne objesinin kendi alanı (obj.copybackground).
            // Gerçek WE shader'ları g_Texture0'ı "framebuffer" (gizli/otomatik dolan)
            // olarak tanımlıyor: obje önce kendi görseliyle normal çizilir, SONRA bu
            // çerçeve o objenin kendi dikdörtgeninde efekte girdi olarak verilir.
            // Pratikte bu, "objenin kendi görseli" ile hemen hemen eşdeğerdir (obje
            // kendi izole dikdörtgeninde render edildiği için). Bu yüzden render
            // tarafında (SceneLayerDelegate.qml) artık HER katman kendi görselini
            // gösterir ve efektler HER ZAMAN o katmanın kendi görselinden beslenir;
            // bu alan sadece bilgi/log amaçlı taşınıyor.
            bool layerCopyBg = obj.value("copybackground").toBool(false);
            QVariantList layerEffects;

            // Katmanın KENDİ materyali özel bir shader kullanıyorsa (genericimage* değil: flowimage, flag,
            // retro, swayimage, cloudsbg...) katman o shader'la çizilir; efektler onun çıktısına uygulanır.
            // Eskiden yok sayılıyordu ve materyalin ilk dokusu düz görsel gibi çiziliyordu (Deep Space'te
            // galaksi yerine kırmızı/yeşil akış maskesi).
            if (!DEBUG_DISABLE_ALL_EFFECTS) {
                QString modelPath = extractDir + "/" + obj.value("image").toString();
                QFile mf(modelPath);
                if (!obj.value("image").toString().isEmpty() && mf.open(QIODevice::ReadOnly)) {
                    const QString matRel = QJsonDocument::fromJson(mf.readAll()).object().value("material").toString();
                    bool mok = false;
                    const QJsonObject matObj = matRel.isEmpty() ? QJsonObject() : readJson(matRel, &mok);
                    const QJsonObject mp0 = matObj.value("passes").toArray().first().toObject();
                    const QString shader = mp0.value("shader").toString();
                    // Eski "genericimage" (sürüm 1) materyal değerleri (Alpha, Bright, Power, Scroll 1 X/Y) taşıyorsa
                    // o da shader'ıyla çizilir: Beach bulutları Alpha 0.26 + kaydırma; yerleşik yol bunları yok sayıyordu.
                    const bool legacyGenericWithValues = shader == "genericimage"
                        && !mp0.value("constantshadervalues").toObject().isEmpty();
                    if (mok && !shader.isEmpty() && (!shader.startsWith("generic") || legacyGenericWithValues)
                        && (QFile::exists(extractDir + "/shaders/" + shader + ".frag")
                            || (!weAssetsDir().isEmpty() && QFile::exists(weAssetsDir() + "/shaders/" + shader + ".frag")))) {
                        const QVariantMap matEff = resolveMaterialPass(matRel, QJsonObject(), ownImageSize,
                                                                       obj.value("name").toString(), layerCopyBg,
                                                                       "[LAYER-MATERIAL]");
                        if (!matEff.isEmpty()) {
                            layerEffects.append(matEff);
                            layer["materialShader"] = true;
                            std::cerr << "[LAYER-MATERIAL] '" << obj.value("name").toString().toStdString()
                                      << "' kendi shader'ıyla çiziliyor: " << shader.toStdString() << std::endl;
                        }
                    }
                }
            }

            const QJsonArray effects = DEBUG_DISABLE_ALL_EFFECTS ? QJsonArray() : obj.value("effects").toArray();
            for (const QJsonValue &ev : effects) {
                const QJsonObject effInstance = ev.toObject();
                // WE: gizli efekt script'le (getEffect(..).visible / efektin kendi visible script'i)
                // açılabilir. Script'li sahnelerde gizli efekt de zincire "kapalı" olarak eklenir.
                const bool effVisible = SceneGeom::getBool(effInstance, "visible", true);
                if (!effVisible && !sceneHasScripts) continue;

                const QString effectFileRel = effInstance.value("file").toString();
                if (effectFileRel.isEmpty()) continue;

                bool ok = false;
                const QJsonObject effectDef = readJson(effectFileRel, &ok);
                if (!ok) {
                    std::cerr << "[LAYER-RESOLVE] effect.json açılamadı: " << effectFileRel.toStdString() << std::endl;
                    continue;
                }
                // SceneScript getEffect(ad): editörde verilen ad (örnek "name"), yoksa effect.json'daki ad
                QVariantMap fxMeta;
                {
                    const QString instName = effInstance.value("name").toString();
                    fxMeta["fxName"] = instName.isEmpty() ? effectDef.value("name").toString() : instName;
                    fxMeta["fxHidden"] = !effVisible;
                    const QJsonValue vv = effInstance.value("visible");
                    if (vv.isObject() && vv.toObject().value("script").isString()) {
                        QVariantMap sp;
                        const QJsonObject spo = vv.toObject().value("scriptproperties").toObject();
                        for (auto it = spo.begin(); it != spo.end(); ++it) sp.insert(it.key(), SceneGeom::unwrap(it.value()).toVariant());
                        fxMeta["visibleScript"] = QVariantMap{{"script", vv.toObject().value("script").toString()}, {"scriptProps", sp}};
                    }
                }
                auto withMeta = [&](QVariantMap m) { for (auto it = fxMeta.constBegin(); it != fxMeta.constEnd(); ++it) m[it.key()] = it.value(); return m; };

                const QJsonArray defPasses = effectDef.value("passes").toArray();
                const QJsonArray instancePassesArr = effInstance.value("passes").toArray();
                const QString objName = obj.value("name").toString();

                if (defPasses.size() == 1) {
                    // Tek-pass efekt: eskisiyle birebir aynı davranış, sadece artık
                    // ortak lambda üzerinden (kod tekrarı olmadan).
                    const QJsonObject defPass0 = defPasses.first().toObject();
                    const QString materialRel = defPass0.value("material").toString();
                    const QJsonObject instPass0 = (instancePassesArr.size() > 0)
                        ? instancePassesArr.at(0).toObject() : QJsonObject();

                    QVariantMap effectOut = resolveMaterialPass(materialRel, instPass0, ownImageSize,
                                                                 objName, layerCopyBg, "[LAYER-RESOLVE]");
                    if (effectOut.isEmpty()) continue;
                    layerEffects.append(withMeta(effectOut));
                    continue;
                }

                if (defPasses.isEmpty()) continue;

                // ÇOK-PASS EFEKT (blur/godrays/shine/motionblur/localcontrast vb.):
                // eskiden bu tür efektler komple atlanıyordu ("tek-pass değil" logu).
                // Gerçek assets/effects/blur/effect.json şemasına göre: her pass kendi
                // materyaline/shader'ına sahip, "target" adlı bir ara FBO'ya render
                // edebilir (yoksa bu pass zincirin GÖRÜNÜR son çıktısıdır), ve "bind"
                // listesiyle kendi sampler index'lerini ya zincirin girdisine
                // ("previous") ya da daha önceki bir pass'ın ürettiği FBO'ya bağlar.
                // Burada sadece veriyi (her pass için transpile+qsb+doku çözümü,
                // artı target/bind/fbo meta verisi) hazırlıyoruz; asıl render-graph
                // zincirlemesi SceneLayerDelegate.qml'de kuruluyor.
                bool allPassesOk = true;
                QVariantList multiPasses;
                // (1) Materyalli pass'lar çözülür. Sahnedeki örnek pass'ları yalnızca materyalli
                //     pass'larla sırayla eşleşir ("command" pass'larının örnek karşılığı yok).
                QVector<QVariantMap> resolved(defPasses.size());
                QVariantMap effCombos;   // pass/bind "conditions" için efektin combo değerleri
                for (int p = 0, inst = 0; p < defPasses.size() && allPassesOk; ++p) {
                    const QJsonObject defPass = defPasses[p].toObject();
                    if (defPass.contains("command")) continue;
                    const QString materialRel = defPass.value("material").toString();
                    const QJsonObject instPass = (inst < instancePassesArr.size())
                        ? instancePassesArr.at(inst).toObject() : QJsonObject();
                    ++inst;
                    const QString logPrefix = QString("[LAYER-RESOLVE][%1 pass %2/%3]")
                                                   .arg(objName).arg(p + 1).arg(defPasses.size());
                    QVariantMap sub = resolveMaterialPass(materialRel, instPass, ownImageSize,
                                                           objName, layerCopyBg, logPrefix);
                    if (sub.isEmpty()) {
                        std::cerr << logPrefix.toStdString() << " materyal çözülemedi: " << materialRel.toStdString() << std::endl;
                        allPassesOk = false; break;
                    }
                    const QVariantMap cm = sub.value("combos").toMap();
                    for (auto it = cm.constBegin(); it != cm.constEnd(); ++it)
                        if (!effCombos.contains(it.key()) || it.value().toInt() != 0) effCombos[it.key()] = it.value();
                    resolved[p] = sub;
                }
                // WE: "conditions": [{"COMBO": değer}, ...] hepsi tutmalı; tutmayan pass/bind yok sayılır
                auto condOk = [&](const QJsonObject &o) {
                    for (const QJsonValue &cv : o.value("conditions").toArray()) {
                        const QJsonObject c = cv.toObject();
                        for (auto it = c.constBegin(); it != c.constEnd(); ++it)
                            if (effCombos.value(it.key().toUpper(), 0).toInt() != it.value().toInt()) return false;
                    }
                    return true;
                };
                // (2) Sıralı pass listesi: materyalli pass'lar + "copy"/"swap" komutları
                for (int p = 0; p < defPasses.size() && allPassesOk; ++p) {
                    const QJsonObject defPass = defPasses[p].toObject();
                    if (!condOk(defPass)) continue;
                    if (defPass.contains("command")) {
                        multiPasses << QVariantMap{{"command", defPass.value("command").toString()},
                                                   {"source", defPass.value("source").toString()},
                                                   {"target", defPass.value("target").toString()}};
                        continue;
                    }
                    QVariantMap sub = resolved[p];
                    sub["target"] = defPass.value("target").toString(); // boşsa: bu pass zincirin görünür sonucu

                    QVariantList bindList;
                    const QJsonArray bindArr = defPass.value("bind").toArray();
                    for (const QJsonValue &bv : bindArr) {
                        const QJsonObject b = bv.toObject();
                        if (!condOk(b)) continue;
                        QVariantMap bm;
                        bm["name"] = b.value("name").toString();   // "previous" ya da bir fbo adı
                        bm["index"] = b.value("index").toInt();    // g_Texture{index}
                        bindList << bm;
                    }
                    sub["bind"] = bindList;

                    multiPasses << sub;
                }

                if (!allPassesOk) {
                    std::cerr << "[LAYER-RESOLVE] Çok-pass efekt çözülemedi (bir pass başarısız), atlandı: "
                               << effectFileRel.toStdString() << std::endl;
                    continue;
                }

                QVariantList fbosOut;
                const QJsonArray fbosArr = effectDef.value("fbos").toArray();
                for (const QJsonValue &fv : fbosArr) {
                    const QJsonObject f = fv.toObject();
                    QVariantMap fm;
                    fm["name"] = f.value("name").toString();
                    // "scale" WE'de "kaça bölünecek" anlamında (4 => 1/4 boyut).
                    double scale = f.value("scale").toDouble(1.0);
                    if (scale <= 0) scale = 1.0;
                    fm["scale"] = scale;
                    // WE: format adı (rgba_backbuffer HDR sahnede 16F), "uvs": "repeat"
                    // → sarmalı örnekleme, width/height verilirse sabit boyut (yoksa 0xffff = kullanılmaz).
                    fm["format"] = f.value("format").toString();
                    fm["repeat"] = f.value("uvs").toString() == QLatin1String("repeat");
                    fm["width"] = f.value("width").isDouble() ? f.value("width").toDouble() : 0.0;
                    fm["height"] = f.value("height").isDouble() ? f.value("height").toDouble() : 0.0;
                    fbosOut << fm;
                }

                QVariantMap effectOut;
                effectOut["multiPass"] = true;
                effectOut["passes"] = multiPasses;
                effectOut["fbos"] = fbosOut;
                layerEffects.append(withMeta(effectOut));

                std::cerr << "[LAYER-RESOLVE] Obje '" << objName.toStdString()
                           << "' -> ÇOK-PASS efekt eklendi: " << effectFileRel.toStdString()
                           << " (" << multiPasses.size() << " pass, copybg="
                           << (layerCopyBg ? "evet" : "hayır") << ")" << std::endl;
            }

            layer["effects"] = layerEffects;
            layer["copybackground"] = layerCopyBg;

            layer["geom"] = layerGeom(ownImageSize.width(), ownImageSize.height());
            {
                setParallax(layer, world, obj, canvasW, canvasH);
                // Tam ekran katman (models/util/fullscreenlayer: "fullscreen": true) her zaman ekranı kaplar,
                // kamera parallax'ı onu kaydırmaz. Sealed'daki "-----" ayraçları derinlik 1 taşıyor: kayınca
                // altlarındaki sahnenin kopyası fareyle yarım ekran kayıyordu.
                if (layer.value("_modelFullscreen").toBool()) layer["parallaxDepth"] = QVariantList{0.0, 0.0};
            }
            layer["scripts"] = objScripts;
            layer["animations"] = objAnims;
            layer["scriptHidden"] = scriptHidden;
            // 3B model içeren sahnelerde (henüz çizilemiyor) tam ekran katmanlar ve kompozisyon
            // geçişleri, altta gösterilen yedek önizleme görselini siyahla/gökyüzüyle örtüyordu.
            // (Artık 3B modeller WeScene3D ile çiziliyor; WE_3D_SKIP_FULLSCREEN=1 ile eski davranış.)
            if (sceneHas3D && qEnvironmentVariableIsSet("WE_3D_SKIP_FULLSCREEN")
                && (layer.value("isCompose").toBool() || layer.value("_modelFullscreen").toBool())) {
                std::cerr << "[LAYER-RESOLVE] 3B sahne: tam ekran katman atlandı: "
                          << obj.value("name").toString().toStdString() << std::endl;
                continue;
            }
            layers.append(layer);
        }

        std::cerr << "[LAYER-RESOLVE] Toplam " << layers.size() << " katman çözüldü: " << extractDir.toStdString() << std::endl;
        return layers;
    }

    QString resolveWallpaperBackgroundPng(const QString &itemDir) {
        QFile sceneFile(findSceneJson(itemDir));
        if (!sceneFile.open(QIODevice::ReadOnly)) {
            std::cerr << "[BG-RESOLVE] scene.json açılamadı: " << itemDir.toStdString() << std::endl;
            return QString();
        }
        QJsonObject sceneObj = QJsonDocument::fromJson(sceneFile.readAll()).object();
        QJsonArray objects = sceneObj.value("objects").toArray();

        QString modelRelPath;
        for (const QJsonValue &v : objects) {
            const QJsonObject o = v.toObject();
            if (o.contains("image") && !o.value("image").toString().isEmpty()) {
                modelRelPath = o.value("image").toString();
                break;
            }
        }
        if (modelRelPath.isEmpty()) {
            std::cerr << "[BG-RESOLVE] scene.json içinde 'image' alanlı obje yok." << std::endl;
            return QString();
        }

        QFile modelFile(itemDir + "/" + modelRelPath);
        if (!modelFile.open(QIODevice::ReadOnly)) {
            std::cerr << "[BG-RESOLVE] model dosyası açılamadı: " << modelRelPath.toStdString() << std::endl;
            return QString();
        }
        QJsonObject modelObj = QJsonDocument::fromJson(modelFile.readAll()).object();
        const QString materialRelPath = modelObj.value("material").toString();
        if (materialRelPath.isEmpty()) {
            std::cerr << "[BG-RESOLVE] model dosyasında 'material' alanı yok." << std::endl;
            return QString();
        }

        QFile materialFile(itemDir + "/" + materialRelPath);
        if (!materialFile.open(QIODevice::ReadOnly)) {
            std::cerr << "[BG-RESOLVE] materyal dosyası açılamadı: " << materialRelPath.toStdString() << std::endl;
            return QString();
        }
        QJsonObject materialObj = QJsonDocument::fromJson(materialFile.readAll()).object();
        const QJsonArray passes = materialObj.value("passes").toArray();
        if (passes.isEmpty()) {
            std::cerr << "[BG-RESOLVE] materyalde 'passes' yok." << std::endl;
            return QString();
        }
        const QJsonArray textures = passes.first().toObject().value("textures").toArray();
        if (textures.isEmpty() || textures.first().toString().isEmpty()) {
            std::cerr << "[BG-RESOLVE] pass'de 'textures' yok/boş." << std::endl;
            return QString();
        }
        const QString textureName = textures.first().toString();

        const QString materialDir = QFileInfo(itemDir + "/" + materialRelPath).absolutePath();
        QString texPath = materialDir + "/" + textureName + ".tex";
        if (!QFile::exists(texPath) && QFile::exists(itemDir + "/materials/" + textureName + ".tex"))
            texPath = itemDir + "/materials/" + textureName + ".tex";

        if (!QFile::exists(texPath)) {
            
            
            
            
            
            
            
            for (const QString &videoExt : {".mp4", ".webm", ".m4v"}) {
                const QString videoPath = materialDir + "/" + textureName + videoExt;
                if (QFile::exists(videoPath)) {
                    std::cerr << "[BG-RESOLVE] .tex yerine VİDEO bulundu: " << videoPath.toStdString() << std::endl;
                    return "VIDEO::" + videoPath;
                }
            }
            std::cerr << "[BG-RESOLVE] .tex bulunamadı: " << texPath.toStdString() << std::endl;
            return QString();
        }

        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                  + "/bg_texture_cache_v5";
        QDir().mkpath(cacheDir);
        const QString cachedPng = cacheDir + "/" + texCacheName(textureName, texPath) + ".png";
        if (QFile::exists(cachedPng)) {
            return cachedPng;
        }

        TexDecoder::Result r = TexDecoder::decode(texPath);
        if (!r.success) {
            std::cerr << "[BG-RESOLVE] TexDecoder başarısız (" << texPath.toStdString()
                       << "): " << r.error.toStdString() << std::endl;
            return QString();
        }

        if (r.isVideo) {
            const QString v = saveVideoTexture(r, textureName);
            std::cerr << "[BG-RESOLVE] .tex içinde VİDEO bulundu: " << v.toStdString() << std::endl;
            return v;
        }
        if (!saveTexturePng(r, cachedPng)) {
            std::cerr << "[BG-RESOLVE] PNG kaydedilemedi: " << cachedPng.toStdString() << std::endl;
            return QString();
        }

        std::cerr << "[BG-RESOLVE] Başarılı: " << texPath.toStdString()
                   << " -> " << cachedPng.toStdString() << std::endl;
        return cachedPng;
    }

    
    
    // Kütüphane sağ tık menüsü: wallpaper klasörünü dosya yöneticisinde aç
    Q_INVOKABLE void openWallpaperLocation(const QString &id) {
        if (id.isEmpty() || id.contains('/') || id.contains("..")) return;
        const QString dir = m_workshopPath + "/" + id;
        if (QDir(dir).exists()) QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    }

    // Kütüphane sağ tık menüsü: wallpaper'ı diskten sil (onay QML'de alınır). Sadece workshop
    // klasörünün içindeki <id> klasörü ve pkg_cache/<id> (çıkarılmış kopya ya da bağ) silinir.
    // Not: Steam aboneliği sürüyorsa Steam istemcisi öğeyi yeniden indirebilir.
    Q_INVOKABLE bool deleteWallpaper(const QString &id) {
        if (id.isEmpty() || id.contains('/') || id.contains("..")) return false;
        const QString dir = QDir(m_workshopPath + "/" + id).absolutePath();
        if (!dir.startsWith(QDir(m_workshopPath).absolutePath() + "/") || !QDir(dir).exists()) return false;
        // Steam istemcisinin indirdiği öğe kütüphaneye bağ (symlink) olarak eklenir: sadece bağ kaldırılır,
        // Steam'in dosyalarına dokunulmaz (removeRecursively bağı izleyip asıl klasörü silerdi). Abonelik
        // sürdükçe otomatik geri eklenmesin diye gizlenenlere yazılır.
        if (QFileInfo(dir).isSymLink()) {
            QFile::remove(dir);
            QStringList hidden = m_settings->value("workshop/hiddenSteamItems").toStringList();
            if (!hidden.contains(id)) hidden << id;
            m_settings->setValue("workshop/hiddenSteamItems", hidden);
            m_settings->sync();
            std::cerr << "[LIBRARY] kütüphaneden kaldırıldı (Steam dosyaları duruyor): " << id.toStdString() << std::endl;
            scanDirectory();
            return true;
        }
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/pkg_cache/" + id;
        const QFileInfo ci(cache);
        if (ci.isSymLink()) QFile::remove(cache);                 // bağ: hedefe dokunma
        else if (ci.isDir()) QDir(cache).removeRecursively();
        const bool ok = QDir(dir).removeRecursively();
        std::cerr << "[LIBRARY] silindi: " << dir.toStdString() << (ok ? "" : " (kısmen)") << std::endl;
        scanDirectory();
        return ok;
    }

    Q_INVOKABLE void applyWallpaper(const QString &pkgFilePath, const QString &id, const QString &mediaType) {
        const QStringList screens = connectedScreens();
        if (screens.isEmpty()) {
            
            applyWallpaperInternal(pkgFilePath, id, mediaType, QString());
            return;
        }
        for (const QString &screenName : screens) {
            applyWallpaperInternal(pkgFilePath, id, mediaType, screenName);
        }
    }

    
    Q_INVOKABLE void applyWallpaperToScreen(const QString &pkgFilePath, const QString &id,
                                             const QString &mediaType, const QString &screenName) {
        applyWallpaperInternal(pkgFilePath, id, mediaType, screenName);
    }

    
    // Hatırlanan wallpaper hâlâ kütüphanede mi? (silinmiş bir wallpaper için pencere açılırsa
    // ekran siyah kalıp Quickshell'in duvar kağıdını örtüyordu)
    bool hasWallpaper(const QString &id) const {
        for (const auto &wpVal : m_allWallpapers)
            if (wpVal.toMap().value("id").toString() == id) return true;
        return false;
    }

    // Kütüphanede artık olmayan bir wallpaper'ın monitör atamasını unut
    void forgetMonitorAssignment(const QString &screenName) {
        m_monitorWallpaperId.remove(screenName);
        m_settings->beginGroup("monitorWallpapers");
        m_settings->remove(screenName);
        m_settings->endGroup();
        m_settings->sync();
        emit monitorAssignmentsChanged();
    }

    Q_INVOKABLE QString wallpaperIdForScreen(const QString &screenName) const {
        return m_monitorWallpaperId.value(screenName).toString();
    }

    
    
    
    Q_INVOKABLE void reapplyForScreen(const QString &screenName) {
        const QString wantedId = wallpaperIdForScreen(screenName);
        if (wantedId.isEmpty()) {
            std::cerr << "[MONITOR] '" << screenName.toStdString()
                       << "' için hatırlanan bir duvar kağıdı yok, boş bırakılıyor." << std::endl;
            return;
        }
        for (const auto &wpVal : m_allWallpapers) {
            QVariantMap wp = wpVal.toMap();
            if (wp["id"].toString() == wantedId) {
                std::cerr << "[MONITOR] '" << screenName.toStdString() << "' için hatırlanan duvar kağıdı "
                           << "uygulanıyor (ID: " << wantedId.toStdString() << ")" << std::endl;
                applyWallpaperInternal(wp["pkgPath"].toString(), wantedId, wp["mediaType"].toString(), screenName);
                return;
            }
        }
        std::cerr << "[MONITOR] '" << screenName.toStdString() << "' için hatırlanan ID ('"
                   << wantedId.toStdString() << "') kütüphanede bulunamadı; atama unutuluyor." << std::endl;
        forgetMonitorAssignment(screenName);
    }

    
    
    
    
    
    
    Q_INVOKABLE void setInteractiveMode(const QString &screenName, bool enabled) {
        QStringList targets;
        if (screenName.isEmpty()) targets = m_connectedScreens;
        else targets << screenName;

        if (targets.isEmpty()) return;

        std::cerr << "[INTERACTIVE-TOGGLE] hedef ekran(lar): " << targets.join(",").toStdString()
                   << " -> " << (enabled ? "ACIK" : "KAPALI") << std::endl;

        m_settings->beginGroup("interactiveMode");
        for (const QString &s : targets) {
            m_interactiveByScreen[s] = enabled;
            m_settings->setValue(s, enabled);
            emit interactiveModeChanged(s, enabled);
        }
        m_settings->endGroup();
        m_settings->sync();
        emit interactiveScreensChanged();
    }

private:
    void applyWallpaperInternal(const QString &pkgFilePath, const QString &id, const QString &mediaType,
                                 const QString &screenName) {
        std::cerr << "[APPLY] Wallpaper uygulanıyor. ID: " << id.toStdString()
                   << " Tür: " << mediaType.toStdString()
                   << " Monitör: " << (screenName.isEmpty() ? QString("(tümü)") : screenName).toStdString()
                   << std::endl;
        if (!g_renderTestMode) {
            emit wallpaperRequested(screenName);
            updateHistory(id);
            rememberMonitorAssignment(screenName, id);
        }

        
        QString itemDir = QFileInfo(pkgFilePath).absolutePath();
        
        
        QString jsonPath = itemDir + "/project.json";
        if (!QFile::exists(jsonPath)) {
            QString upperJson = QDir(itemDir).absoluteFilePath("../project.json");
            if (QFile::exists(upperJson)) {
                jsonPath = upperJson;
                itemDir = QDir(itemDir).absoluteFilePath("..");
            }
        }

        
        QVariantMap configData;
        QFile jsonFile(jsonPath);
        if (jsonFile.open(QIODevice::ReadOnly)) {
            QJsonDocument doc = QJsonDocument::fromJson(jsonFile.readAll());
            configData = doc.object().toVariantMap(); 
        }

        // Tema rengini bu wallpaper'ın preview görselinden hesapla ve Quickshell'e bildir.
        // (Birden fazla monitörde farklı wallpaper varsa en son uygulanan kazanır.)
        // NOT: .pkg wallpaper'larda itemDir, pkg_cache içindeki çıkarılmış klasör olur ve
        // preview.jpg orada YOKTUR; asıl workshop klasörüne (m_workshopPath/<id>) bakmalıyız.
        if (!g_renderTestMode)
            writeThemeAccentForFolder(QStringList() << (m_workshopPath + "/" + id) << itemDir);

        if (mediaType == "direct") {
            
            QString safeUrl = QUrl::fromLocalFile(pkgFilePath).toString();
            emit wallpaperReady(safeUrl, itemDir, configData, screenName);
            return;
        }

        if (mediaType == "scene") {
            
            QDirIterator itHtml(itemDir, QStringList() << "index.html", QDir::Files, QDirIterator::Subdirectories);
            if (itHtml.hasNext()) {
                QString htmlPath = itHtml.next();
                std::cerr << "[APPLY] Bulunan Web Duvar Kağıdı: " << htmlPath.toStdString() << std::endl;
                emit wallpaperReady(QUrl::fromLocalFile(htmlPath).toString(), itemDir, configData, screenName);
                return;
            }
            m_downloadStatus = "Bu öge (ID: " + id + ") ne video ne web tipi -- henuz desteklenmiyor.";
            emit downloadStatusChanged();
            std::cerr << "[APPLY] Desteklenmeyen 'scene' türü (video/html yok), ID: " << id.toStdString()
                       << " project.json type=" << configData.value("type").toString().toStdString()
                       << " file=" << configData.value("file").toString().toStdString()
                       << " içerik=" << QDir(itemDir).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot).mid(0, 8).join(",").toStdString()
                       << std::endl;
            return;
        }

        if (mediaType == "pkg") {
            
            
            
            
            
            
            
            const QString wpId = QFileInfo(itemDir).fileName();
            const QString extractDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                        + "/pkg_cache/" + wpId;

            
            
            
            
            
            
            
            
            const QString realBg = resolveWallpaperBackgroundPng(extractDir);
            if (realBg.startsWith("VIDEO::")) {
                const QString videoPath = realBg.mid(7); 
                configData["_resolvedBackgroundImage"] = QVariant(QString());
                configData["_resolvedBackgroundVideo"] = QVariant("file://" + videoPath);
                std::cerr << "[APPLY] Arka plan VİDEO olarak ayarlandı: " << videoPath.toStdString() << std::endl;
            } else {
                configData["_resolvedBackgroundImage"] = realBg.isEmpty()
                                                              ? QVariant(QString())
                                                              : QVariant("file://" + realBg);
                configData["_resolvedBackgroundVideo"] = QVariant(QString());
            }

            
            
            
            // Kullanıcı özellikleri: sahnedeki {"user": ..} bağlamaları bunlarla çözülür
            // (görünürlük koşulları, renkler, materyal değerleri). Varsayılanlar bu öğenin
            // project.json'undan; preset wallpaper ise üstüne preset değerleri.
            {
                QJsonObject props;
                const QJsonObject defs = QJsonObject::fromVariantMap(configData.value("general").toMap()
                                                                         .value("properties").toMap());
                for (auto it = defs.begin(); it != defs.end(); ++it)
                    props.insert(it.key(), it.value().toObject().value("value"));
                for (const QVariant &wv : m_allWallpapers) {
                    const QVariantMap w = wv.toMap();
                    if (w.value("id").toString() != id || w.value("presetProject").toString().isEmpty()) continue;
                    QFile pf(w.value("presetProject").toString());
                    if (pf.open(QIODevice::ReadOnly)) {
                        const QJsonObject preset = QJsonDocument::fromJson(pf.readAll()).object().value("preset").toObject();
                        for (auto it = preset.begin(); it != preset.end(); ++it)
                            if (!it.value().isNull()) props.insert(it.key(), it.value());
                        std::cerr << "[APPLY] preset uygulandı: " << preset.size() << " özellik ("
                                   << w.value("dependency").toString().toStdString() << " üzerine)" << std::endl;
                    }
                }
                SceneGeom::userProps() = props;
                QVariantMap forParticles;   // WeParticles: {ad: {"value": v}}
                for (auto it = props.begin(); it != props.end(); ++it)
                    forParticles.insert(it.key(), QVariantMap{{"value", it.value().toVariant()}});
                configData["_userProps"] = forParticles;
            }

            configData["_particleSystems"] = resolveParticleSystems(extractDir);

            
            
            // YENİ: her obje kendi görseli + kendi efekt zinciriyle izole bir
            // katman olarak çözülüyor (bkz. resolveSceneLayers). Çok objeli
            // duvar kağıtlarında doğru render için asıl kullanılan yol budur.
            configData["_sceneLayers"] = resolveSceneLayers(extractDir);

            // Sahnenin canvas (orthogonalprojection) boyutu: QML bunu en-boy oranını
            // korumak için kullanır. Eskiden sahne ekranın oranına gerdiriliyordu;
            // canvas oranı ekrandan farklı olan sahneler (kare, 4:3, dikey) yamuk çıkıyordu.
            {
                double cw = 0, ch = 0;
                QFile sf(extractDir + "/scene.json");
                if (sf.open(QIODevice::ReadOnly)) {
                    const QJsonObject so = QJsonDocument::fromJson(sf.readAll()).object();
                    const QJsonObject ortho = so.value("general").toObject().value("orthogonalprojection").toObject();
                    const QSizeF cs = sceneCanvasSize(ortho, so.value("objects").toArray());
                    cw = cs.width();
                    ch = cs.height();
                }
                configData["_sceneCanvasW"] = cw;
                configData["_sceneCanvasH"] = ch;
            }
            configData["_sceneGeneral"] = resolveSceneGeneral(extractDir);
            configData["_extractDir"] = extractDir;

            // DÜZELTME (performans): resolveShaderEffects() eskiden HER durumda
            // çalıştırılıyordu, halbuki WallpaperOutput.qml SADECE _sceneLayers boşsa
            // ona (_shaderEffects) düşüyor. Yani normal durumda her shader iki kez
            // transpile+qsb ediliyor, her mask/doku iki kez decode ediliyordu (log'da
            // her [TexDecoder]/[EFFECT-RESOLVE] satırının neden çift çıktığı buydu) —
            // tamamen boşa harcanan CPU/derleme süresi. Artık sadece gerçek fallback
            // durumunda (sahne katmanı çözülemediğinde) hesaplanıyor.
            if (configData["_sceneLayers"].toList().isEmpty()) {
                configData["_shaderEffects"] = resolveShaderEffects(extractDir);
            } else {
                configData["_shaderEffects"] = QVariantList();
            }

            std::cerr << "[APPLY] 'pkg' (tex/shader) türü QML'e gönderiliyor, ID: "
                       << id.toStdString() << std::endl;
            emit wallpaperReady("", itemDir, configData, screenName);
            return;
        }

        std::cerr << "[APPLY] Bilinmeyen mediaType: '" << mediaType.toStdString() << "'" << std::endl;
    }

public:

    // Steam istemcisinin indirdiği (bu uygulamadan istenen) öğeleri kütüphane klasörüne bağla
    // Steam'de abone olunan ve diske inmiş tüm WE öğelerini kütüphaneye bağla (appworkshop_431960.acf,
    // WorkshopItemDetails içinde "subscribedby" olanlar). Eskiden yalnızca bu uygulamadan "İndir" denenler
    // ekleniyordu: Steam'in indirdiği 230 öğenin 205'i kütüphanede görünmüyordu.
    void linkSubscribedSteamItems() {
        if (g_renderTestMode) return;   // test çizimi kullanıcının kütüphane klasörünü değiştirmesin
        const QStringList hidden = m_settings->value("workshop/hiddenSteamItems").toStringList();
        for (const QString &root : steamClientRoots()) {
            const QString acf = root + "/steamapps/workshop/appworkshop_431960.acf";
            const QFileInfo ai(acf);
            if (!ai.exists()) continue;
            const qint64 stamp = ai.lastModified().toMSecsSinceEpoch() ^ ai.size();
            if (m_acfStamp.value(acf, -1) == stamp) continue;    // değişmediyse tekrar okuma
            m_acfStamp[acf] = stamp;
            QFile f(acf);
            if (!f.open(QIODevice::ReadOnly)) continue;
            const QString txt = QString::fromUtf8(f.readAll());
            const int det = txt.indexOf(QStringLiteral("\"WorkshopItemDetails\""));
            if (det < 0) continue;
            static const QRegularExpression itemRe(QStringLiteral("\"(\\d+)\"\\s*\\{([^{}]*)\\}"));
            const QString content = root + "/steamapps/workshop/content/431960";
            int linked = 0;
            for (auto it = itemRe.globalMatch(txt, det); it.hasNext();) {
                const auto m = it.next();
                if (!m.captured(2).contains(QStringLiteral("\"subscribedby\""))) continue;
                const QString id = m.captured(1);
                if (hidden.contains(id)) continue;
                const QString src = content + "/" + id;
                const QString dst = m_workshopPath + "/" + id;
                if (!QFile::exists(src + "/project.json") || QFileInfo::exists(dst)) continue;
                if (QFileInfo(src).canonicalFilePath() == QFileInfo(dst).canonicalFilePath()) continue;
                QDir().mkpath(m_workshopPath);
                if (QFile::link(src, dst)) ++linked;
            }
            if (linked > 0) std::cerr << "[STEAM] Steam aboneliklerinden kütüphaneye eklendi: " << linked << std::endl;
        }
    }

    void linkSteamClientDownloads() {
        linkSubscribedSteamItems();
        QStringList pending = m_settings->value("workshop/pendingSteamDownloads").toStringList();
        if (pending.isEmpty()) return;
        bool changed = false;
        for (const QString &root : steamClientRoots()) {
            const QString content = root + "/steamapps/workshop/content/431960";
            for (int i = pending.size() - 1; i >= 0; --i) {
                const QString src = content + "/" + pending[i];
                if (!QFile::exists(src + "/project.json")) continue;
                const QString dst = m_workshopPath + "/" + pending[i];
                QDir().mkpath(m_workshopPath);
                if (!QFileInfo::exists(dst) && QFileInfo(src).canonicalFilePath() != QFileInfo(dst).canonicalFilePath())
                    QFile::link(src, dst);
                std::cerr << "[STEAM] İndirildi, kütüphaneye eklendi: " << pending[i].toStdString() << std::endl;
                if (m_downloadStatus.contains(pending[i])) { m_downloadStatus = "Kütüphaneye eklendi (ID: " + pending[i] + ")"; emit downloadStatusChanged(); }
                pending.removeAt(i);
                changed = true;
            }
        }
        if (changed) { m_settings->setValue("workshop/pendingSteamDownloads", pending); m_settings->sync(); }
    }

    // force=false (3 sn'lik zamanlayıcı): klasör adları ve değişiklik zamanları aynıysa ağır taramayı atla.
    // Eskiden her 3 sn'de 238 öğe için project.json okunup ayrıştırılıyor ve çıkarılmış her paket
    // özyinelemeli dolaşılıyordu (video araması); hiçbir şey değişmese bile sürekli CPU/disk harcıyordu.
    void scanDirectory(bool force = true) {
        linkSteamClientDownloads();
        QDir dir(m_workshopPath);
        if (!dir.exists()) return;

        QFileInfoList subdirs = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        {
            QByteArray sig;
            sig.reserve(subdirs.size() * 48);
            for (const QFileInfo &info : subdirs) {
                const QFileInfo pj(info.absoluteFilePath() + "/project.json");
                sig += info.fileName().toUtf8();
                sig += QByteArray::number(info.lastModified().toMSecsSinceEpoch());
                sig += QByteArray::number(pj.exists() ? pj.lastModified().toMSecsSinceEpoch() : -1);
                sig += '|';
            }
            sig += m_settings->value("workshop/hiddenSteamItems").toStringList().join(',').toUtf8();
            if (!force && sig == m_scanSignature) return;
            m_scanSignature = sig;
        }
        QVariantList newWallpapers;
        QStringList foundCategories = {"Hepsi", "Önerilenler"};

        for (const QFileInfo &info : subdirs) {
            QString itemPath = info.absoluteFilePath();

            
            
            
            
            QString pkgPath;
            {
                QDir itemDirForPkg(itemPath);
                const QStringList pkgFiles = itemDirForPkg.entryList(QStringList() << "*.pkg", QDir::Files);
                if (!pkgFiles.isEmpty()) {
                    pkgPath = itemPath + "/" + pkgFiles.first();
                }
            }

            QString jsonPath = itemPath + "/project.json";

            
            QString previewPath;
            for (const QString &candidate : {"preview.jpg", "preview.png", "preview.gif"}) {
                if (QFile::exists(itemPath + "/" + candidate)) {
                    previewPath = itemPath + "/" + candidate;
                    break;
                }
            }

            if (!QFile::exists(jsonPath)) continue;

            QJsonObject obj;
            {
                QFile jsonFile(jsonPath);
                if (jsonFile.open(QIODevice::ReadOnly)) {
                    QJsonDocument doc = QJsonDocument::fromJson(jsonFile.readAll());
                    obj = doc.object();
                } else continue;
            }
            
            QVariantMap wp;
            wp["id"] = info.fileName();
            wp["preview"] = !previewPath.isEmpty() ? "file://" + previewPath : "";
            wp["title"] = obj.contains("title") ? obj["title"].toString() : "İsimsiz (" + info.fileName() + ")";

            
            
            
            
            const QString typeField = obj.value("type").toString().toLower();
            const QString fileFieldLower = obj.value("file").toString().toLower();
            if (typeField == "application" || fileFieldLower.endsWith(".exe")) {
                std::cerr << "[FILTER] .exe tabanlı wallpaper gizlendi, ID: "
                           << info.fileName().toStdString() << std::endl;
                continue;
            }

            bool usable = false;

            // Preset wallpaper: kendi sahnesi yok, "dependency" ile başka bir workshop öğesine
            // dayanıyor ve sadece onun kullanıcı özellikleri için değerler ("preset") taşıyor.
            // Sahne bağımlı öğeden alınır; preset değerleri uygulanırken özelliklerin üstüne yazılır.
            QString extractId = info.fileName();
            {
                const QJsonValue depV = obj.value("dependency");
                const QString dep = depV.isDouble() ? QString::number(qint64(depV.toDouble())) : depV.toString();
                if (!dep.isEmpty() && pkgPath.isEmpty()) {
                    const QString depDir = m_workshopPath + "/" + dep;
                    const QStringList depPkgs = QDir(depDir).entryList(QStringList() << "*.pkg", QDir::Files);
                    if (!depPkgs.isEmpty()) {
                        pkgPath = depDir + "/" + depPkgs.first();
                        extractId = dep;
                        wp["presetProject"] = jsonPath;
                        wp["dependency"] = dep;
                    } else {
                        if (!m_dependencyRequested.contains(dep)) {
                            m_dependencyRequested.insert(dep);
                            std::cerr << "[SCAN] '" << wp["title"].toString().toStdString() << "' (" << info.fileName().toStdString()
                                       << ") bağımlı olduğu öğeyi bekliyor: " << dep.toStdString()
                                       << (m_savedUser.isEmpty() ? " (Steam girişi yok, indirilemiyor)" : g_renderTestMode ? " (test modu: indirilmiyor)" : " -> indiriliyor") << std::endl;
                            // Steam istemcisiyle indirme kullanıcı onayı (Abone ol) istiyor: taramada kendiliğinden
                            // sayfa açmak yerine bağımlılık kartta gösterilir. steamcmd yolunda eskisi gibi indirilir.
                            if (!m_savedUser.isEmpty() && !g_renderTestMode && steamClientRoots().isEmpty())
                                QTimer::singleShot(0, this, [this, dep]() { downloadFromWorkshop(dep); });
                        }
                        continue;
                    }
                }
            }

            // Paketlenmemiş sahne (scene.json klasörde açık; ör. WE'nin varsayılan wallpaper'ları):
            // pkg_cache/<ad> bu klasöre bağ olur, gerisi .pkg'den çıkarılmış gibi işler.
            // Sahne dosyası "scene.json" ya da project.json'daki "file" (ör. audiophile.json)
            QString looseScene;
            if (pkgPath.isEmpty()) {
                const QString fileField = obj.value("file").toString();
                if (fileField.endsWith(".json", Qt::CaseInsensitive) && QFile::exists(itemPath + "/" + fileField))
                    looseScene = fileField;
                else if (QFile::exists(itemPath + "/scene.json"))
                    looseScene = "scene.json";
            }
            if (!looseScene.isEmpty()) {
                const QString link = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                     + "/pkg_cache/" + info.fileName();
                QDir().mkpath(QFileInfo(link).absolutePath());
                if (!QFileInfo::exists(link)) QFile::link(itemPath, link);
                if (QFileInfo::exists(link + "/" + looseScene)) {
                    wp["pkgPath"] = link + "/" + looseScene;
                    wp["mediaType"] = "pkg";
                    wp["extractedPath"] = link;
                    usable = true;
                }
            }

            if (usable) {
                // yukarıda paketlenmemiş sahne olarak hazırlandı
            } else if (!pkgPath.isEmpty() && QFile::exists(pkgPath)) {
                
                
                
                QString extractDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                      + "/pkg_cache/" + extractId;

                bool alreadyExtracted = QDir(extractDir).exists() && !QDir(extractDir).isEmpty();
                if (!alreadyExtracted) {
                    QString err;
                    if (!PkgExtractor::extract(pkgPath, extractDir, &err)) {
                        std::cerr << "[PKG] Çıkarma başarısız (" << info.fileName().toStdString()
                                   << "): " << err.toStdString() << std::endl;
                    }
                }

                
                QString extractedVideo;
                if (QDir(extractDir).exists()) {
                    QDirIterator itVid(extractDir, QStringList() << "*.mp4" << "*.webm" << "*.m4v",
                                        QDir::Files, QDirIterator::Subdirectories);
                    if (itVid.hasNext()) extractedVideo = itVid.next();
                }

                if (!extractedVideo.isEmpty()) {
                    
                    wp["pkgPath"] = extractedVideo;
                    wp["mediaType"] = "direct";
                    usable = true;
                } else {
                    
                    
                    
                    
                    
                    wp["pkgPath"] = pkgPath;
                    wp["mediaType"] = "pkg";
                    wp["extractedPath"] = extractDir;
                    usable = true;
                }
            } else {
                QString fileField = obj.value("file").toString();
                QString mediaPath;

                if (!fileField.isEmpty() && (fileField.endsWith(".mp4", Qt::CaseInsensitive) || 
                                             fileField.endsWith(".webm", Qt::CaseInsensitive) || 
                                             fileField.endsWith(".m4v", Qt::CaseInsensitive))) {
                    if (QFile::exists(itemPath + "/" + fileField)) {
                        mediaPath = itemPath + "/" + fileField;
                    }
                } else {
                    QDir itemDir(itemPath);
                    QStringList videoFiles = itemDir.entryList(QStringList() << "*.mp4" << "*.webm" << "*.m4v", QDir::Files);
                    if (!videoFiles.isEmpty()) mediaPath = itemDir.absoluteFilePath(videoFiles.first());
                }

                if (!mediaPath.isEmpty()) {
                    wp["pkgPath"] = mediaPath;
                    wp["mediaType"] = "direct";
                    usable = true;
                } else {
                    wp["pkgPath"] = jsonPath; 
                    wp["mediaType"] = "scene";
                    usable = true;
                }
            }

            if (!usable) continue;

            QStringList tags;
            if (obj.contains("tags")) {
                QJsonArray tagsArr = obj["tags"].toArray();
                for (const auto &tagVal : tagsArr) {
                    QString tag = tagVal.toString();
                    tags.append(tag);
                    if (!foundCategories.contains(tag)) foundCategories.append(tag);
                }
            }
            wp["tags"] = tags;
            wp["type"] = typeField.isEmpty() ? QString(wp.value("mediaType").toString() == "direct" ? "video" : "scene") : typeField;
            wp["rating"] = obj.value("contentrating").toString();
            wp["description"] = obj.value("description").toString().left(600);
            wp["added"] = info.lastModified().toSecsSinceEpoch();
            wp["animatedPreview"] = previewPath.endsWith(".gif", Qt::CaseInsensitive);
            newWallpapers.append(wp);
        }

        if (m_allWallpapers != newWallpapers || m_categories != foundCategories) {
            m_allWallpapers = newWallpapers;
            m_categories = foundCategories;
            emit categoriesChanged();
            applyLibraryFilter();
        }
    }

signals:
    void wallpapersChanged();
    void categoriesChanged();
    void downloadStatusChanged();
    void searchResultsChanged();
    void loginStatusChanged();
    void wallpaperVolumeChanged();
    void connectedScreensChanged();
    void monitorAssignmentsChanged();
    void appLanguageChanged();
    void appFontChanged();
    void interactiveScreensChanged();
    
    void interactiveModeChanged(const QString &screenName, bool enabled);
    // Bir duvar kağıdı uygulanmadan hemen ÖNCE: ilgili monitörün çıktı penceresi yoksa oluşturulsun.
    void wallpaperRequested(const QString &screenName);
    // Quickshell kendi duvar kağıdını uyguladı ("@clear"): uygulamanın çıktı pencereleri kapatılsın.
    void wallpapersCleared();
    
    
    void wallpaperReady(const QString &videoUrl, const QString &pkgPath, const QVariantMap &configData,
                         const QString &screenName);

protected:
    void timerEvent(QTimerEvent *event) override { Q_UNUSED(event); scanDirectory(false); }

private:
    
    
    
    
    
    void checkWallpaperRequest() {
        const QString reqPath = QDir::homePath() + "/.cache/qs_wallpaper_request";
        QFileInfo reqInfo(reqPath);
        if (!reqInfo.exists()) return;

        
        
        
        
        // Milisaniye hassasiyeti: Quickshell aynı saniye içinde iki istek yazarsa ikincisi de işlenir.
        // (Eski "saniye" anahtarı da dikkate alınır ki güncellemeden sonra eski istek tekrar uygulanmasın.)
        const qint64 mtimeEpoch = reqInfo.lastModified().toMSecsSinceEpoch();
        const qint64 lastProcessed = qMax(m_settings->value("misc/lastProcessedRequestMtimeMs", 0).toLongLong(),
                                          m_settings->value("misc/lastProcessedRequestMtime", 0).toLongLong() * 1000);
        if (mtimeEpoch <= lastProcessed) return; 

        QFile f(reqPath);
        if (!f.open(QIODevice::ReadOnly)) return;
        const QStringList lines = QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);
        f.close();

        
        m_settings->setValue("misc/lastProcessedRequestMtimeMs", mtimeEpoch);
        m_settings->sync();

        if (lines.isEmpty()) return;
        const QString folderPath = lines[0].trimmed();

        // "@clear": Quickshell kendi duvar kağıdını çiziyor -> bizimkini kaldır ve hatırlanan atamaları unut.
        if (folderPath == QLatin1String("@clear")) {
            clearAllWallpapers();
            return;
        }
        
        
        const QString targetScreen = lines.size() > 1 ? lines[1].trimmed() : QString();
        const QString dedupeKey = targetScreen.isEmpty() ? QStringLiteral("__ALL__") : targetScreen;

        if (folderPath.isEmpty() || folderPath == m_lastAppliedFolderByScreen.value(dedupeKey)) return;
        if (!QDir(folderPath).exists()) return;

        const QString folderId = QFileInfo(folderPath).fileName();

        for (const auto &wpVal : m_allWallpapers) {
            QVariantMap wp = wpVal.toMap();
            if (wp["id"].toString() == folderId) {
                std::cerr << "[QUICKSHELL] Klasör seçimi alındı, uygulanıyor: "
                           << folderId.toStdString()
                           << " (monitör: " << (targetScreen.isEmpty() ? QString("tümü") : targetScreen).toStdString()
                           << ")" << std::endl;
                m_lastAppliedFolderByScreen[dedupeKey] = folderPath;
                if (targetScreen.isEmpty()) {
                    applyWallpaper(wp["pkgPath"].toString(), folderId, wp["mediaType"].toString());
                } else {
                    applyWallpaperToScreen(wp["pkgPath"].toString(), folderId, wp["mediaType"].toString(), targetScreen);
                }
                return;
            }
        }

        // Kütüphane henüz taranmadıysa (uygulama az önce açıldı) istek kaybolmasın: işlendi işaretini geri al
        m_settings->setValue("misc/lastProcessedRequestMtimeMs", lastProcessed);
        m_settings->sync();
        std::cerr << "[QUICKSHELL] Seçilen klasör kütüphanede bulunamadı, "
                     "sonraki pollde tekrar denenecek (id='" << folderId.toStdString()
                   << "'). Kütüphanede kaç öğe var: " << m_allWallpapers.size() << std::endl;
        
        
        
        
    }

    void clearAllWallpapers() {
        std::cerr << "[QUICKSHELL] Quickshell kendi duvar kağıdını uyguladı, uygulama çıktıları kapatılıyor." << std::endl;
        m_lastAppliedFolderByScreen.clear();
        m_monitorWallpaperId.clear();
        m_settings->remove("monitorWallpapers"); // yeniden başlatınca eski duvar kağıdı Quickshell'in üstüne gelmesin
        m_settings->sync();
        emit monitorAssignmentsChanged();
        emit wallpapersCleared();
    }

    void loadMonitorAssignments() {
        m_settings->beginGroup("monitorWallpapers");
        for (const QString &screenName : m_settings->childKeys()) {
            m_monitorWallpaperId[screenName] = m_settings->value(screenName).toString();
        }
        m_settings->endGroup();
    }

    
    void rememberMonitorAssignment(const QString &screenName, const QString &id) {
        if (screenName.isEmpty() || id.isEmpty()) return;
        m_monitorWallpaperId[screenName] = id;
        m_settings->beginGroup("monitorWallpapers");
        m_settings->setValue(screenName, id);
        m_settings->endGroup();
        m_settings->sync();
        emit monitorAssignmentsChanged();
    }

    void loadHistory() {
        int size = m_settings->beginReadArray("history");
        for (int i = 0; i < size; ++i) {
            m_settings->setArrayIndex(i);
            m_tagHistory[m_settings->value("tag").toString()] = m_settings->value("count").toInt();
        }
        m_settings->endArray();
    }

    void updateHistory(const QString &id) {
        for (const auto &wpVal : m_allWallpapers) {
            QVariantMap wp = wpVal.toMap();
            if (wp["id"].toString() == id) {
                for (const QString &tag : wp["tags"].toStringList()) m_tagHistory[tag]++;
                break;
            }
        }
        m_settings->beginWriteArray("history");
        int i = 0;
        for (auto it = m_tagHistory.begin(); it != m_tagHistory.end(); ++it) {
            m_settings->setArrayIndex(i++);
            m_settings->setValue("tag", it.key());
            m_settings->setValue("count", it.value());
        }
        m_settings->endArray();
        m_settings->sync();
    }

    void loadInteractiveSettings() {
        m_settings->beginGroup("interactiveMode");
        for (const QString &screenName : m_settings->childKeys()) {
            m_interactiveByScreen[screenName] = m_settings->value(screenName, false).toBool();
        }
        m_settings->endGroup();
    }

    bool isRecommended(const QStringList &tags) const {
        if (m_tagHistory.isEmpty()) return true;
        for (const QString &tag : tags) {
            if (m_tagHistory.value(tag, 0) > 2) return true;
        }
        return false;
    }

    QVariantList m_allWallpapers;
    QSet<QString> m_dependencyRequested;   // bu oturumda indirilmesi istenen bağımlı öğeler
    QVariantList m_filteredWallpapers;
    QVariantList m_searchResults;
    QString m_searchQuery;
    int m_searchPage = 1;
    int m_searchTotalPages = 1;
    bool m_searchLoading = false;
    QStringList m_categories;
    QString m_currentCategory = "Hepsi";
    QString m_currentSearchQuery = "";
    QString m_appLanguage = "tr";
    QString m_appFont = "";
    QVariantMap m_interactiveByScreen;
    QString m_workshopPath;
    QByteArray m_scanSignature;   // scanDirectory(false): son taramadaki klasör imzası
    QString m_downloadStatus = "Bekleniyor...";
    QString m_loginStatus = "Bekleniyor...";
    QString m_savedUser = "";
    QString m_savedPass = "";
    bool m_isLoggedIn = false;
    bool m_offlineMode = false;
    bool m_hasSavedAccount = false;
    bool m_loginCheckInProgress = false;
    bool m_usingSteamClient = false;
    QHash<QString, qint64> m_acfStamp;   // appworkshop_431960.acf son okunduğundaki zaman/boyut
    bool m_userAskedSteamClient = false;
    QString m_steamClientAccount, m_steamClientPersona;
    qreal m_wallpaperVolume = 0.7;
    QSettings *m_settings;
    QNetworkAccessManager *m_networkManager;
    QMap<QString, int> m_tagHistory;
    QTimer *m_requestPollTimer = nullptr;
    QMap<QString, QString> m_lastAppliedFolderByScreen; 
    QStringList m_connectedScreens;
    QVariantMap m_monitorWallpaperId; 
};
// Her bağlı monitör için ayrı bir "wallpaperOutput" penceresi yaratır/yok eder,
// LayerShellQt ile o pencereyi doğru fiziksel çıkışa (wl_output) sabitler.
// Monitör takılıp çıkarıldığında pencereleri buna göre kurar/temizler; bu sayede
// ne eski duvar kağıdı ekranda asılı kalır ne de yenisi uygulanmadan kalır.
class OutputWindowManager : public QObject {
    Q_OBJECT
public:
    OutputWindowManager(QQmlEngine *qmlEngine, WallpaperManager *manager, const QString &outputQmlPath,
                         QObject *parent = nullptr)
        : QObject(parent), m_engine(qmlEngine), m_manager(manager), m_outputQmlPath(outputQmlPath) {
        connect(qApp, &QGuiApplication::screenAdded, this, &OutputWindowManager::onScreenAdded);
        connect(qApp, &QGuiApplication::screenRemoved, this, &OutputWindowManager::onScreenRemoved);

        // Pencereler istek üzerine oluşur / "@clear" ile kapanır (Quickshell'in duvar kağıdıyla çakışmasın)
        connect(m_manager, &WallpaperManager::wallpaperRequested, this, &OutputWindowManager::ensureWindow);
        connect(m_manager, &WallpaperManager::wallpapersCleared, this, &OutputWindowManager::destroyAllWindows);

        
        
        
        connect(m_manager, &WallpaperManager::interactiveModeChanged, this,
                [this](const QString &screenName, bool enabled) {
            auto it = m_windows.find(screenName);
            if (it == m_windows.end() || !it.value()) return;
            
            it.value()->setFlag(Qt::WindowTransparentForInput, !enabled);
            std::cerr << "[INTERACTIVE] '" << screenName.toStdString() << "' icin imlec etkilesimi: "
                       << (enabled ? "ACIK (tiklamalar bu monitorde artik duvar kagidina gidiyor)" : "KAPALI")
                       << std::endl;
        });
    }

    void createAll() {
        for (QScreen *screen : QGuiApplication::screens()) createForScreen(screen);
    }

private slots:
    void ensureWindow(const QString &screenName) {
        for (QScreen *s : QGuiApplication::screens()) {
            if (!screenName.isEmpty() && s->name() != screenName) continue;
            if (!m_windows.contains(s->name())) createForScreen(s, /*reapply=*/false);
        }
    }

    void destroyAllWindows() {
        for (auto it = m_windows.begin(); it != m_windows.end(); ++it) {
            if (QQuickWindow *win = it.value()) win->deleteLater();
        }
        m_windows.clear();
    }

    void onScreenAdded(QScreen *screen) {
        std::cerr << "[MONITOR] Yeni monitör algılandı: " << screen->name().toStdString() << std::endl;
        createForScreen(screen);
    }

    void onScreenRemoved(QScreen *screen) {
        const QString name = screen->name();
        std::cerr << "[MONITOR] Monitör çıkarıldı: " << name.toStdString() << std::endl;
        auto it = m_windows.find(name);
        if (it != m_windows.end()) {
            
            
            if (QQuickWindow *win = it.value()) win->deleteLater();
            m_windows.erase(it);
        }
    }

private:
    void createForScreen(QScreen *screen, bool reapply = true) {
        const QString name = screen->name();
        if (m_windows.contains(name)) return;
        // Açılışta / monitör takılınca: hatırlanan duvar kağıdı yoksa boş (siyah) bir pencere açma,
        // aksi halde Quickshell'in çizdiği duvar kağıdının üstünü kapatabilir.
        const QString rememberedId = m_manager->wallpaperIdForScreen(name);
        if (reapply && !rememberedId.isEmpty() && !m_manager->hasWallpaper(rememberedId)) {
            std::cerr << "[MONITOR] '" << name.toStdString() << "' için hatırlanan duvar kağıdı ("
                       << rememberedId.toStdString() << ") artık kütüphanede yok; pencere açılmıyor." << std::endl;
            m_manager->forgetMonitorAssignment(name);
            return;
        }
        if (reapply && rememberedId.isEmpty()) {
            std::cerr << "[MONITOR] '" << name.toStdString()
                       << "' için hatırlanan duvar kağıdı yok, pencere ilk uygulamada açılacak." << std::endl;
            return;
        }

        QQmlComponent component(m_engine, QUrl::fromLocalFile(m_outputQmlPath));
        QVariantMap initialProps;
        initialProps["screenName"] = name;
        QObject *obj = component.createWithInitialProperties(initialProps);
        if (!obj) {
            std::cerr << "[MONITOR] Çıktı penceresi oluşturulamadı (" << name.toStdString()
                       << "): " << component.errorString().toStdString() << std::endl;
            return;
        }

        auto *win = qobject_cast<QQuickWindow*>(obj);
        if (!win) {
            std::cerr << "[MONITOR] WallpaperOutput.qml kökü bir Window değil!" << std::endl;
            obj->deleteLater();
            return;
        }

        
        // Duvar kağıdı penceresi her zaman opak: alfa tamponu olmayan yüzey. Bazı çiziciler (3B sahne,
        // bloom) çerçeve tamponunun alfasına 1'den küçük yazıyor; compositor bunu saydamlık sayıp
        // arkadaki duvar kağıdını gösteriyordu (Arsenal ~0.51, Fantasy Car ~0.91 alfa: titreme).
        {
            QSurfaceFormat f = win->requestedFormat();
            f.setAlphaBufferSize(0);
            win->setFormat(f);
        }
        win->setScreen(screen);
        win->setPosition(screen->geometry().topLeft());
        win->resize(screen->size());
        win->setFlag(Qt::WindowTransparentForInput, true);

        
        
        if (m_manager->isInteractiveForScreen(name)) {
            win->setFlag(Qt::WindowTransparentForInput, false);
        }

        if (auto *layerWindow = LayerShellQt::Window::get(win)) {
            layerWindow->setScope(QStringLiteral("wallpaper-engine-studio-output"));
            layerWindow->setLayer(LayerShellQt::Window::LayerBackground);

            LayerShellQt::Window::Anchors anchors;
            anchors |= LayerShellQt::Window::AnchorTop;
            anchors |= LayerShellQt::Window::AnchorBottom;
            anchors |= LayerShellQt::Window::AnchorLeft;
            anchors |= LayerShellQt::Window::AnchorRight;
            layerWindow->setAnchors(anchors);
            layerWindow->setExclusiveZone(-1);
            layerWindow->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
            std::cerr << "[WAYLAND] '" << name.toStdString()
                       << "' için duvar kağıdı çıktı penceresi background katmanına sabitlendi." << std::endl;
        } else {
            std::cerr << "[WAYLAND] LayerShellQt::Window::get() null döndü ('" << name.toStdString()
                       << "') -- X11 altında mısın, yoksa compositor wlr-layer-shell "
                          "desteklemiyor mu, kontrol et." << std::endl;
        }

        win->show();
        m_windows[name] = win;

        // awww (Quickshell'in resim duvar kağıdı) bu pencerenin altında gizli kalır: ilk kare çizilince,
        // bütün monitörler uygulamanın penceresiyle kaplıysa kapatılır (bkz. stopAwwwIfCovered).
        {
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = connect(win, &QQuickWindow::frameSwapped, this, [this, conn]() {
                QObject::disconnect(*conn);
                QTimer::singleShot(2500, this, &OutputWindowManager::stopAwwwIfCovered);
            }, Qt::QueuedConnection);
        }

        
        
        if (reapply) {
            QPointer<WallpaperManager> guardedManager(m_manager);
            const QString screenName = name;
            QTimer::singleShot(0, this, [guardedManager, screenName]() {
                if (guardedManager) guardedManager->reapplyForScreen(screenName);
            });
        }
    }

    // Her monitörde bizim duvar kağıdı penceremiz varsa awww/swww gereksiz (altında görünmeden bellek ve
    // GPU harcar): kapat. Quickshell bir resim uyguladığında "@clear" ile pencerelerimiz kapanır ve awww'yi
    // kendisi yeniden başlatır. Kapatmamak için: WE_KEEP_AWWW=1.
    void stopAwwwIfCovered() {
        if (g_renderTestMode || qEnvironmentVariableIsSet("WE_KEEP_AWWW")) return;
        const auto screens = QGuiApplication::screens();
        if (screens.isEmpty()) return;
        for (QScreen *s : screens) {
            QQuickWindow *w = m_windows.value(s->name());
            if (!w || !w->isVisible()) return;   // bu monitörde hâlâ awww görünüyor
        }
        std::cerr << "[AWWW] Duvar kağıdı tüm monitörleri kaplıyor, awww kapatılıyor." << std::endl;
        QProcess::startDetached(QStringLiteral("sh"), {QStringLiteral("-c"),
            QStringLiteral("for b in awww swww; do command -v $b >/dev/null 2>&1 && $b kill >/dev/null 2>&1; "
                           "pkill -u \"$(id -u)\" -x ${b}-daemon >/dev/null 2>&1; done; exit 0")});
    }

    QQmlEngine *m_engine;
    WallpaperManager *m_manager;
    QString m_outputQmlPath;
    QMap<QString, QQuickWindow*> m_windows;
};

// Dışarıdan (klavye kısayolu, script, Hyprland bind vb.) kütüphane penceresini
// açıp kapatmak için bir FIFO (named pipe) dinler. Örnek kullanım:
//   echo show   > ~/.cache/wallpaper-engine-studio.ctl
//   echo hide   > ~/.cache/wallpaper-engine-studio.ctl
//   echo toggle > ~/.cache/wallpaper-engine-studio.ctl
//   echo quit   > ~/.cache/wallpaper-engine-studio.ctl
class FifoController : public QObject {
    Q_OBJECT
public:
    explicit FifoController(const QString &path, QObject *parent = nullptr)
        : QObject(parent), m_path(path) {
        // Başka bir kopya bu FIFO'yu zaten dinliyorsa (yazma ucu hemen açılabiliyorsa) ona
        // dokunma: eskiden ikinci kopya FIFO'yu silip yeniden oluşturuyor, kapanırken de
        // siliyordu; çalışan kopyanın show/hide/toggle komutları kopuyordu.
        // Yol FIFO değilse (uygulama kapalıyken "echo hide > ..." normal dosya oluşturur) yazma ucu her zaman
        // açılabildiği için eskiden "başka kopya dinliyor" sanılıp FIFO hiç kurulmuyordu: önce türü kontrol et.
        struct stat st;
        const bool isFifo = ::stat(m_path.toLocal8Bit().constData(), &st) == 0 && S_ISFIFO(st.st_mode);
        const int probe = isFifo ? ::open(m_path.toLocal8Bit().constData(), O_WRONLY | O_NONBLOCK) : -1;
        if (probe >= 0) {
            ::close(probe);
            std::cerr << "[FIFO] " << m_path.toStdString()
                       << " başka bir kopya tarafından dinleniyor; bu kopya FIFO kullanmayacak." << std::endl;
            return;
        }
        QFile::remove(m_path);
        if (::mkfifo(m_path.toLocal8Bit().constData(), 0666) != 0) {
            std::cerr << "[FIFO] mkfifo başarısız: " << m_path.toStdString() << std::endl;
            return;
        }
        openFifo();
    }

    ~FifoController() override {
        const bool owned = m_fd >= 0;
        closeFifo();
        if (owned) QFile::remove(m_path);
    }

signals:
    void commandReceived(const QString &command);

private slots:
    void onReadyRead() {
        char buf[256];
        ssize_t n = ::read(m_fd, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            const QString data = QString::fromUtf8(buf);
            for (const QString &rawLine : data.split('\n', Qt::SkipEmptyParts)) {
                const QString cmd = rawLine.trimmed().toLower();
                if (!cmd.isEmpty()) emit commandReceived(cmd);
            }
        } else {
            
            
            closeFifo();
            openFifo();
        }
    }

private:
    void openFifo() {
        m_fd = ::open(m_path.toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK);
        if (m_fd < 0) {
            std::cerr << "[FIFO] açılamadı: " << m_path.toStdString() << std::endl;
            return;
        }
        m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
        connect(m_notifier, &QSocketNotifier::activated, this, &FifoController::onReadyRead);
    }

    void closeFifo() {
        if (m_notifier) {
            m_notifier->setEnabled(false);
            m_notifier->deleteLater();
            m_notifier = nullptr;
        }
        if (m_fd >= 0) {
            ::close(m_fd);
            m_fd = -1;
        }
    }

    QString m_path;
    int m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
};

// Otomatik başlatmada (Hyprland exec-once / systemd --user) ortam değişkenleri
// çoğu zaman eksik veya compositor henüz hazır değil olur. Bu fonksiyon:
//  - XDG_RUNTIME_DIR yoksa /run/user/<uid> olarak ayarlar,
//  - WAYLAND_DISPLAY yoksa runtime dizinindeki wayland-N soketini bulur,
//  - soket görünene kadar (en fazla ~30 sn) bekler.
static bool prepareWaylandEnvironment() {
    if (qEnvironmentVariableIsEmpty("XDG_RUNTIME_DIR")) {
        qputenv("XDG_RUNTIME_DIR", QByteArray("/run/user/") + QByteArray::number(int(::getuid())));
    }
    const QString runtimeDir = QString::fromLocal8Bit(qgetenv("XDG_RUNTIME_DIR"));

    for (int attempt = 0; attempt < 60; ++attempt) {
        QString display = QString::fromLocal8Bit(qgetenv("WAYLAND_DISPLAY"));
        if (display.isEmpty()) {
            const QStringList candidates = QDir(runtimeDir).entryList(
                QStringList() << QStringLiteral("wayland-*"), QDir::System | QDir::Files, QDir::Name);
            for (const QString &c : candidates) {
                if (!c.endsWith(".lock")) { display = c; break; }
            }
            if (!display.isEmpty()) qputenv("WAYLAND_DISPLAY", display.toLocal8Bit());
        }
        if (!display.isEmpty()) {
            const QString sock = display.startsWith('/') ? display : runtimeDir + "/" + display;
            if (QFileInfo::exists(sock)) return true;
        }
        std::cerr << "[BOOT] Wayland compositor bekleniyor... (" << attempt + 1 << "/60)" << std::endl;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    return false;
}

// main.qml'in yeri: WE_QML_PATH, yoksa kurulu kopya (<önek>/share/wallpaper-engine-studio),
// o da yoksa derlemenin yapıldığı kaynak klasörü (kurmadan build/ içinden çalıştırma).
static QString resolveMainQml() {
    const QString env = qEnvironmentVariable("WE_QML_PATH");
    if (!env.isEmpty()) return env;
    const QString installed = QDir::cleanPath(QCoreApplication::applicationDirPath()
                                              + "/../share/wallpaper-engine-studio/main.qml");
    if (QFile::exists(installed)) return installed;
    return QStringLiteral(WE_SOURCE_DIR "/main.qml");
}

// Uygulama giriş noktası
int main(int argc, char *argv[]) {
#ifdef __GLIBC__
    // glibc, büyük bir blok serbest bırakılınca mmap eşiğini dinamik olarak yükseltiyor (en fazla 32 MB).
    // Sonraki büyük geçici tamponlar (doku çözme/dönüştürme: 1920×1080 RGBA = 8 MB) iş parçacığı
    // arena'larında kalıp işletim sistemine geri verilmiyordu: Scarlet Girl'de ~2 GB "boş ama tutulan"
    // bellek (RSS 2.7 GB → 0.67 GB). Eşiği 4 MB'a sabitlemek tam ekran doku tamponlarını doğrudan
    // mmap/munmap'e yönlendirir; kare başına daha küçük tamponlar arena'da yeniden kullanılır
    // (eşik çok düşükken her karedeki birkaç MB'lık ayırma mmap'e gidip CPU'yu 4 katına çıkarıyordu).
    // (Ortam değişkeni MALLOC_MMAP_THRESHOLD_ verilmişse ona dokunma.)
    if (!qEnvironmentVariableIsSet("MALLOC_MMAP_THRESHOLD_")) {
        mallopt(M_MMAP_THRESHOLD, 4 * 1024 * 1024);
        mallopt(M_TRIM_THRESHOLD, 4 * 1024 * 1024);
    }
#endif
    bool daemonMode = false;
    QStringList rawArgs;
    for (int i = 1; i < argc; ++i) rawArgs << QString::fromLocal8Bit(argv[i]);
    g_renderTestMode = rawArgs.contains("--render-test");
    // Hata ayıklama: --decode-tex <girdi.tex> <çıktı.png>  (.tex'i TexDecoder ile açıp PNG kaydeder)
    if (rawArgs.size() >= 3 && rawArgs[0] == "--decode-tex") {
        QGuiApplication app(argc, argv);
        const TexDecoder::Result r = TexDecoder::decode(rawArgs[1]);
        std::cerr << "[TEX] " << (r.success ? "ok" : "HATA") << " format=" << r.format << " flags=" << r.flags
                   << " " << r.image.width() << "x" << r.image.height() << " " << r.error.toStdString() << std::endl;
        return (r.success && r.image.save(rawArgs[2])) ? 0 : 1;
    }
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == "--daemon" || QString::fromLocal8Bit(argv[i]) == "-d") {
            daemonMode = true;
        }
    }

    // --- Otomatik başlatma için ortam hazırlığı (QGuiApplication'dan ÖNCE) ---
    if (!prepareWaylandEnvironment()) {
        std::cerr << "[BOOT] Wayland soketi bulunamadı, yine de devam ediliyor." << std::endl;
    }
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "wayland");
    // Not: LayerShellQt::Shell::useLayerShell() ÇAĞRILMIYOR. Qt 6.5+ layer-shell'i yalnızca
    // LayerShellQt::Window::get() çağrılan pencerelerde kullanır; bu çağrı tüm pencereleri
    // (kütüphane/ayarlar dahil) tam ekran layer yüzeyi yapıyordu.
    qputenv("QTWEBENGINE_DISABLE_SANDBOX", "1"); 
    // QtWebEngine'e bağlanmıyoruz: QML modülü yalnızca web wallpaper açıldığında yüklenir (WebWallpaper.qml).
    // Eklentiden başlatılabilmesi için paylaşılan OpenGL bağlamları QGuiApplication'dan ÖNCE açılmalı.
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);

    qInstallMessageHandler(customLogHandler);

    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    format.setRenderableType(QSurfaceFormat::OpenGL); 
    format.setProfile(QSurfaceFormat::CoreProfile);   
    format.setVersion(4, 3);                          
    QSurfaceFormat::setDefaultFormat(format);

    QGuiApplication app(argc, argv);
    qmlRegisterType<WeParticlesItem>("WeParticles", 1, 0, "WeParticles");
    qmlRegisterType<WePuppetItem>("WeParticles", 1, 0, "WePuppet");
    qmlRegisterType<WeSceneScripts>("WeParticles", 1, 0, "WeSceneScripts");
    qmlRegisterType<WeAudioTexture>("WeParticles", 1, 0, "WeAudioTexture");
    qmlRegisterType<WeScene3D>("WeParticles", 1, 0, "WeScene3D");
    qmlRegisterType<WeTexture>("WeParticles", 1, 0, "WeTexture");
    WeFrameClock::instance()->setFps(QSettings("wallpaper-engine", "settings").value("render/fps",
        qEnvironmentVariableIsSet("WE_FPS") ? qEnvironmentVariableIntValue("WE_FPS") : 60).toInt());
    app.setQuitOnLastWindowClosed(false); // kütüphane penceresi kapansa da duvar kağıdı çalışmaya devam etsin
    WallpaperManager manager;
    WePerformance performance;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Performance", &performance);
    engine.rootContext()->setContextProperty("WallpaperManager", &manager);
    engine.rootContext()->setContextProperty("FrameClock", WeFrameClock::instance());

    if (g_renderTestMode) {
        // Kütüphane penceresi, FIFO ve monitör pencereleri olmadan sadece render testi
        const QString qmlDir = QFileInfo(resolveMainQml()).absolutePath();
        return RenderTest::run(&engine, &manager, qmlDir + "/WallpaperOutput.qml", RenderTest::parseArgs(rawArgs));
    }

    const QString qmlPath = resolveMainQml();
    const QString outputQmlPath = QFileInfo(qmlPath).absolutePath() + "/WallpaperOutput.qml";
    const QUrl url = QUrl::fromLocalFile(qmlPath);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &app, [url](QObject *obj, const QUrl &objUrl) {
        if (!obj && url == objUrl) QCoreApplication::exit(-1);
    }, Qt::QueuedConnection);
    engine.load(url);

    const QList<QObject*> roots = engine.rootObjects();
    if (roots.isEmpty()) {
        return app.exec();
    }

    auto *libraryWindow = qobject_cast<QQuickWindow*>(roots.first());
    if (libraryWindow && !daemonMode) {
        libraryWindow->show();
    } else if (libraryWindow && daemonMode) {
    engine.rootContext()->setContextProperty("GlobalCursor", WeGlobalCursor::instance());
        libraryWindow->hide(); // main.qml'de visible: true olduğu için burada gerçekten gizle
        std::cerr << "[DAEMON] Daemon modu: GUI gizlendi, arka planda çalışılıyor." << std::endl;
    }

    
    
    
    QDir().mkpath(QDir::homePath() + "/.cache");
    const QString fifoPath = QDir::homePath() + "/.cache/wallpaper-engine-studio.ctl";
    FifoController fifoController(fifoPath);
    QObject::connect(&fifoController, &FifoController::commandReceived, &app,
                      [libraryWindow, &app](const QString &cmd) {
        std::cerr << "[FIFO] Komut alındı: " << cmd.toStdString() << std::endl;
        if (!libraryWindow) return;
        if (cmd == "show" || cmd == "open") {
            libraryWindow->show();
            libraryWindow->raise();
            libraryWindow->requestActivate();
        } else if (cmd == "hide" || cmd == "close") {
            libraryWindow->hide();
        } else if (cmd == "toggle") {
            if (libraryWindow->isVisible()) {
                libraryWindow->hide();
            } else {
                libraryWindow->show();
                libraryWindow->raise();
                libraryWindow->requestActivate();
            }
        } else if (cmd == "quit" || cmd == "exit") {
            app.quit();
        }
    });

    
    
    
    OutputWindowManager outputManager(&engine, &manager, outputQmlPath);
    outputManager.createAll();
    performance.start();

    return app.exec();
}

#include "main.moc"
