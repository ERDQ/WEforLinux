// render_test.h — "--render-test" modu: her wallpaper'ı gerçek render yolundan
// (WallpaperManager + WallpaperOutput.qml) geçirip kare yakalar ve sorunları toplar.
// Amaç tek tek wallpaper'ı "puanlamak" değil, toplu olarak neyin bozuk olduğunu görmek:
//   - çözülemeyen sahneler, siyah/boş kareler
//   - Qt/QML uyarıları (shader derleme hataları vb.)
//   - uygulamanın kendi hata satırları (transpile başarısız, doku çözülemedi, ...)
//
// Kullanım:
//   wallpaper-engine-studio --render-test [--out DIR] [--ids id1,id2] [--wait MS] [--hidden]
//                           [--project DIR ...] [--frames N --interval MS] [--all]
//
//   --out       çıktı klasörü (varsayılan ~/.cache/wallpaper-engine-studio/render-test)
//   --ids       sadece bu workshop ID'leri
//   --wait      uygulandıktan sonra kare yakalamadan önce bekleme (varsayılan 4000)
//   --project   paketlenmemiş bir sahne klasörü (tekrarlanabilir; verilirse workshop listesi atlanır),
//               ör. WE'nin projects/defaultprojects/<ad> veya assets/presets/*/preview* klasörleri
//   --frames    ana kareden sonra N-1 ek kare (PNG), --interval MS aralıkla (animasyon incelemek için)
//   --repeat    N: listeyi N kez dolaş (bellek sızıntısı / kararlılık testi)
//   --width     sabit pencere genişliği (WE Pop-out penceresiyle aynı boyut için, ör. --width 1920 --height 1058)
//   WE_RENDER_TEST_SCREEN=HEADLESS-1 (ortam değişkeni): test yüzeyini o ekranda aç
//   --height    pencere yüksekliği (varsayılan 720), ör. WE penceresiyle piksel karşılaştırması için 1058
//   --mouse     x,y imleç konumu (0..1), parallax/imleç etkilerini denemek için
//   --all       video wallpaper'ları da dahil et (varsayılan: sadece sahne/pkg)
//   --hidden    pencereyi göstermeden render etmeyi dene (çoğu durumda kare siyah çıkar)
//
// Çıktı: report.html (kareler + sorunlar), results.tsv, issues.tsv (tüm sorun satırları,
// "hangi hata kaç wallpaper'da" sayımı için).
#pragma once

#include <QImage>
#include <QScreen>
#include <QGuiApplication>
#include <QSurfaceFormat>
#include <QQuickWindow>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QEventLoop>
#include <QTimer>
#include <QFile>
#include <QDir>
#include <QTextStream>
#include <QMap>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QFileInfo>
#include <QDirIterator>
#include <LayerShellQt/Window>
#include <cmath>
#include <iostream>
#include <sstream>
#include <streambuf>

namespace RenderTest {

struct Options {
    QString outDir;
    QStringList ids;
    int waitMs = 4000;
    bool hidden = false;
    bool all = false;
    QStringList projects;
    int frames = 1;
    int intervalMs = 250;
    int width = 0;         // --width W: sabit pencere genişliği (WE Pop-out ile birebir karşılaştırma); 0 = canvas oranı
    int height = 720;      // --height H: pencere yüksekliği (genişlik canvas oranından); bulanıklık karşılaştırması için
    double mouseX = 0.5, mouseY = 0.5;
    bool click = false;    // --click: beklemenin ortasında imleç konumunda sol tık (script cursorDown/Up/Click)
    int repeat = 1;        // --repeat N: listeyi N kez dolaş (bellek/kararlılık testi)   // --mouse x,y (0..1): parallax/imleç etkilerini denemek için
};

inline Options parseArgs(const QStringList &args) {
    Options o;
    o.outDir = QDir::homePath() + "/.cache/wallpaper-engine-studio/render-test";
    for (int i = 0; i < args.size(); ++i) {
        const QString a = args[i];
        if (a == "--out" && i + 1 < args.size()) o.outDir = args[++i];
        else if (a == "--ids" && i + 1 < args.size()) o.ids = args[++i].split(',', Qt::SkipEmptyParts);
        else if (a == "--wait" && i + 1 < args.size()) o.waitMs = args[++i].toInt();
        else if (a == "--hidden") o.hidden = true;
        else if (a == "--all") o.all = true;
        else if (a == "--project" && i + 1 < args.size()) o.projects << args[++i];
        else if (a == "--width" && i + 1 < args.size()) o.width = qBound(0, args[++i].toInt(), 3840);
        else if (a == "--height" && i + 1 < args.size()) o.height = qBound(120, args[++i].toInt(), 2160);
        else if (a == "--frames" && i + 1 < args.size()) o.frames = qMax(1, args[++i].toInt());
        else if (a == "--interval" && i + 1 < args.size()) o.intervalMs = qMax(16, args[++i].toInt());
        else if (a == "--repeat" && i + 1 < args.size()) o.repeat = qMax(1, args[++i].toInt());
        else if (a == "--click") o.click = true;
        else if (a == "--mouse" && i + 1 < args.size()) {
            const QStringList xy = args[++i].split(',');
            o.mouseX = xy.value(0).toDouble(); o.mouseY = xy.value(1, "0.5").toDouble();
        }
    }
    return o;
}

// Bu wallpaper uygulanırken toplanan sorun satırları (Qt uyarıları + uygulamanın stderr satırları)
inline QStringList &currentIssues() { static QStringList w; return w; }

inline void messageHandler(QtMsgType type, const QMessageLogContext &, const QString &msg) {
    if ((type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg) && currentIssues().size() < 300)
        currentIssues() << "[Qt] " + msg;
    if (type != QtDebugMsg) std::cerr << "[QT] " << msg.toStdString() << std::endl;
}

// std::cerr'e yazılanları hem terminale geçirir hem de hata gibi görünen satırları toplar
class IssueTee : public std::streambuf {
public:
    explicit IssueTee(std::streambuf *orig) : m_orig(orig) {}
protected:
    int overflow(int c) override {
        if (c == EOF) return 0;
        m_orig->sputc(char(c));
        if (c == '\n') { flushLine(); } else m_line.push_back(char(c));
        return c;
    }
    std::streamsize xsputn(const char *s, std::streamsize n) override {
        for (std::streamsize i = 0; i < n; ++i) overflow(s[i]);
        return n;
    }
private:
    void flushLine() {
        const QString l = QString::fromStdString(m_line);
        m_line.clear();
        static const QRegularExpression bad(
            R"(başarısız|açılamadı|bulunamadı|kullanılamadı|çözülemedi|desteklenmiyor|Atlandı|hata|error|failed)",
            QRegularExpression::CaseInsensitiveOption);
        if (!l.startsWith("[RENDER-TEST]") && !l.startsWith("[QT]") && bad.match(l).hasMatch()
            && currentIssues().size() < 300)
            currentIssues() << l.trimmed();
    }
    std::streambuf *m_orig;
    std::string m_line;
};

inline void waitMs(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

struct Row {
    QString id, title, type, flags, renderRel;
    QStringList issues;
};

// Sorun satırını sayılabilir bir "sınıfa" indirger (yollar, sayılar, ID'ler atılır)
inline QString issueClass(QString s) {
    s.replace(QRegularExpression(R"(/[^\s:'"()]+)"), "<yol>");
    s.replace(QRegularExpression(R"(\b\d+(\.\d+)?\b)"), "N");
    s.replace(QRegularExpression(R"('[^']*')"), "'…'");
    return s.left(160);
}

inline void writeReport(const Options &o, const QList<Row> &rows) {
    QFile tsv(o.outDir + "/results.tsv");
    if (tsv.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream t(&tsv);
        t << "id\ttype\tflags\tissues\ttitle\n";
        for (const Row &r : rows)
            t << r.id << '\t' << r.type << '\t' << r.flags << '\t' << r.issues.size() << '\t'
              << QString(r.title).replace('\t', ' ') << '\n';
    }
    // Hangi sorun sınıfı kaç wallpaper'da: en çok etkileyenden başlayarak
    QMap<QString, QSet<QString>> byClass;
    QFile is(o.outDir + "/issues.tsv");
    if (is.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream t(&is);
        t << "id\tissue\n";
        for (const Row &r : rows)
            for (const QString &i : r.issues) {
                t << r.id << '\t' << QString(i).replace('\t', ' ') << '\n';
                byClass[issueClass(i)].insert(r.id);
            }
    }
    QList<QPair<int, QString>> classes;
    for (auto it = byClass.begin(); it != byClass.end(); ++it) classes << qMakePair(int(it.value().size()), it.key());
    std::sort(classes.begin(), classes.end(), [](auto &a, auto &b) { return a.first > b.first; });

    QFile html(o.outDir + "/report.html");
    if (!html.open(QIODevice::WriteOnly | QIODevice::Text)) return;
    QTextStream h(&html);
    h << "<!doctype html><meta charset=utf-8><title>Render Test</title><style>"
         "body{font:14px system-ui;background:#16181c;color:#ddd;margin:16px}"
         "table{border-collapse:collapse;width:100%}td,th{border-bottom:1px solid #333;padding:6px;vertical-align:top;text-align:left}"
         "img{width:360px;display:block;background:#000}.f{color:#f96;font-weight:600}"
         "pre{white-space:pre-wrap;font-size:11px;color:#aaa;max-width:640px}"
         "</style><h2>Render Test</h2><p>" << rows.size() << " wallpaper</p>";
    h << "<h3>En sık sorunlar (etkilenen wallpaper sayısı)</h3><pre>";
    for (int i = 0; i < classes.size() && i < 40; ++i)
        h << QString::number(classes[i].first).rightJustified(4) << "  " << classes[i].second.toHtmlEscaped() << "\n";
    h << "</pre><table><tr><th>Wallpaper</th><th>Render</th><th>Sorunlar</th></tr>";
    for (const Row &r : rows) {
        h << "<tr><td><b>" << r.title.toHtmlEscaped() << "</b><br>" << r.id << "<br>" << r.type;
        if (!r.flags.isEmpty()) h << "<br><span class=f>" << r.flags.toHtmlEscaped() << "</span>";
        h << "</td><td>" << (r.renderRel.isEmpty() ? "—" : "<img loading=lazy src='" + r.renderRel + "'>")
          << "</td><td><pre>" << r.issues.join("\n").left(6000).toHtmlEscaped() << "</pre></td></tr>\n";
    }
    h << "</table>";
}

// Ana giriş. engine'e "WallpaperManager" context property'si zaten verilmiş olmalı.
template <typename Manager>
int run(QQmlEngine *engine, Manager *manager, const QString &outputQmlPath, const Options &o) {
    QDir().mkpath(o.outDir + "/img");
    qInstallMessageHandler(messageHandler);
    IssueTee tee(std::cerr.rdbuf());
    std::streambuf *origCerr = std::cerr.rdbuf(&tee);

    // Pencere ekranın kimliğiyle DEĞİL, ayrı bir adla oluşturulur; wallpaperReady sinyali de
    // başka bir adla yayılır ki QML'deki crossfade/grabToImage yolu devreye girmesin
    // (gizli/yeni pencerede grabToImage hiç dönmeyebiliyor). Özellikleri biz set ediyoruz.
    const QString signalTarget = "__render_test__";
    QQmlComponent component(engine, QUrl::fromLocalFile(outputQmlPath));
    QObject *obj = component.createWithInitialProperties({{"screenName", QString("render-test-window")}});
    auto *win = qobject_cast<QQuickWindow *>(obj);
    if (!win) {
        std::cerr.rdbuf(origCerr);
        std::cerr << "[RENDER-TEST] WallpaperOutput.qml oluşturulamadı: " << component.errorString().toStdString() << std::endl;
        return 2;
    }

    QObject::connect(manager, &Manager::wallpaperReady, win,
                     [win, signalTarget](const QString &videoUrl, const QString &pkgPath, const QVariantMap &cfg, const QString &target) {
        if (target != signalTarget) return;
        win->setProperty("currentWallpaperFolder", "file://" + pkgPath);
        win->setProperty("currentWallpaperVideo", videoUrl);
        win->setProperty("activeConfig", cfg);
        if (!videoUrl.isEmpty() && !videoUrl.contains(".html"))
            if (QObject *player = win->findChild<QObject *>("player")) QMetaObject::invokeMethod(player, "play");
    });

    QList<Row> rows;
    QVariantList all = manager->allWallpapers();
    QMap<QString, QString> sceneDirs;   // id -> scene.json'un bulunduğu klasör (--project için)
    if (!o.projects.isEmpty()) {
        // Paketlenmemiş sahne: uygulama sahneyi pkg_cache/<ad> altında arıyor; oraya klasöre
        // işaret eden bir sembolik bağ koyup normal "pkg" yolundan geçiriyoruz.
        all.clear();
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/pkg_cache";
        QDir().mkpath(cache);
        for (const QString &dirArg : o.projects) {
            const QString dir = QFileInfo(dirArg).absoluteFilePath();
            // Üst klasör adı da eklenir: WE presets'te birçok sahnenin adı aynı ("preview" vb.)
            const QString name = QFileInfo(QFileInfo(dir).path()).fileName() + "_" + QFileInfo(dir).fileName();
            const QString link = cache + "/" + name;
            if (QFileInfo(link).isSymLink() && QFileInfo(link).symLinkTarget() != dir) QFile::remove(link);
            if (!QFileInfo::exists(link)) QFile::link(dir, link);
            QString title = name;
            QFile pj(dir + "/project.json");
            if (pj.open(QIODevice::ReadOnly)) title = QJsonDocument::fromJson(pj.readAll()).object().value("title").toString(name);
            // pkgPath bağ üzerinden: uygulama sahne klasörünü pkgPath'in üst klasör adından türetiyor
            all << QVariantMap{{"id", name}, {"title", title}, {"pkgPath", link + "/scene.json"}, {"mediaType", "pkg"}};
            sceneDirs[name] = dir;
        }
    }
    int idx = 0;
    {
        const QVariantList once = all;
        for (int r = 1; r < o.repeat; ++r) all += once;
    }
    for (const QVariant &v : all) {
        const QVariantMap wp = v.toMap();
        const QString id = wp.value("id").toString();
        if (!o.ids.isEmpty() && !o.ids.contains(id)) continue;
        if (!o.all && o.ids.isEmpty() && wp.value("mediaType").toString() == "direct") continue;
        ++idx;
        Row row;
        row.id = id;
        row.title = wp.value("title").toString();
        row.type = wp.value("mediaType").toString();

        // Pencere sahne canvas'ının oranında (720 yükseklik); bilinmiyorsa 16:9
        const int hh = o.height;
        QSize size(qRound(hh * 16.0 / 9.0), hh);
        {
            const QString sceneDir = sceneDirs.contains(id) ? sceneDirs.value(id)
                : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/pkg_cache/" + id;
            QFile sf(sceneDir + "/scene.json");
            if (sf.open(QIODevice::ReadOnly)) {
                const QJsonObject op = QJsonDocument::fromJson(sf.readAll()).object().value("general").toObject()
                                           .value("orthogonalprojection").toObject();
                const double cw = op.value("width").toDouble(), ch = op.value("height").toDouble();
                if (cw > 0 && ch > 0) size = QSize(qBound(240, qRound(double(hh) * cw / ch), 3840), hh);
            }
        }
        if (o.width > 0) size.setWidth(o.width);
        win->setTitle(QStringLiteral("WE Render Test"));   // pencere kuralıyla sanal monitöre yollanabilsin
        if (!win->isVisible()) {   // gerçek çıktı penceresiyle aynı: alfa tamponu yok (opak yüzey)
            QSurfaceFormat f = win->requestedFormat();
            f.setAlphaBufferSize(0);
            win->setFormat(f);
        }
        win->resize(size);
        win->setMinimumSize(size);
        win->setMaximumSize(size);
        if (!o.hidden && !win->isVisible()) {
            // Test penceresi kullanıcının pencerelerinin önüne çıkıp çalışmayı bölmesin:
            // Wayland'de layer-shell "bottom" katmanına koy (masaüstünde, pencerelerin arkasında).
            // WE_RENDER_TEST_SCREEN=<çıkış adı>: test yüzeyi o ekranda açılır (ör. sanal HEADLESS-1;
            // kullanıcının ekranına hiç dokunmadan test). Verilmezse odaktaki ekran.
            const QString wantScreen = qEnvironmentVariable("WE_RENDER_TEST_SCREEN");
            if (!wantScreen.isEmpty()) {
                bool found = false;
                for (QScreen *sc : QGuiApplication::screens())
                    if (sc->name() == wantScreen) { win->setScreen(sc); win->setPosition(sc->geometry().topLeft()); found = true; break; }
                if (!found) {
                    QStringList names;
                    for (QScreen *sc : QGuiApplication::screens()) names << sc->name();
                    std::cerr << "[RENDER-TEST] ekran bulunamadı: " << wantScreen.toStdString() << " (var: "
                              << names.join(", ").toStdString() << ")" << std::endl;
                }
                std::cerr << "[RENDER-TEST] ekran: " << (win->screen() ? win->screen()->name().toStdString() : "?")
                          << " handle=" << (win->handle() ? "var" : "yok") << std::endl;
            }
            if (auto *lw = LayerShellQt::Window::get(win)) {
                if (!wantScreen.isEmpty()) lw->setWantsToBeOnActiveScreen(false);   // QWindow::screen() kullanılsın
                lw->setScope(QStringLiteral("wallpaper-engine-studio-render-test"));
                lw->setLayer(LayerShellQt::Window::LayerBottom);
                lw->setAnchors(LayerShellQt::Window::Anchors());
                lw->setExclusiveZone(0);
                lw->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
            }
            win->setFlag(Qt::WindowTransparentForInput, true);
            win->show();
        }

        std::cerr << "[RENDER-TEST] (" << idx << ") " << id.toStdString() << " " << row.title.toStdString() << std::endl;
        win->setProperty("activeConfig", QVariantMap());
        win->setProperty("currentWallpaperVideo", QString());
        waitMs(200);
        currentIssues().clear();
        win->setProperty("mouseXFrac", o.mouseX);
        win->setProperty("mouseYFrac", o.mouseY);
        manager->applyWallpaperToScreen(wp.value("pkgPath").toString(), id, row.type, signalTarget);
        if (o.click) {
            // Sahnenin script motoruna doğrudan sol tık gönder (tuval koordinatı, y yukarı)
            waitMs(o.waitMs / 2);
            const QVariantMap cfg = win->property("activeConfig").toMap();
            const double cw = cfg.value("_sceneCanvasW").toDouble(), ch = cfg.value("_sceneCanvasH").toDouble();
            for (QObject *sc : win->findChildren<QObject *>())
                if (sc->inherits("WeSceneScripts"))
                    for (const char *ev : {"cursorDown", "cursorUp", "cursorClick"})
                        QMetaObject::invokeMethod(sc, "cursorEvent", Q_ARG(QString, QString::fromLatin1(ev)),
                                                  Q_ARG(double, o.mouseX * cw), Q_ARG(double, ch - o.mouseY * ch),
                                                  Q_ARG(double, o.mouseX), Q_ARG(double, 1 - o.mouseY));
            std::cerr << "[RENDER-TEST] sol tık gönderildi" << std::endl;
            waitMs(o.waitMs - o.waitMs / 2);
        } else {
            waitMs(o.waitMs);
        }

        const QImage render = win->grabWindow().convertToFormat(QImage::Format_RGB32);
        if (render.isNull()) row.flags += "KARE YAKALANAMADI ";
        else {
            const QString rr = "img/" + id + "_render.jpg";
            render.save(o.outDir + "/" + rr, "JPG", 85);
            row.renderRel = rr;
            // Siyah / tek renk kare tespiti (küçültülmüş görüntüde parlaklık sapması)
            const QImage sm = render.scaled(64, 36, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            double sum = 0, sum2 = 0;
            for (int y = 0; y < sm.height(); ++y) for (int x = 0; x < sm.width(); ++x) {
                const QRgb p = sm.pixel(x, y);
                const double l = (0.299 * qRed(p) + 0.587 * qGreen(p) + 0.114 * qBlue(p)) / 255.0;
                sum += l; sum2 += l * l;
            }
            const double n = sm.width() * sm.height(), mean = sum / n, sd = std::sqrt(qMax(0.0, sum2 / n - mean * mean));
            if (sd < 0.01) row.flags += mean < 0.03 ? "SİYAH/BOŞ " : "DÜZ RENK ";
        }
        for (int k = 1; k < o.frames; ++k) {
            waitMs(o.intervalMs);
            win->grabWindow().save(o.outDir + QString("/img/%1_render_%2.png").arg(id).arg(k, 3, 10, QChar('0')), "PNG");
        }
        if (row.type == "scene") {
            // "scene" türü: uygulama içinde index.html bulursa web wallpaper olarak açıyor
            const QString dir = QFileInfo(wp.value("pkgPath").toString()).absolutePath();
            QDirIterator it(dir, {"index.html"}, QDir::Files, QDirIterator::Subdirectories);
            if (!it.hasNext()) row.flags += "DESTEKLENMEYEN SCENE ";
            else row.type = "web";
        }
        // Sahne hiç çözülemediyse uygulama yedek olarak preview görselini gösteriyor
        if (row.type == "pkg") {
            const QVariantMap cfg = win->property("activeConfig").toMap();
            // 3B model sahneleri WeScene3D ile çiziliyorsa (ready) çözülmüş sayılır
            bool scene3dReady = false;
            for (QQuickItem *ch : win->findChildren<QQuickItem *>())
                if (ch->inherits("WeScene3D") && ch->property("ready").toBool()) { scene3dReady = true; break; }
            if (cfg.value("_sceneLayers").toList().isEmpty() && cfg.value("_particleSystems").toList().isEmpty() && !scene3dReady)
                row.flags += "SAHNE ÇÖZÜLEMEDİ ";
        }
        row.issues = currentIssues();
        row.issues.removeDuplicates();
        std::cerr << "[RENDER-TEST]   sorun " << row.issues.size() << " " << row.flags.toStdString() << std::endl;
        rows << row;
    }
    writeReport(o, rows);
    std::cerr.rdbuf(origCerr);
    std::cerr << "[RENDER-TEST] Rapor: " << (o.outDir + "/report.html").toStdString() << std::endl;
    win->deleteLater();
    return 0;
}

} // namespace RenderTest
