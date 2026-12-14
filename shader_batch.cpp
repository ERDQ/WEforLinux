#include <QGuiApplication>
#include <QDir>
#include <QStandardPaths>
#include <QProcess>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <iostream>
#ifndef HELPERS
#define HELPERS "helpers.h"
#endif
#include HELPERS

static QString readFile(const QString &p) { QFile f(p); if (!f.open(QIODevice::ReadOnly)) return QString(); return QString::fromUtf8(f.readAll()); }

int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    if (argc < 2) { std::cerr << "kullanım: shader_batch <WE assets klasörü> [efekt]\n"; return 2; }
    const QString assets = argv[1];
    const QString onlyEffect = argc > 2 ? argv[2] : QString();
    QDir effDir(assets + "/effects");
    int total = 0, ok = 0;
    QMap<QString, int> errClass;
    QStringList failures;

    for (const QString &e : effDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!onlyEffect.isEmpty() && e != onlyEffect) continue;
        const QString eroot = assets + "/effects/" + e;
        const QJsonObject eff = QJsonDocument::fromJson(readFile(eroot + "/effect.json").toUtf8()).object();
        const QJsonArray passes = eff.value("passes").toArray();
        int pi = 0;
        for (const QJsonValue &pv : passes) {
            ++pi;
            const QString matRel = pv.toObject().value("material").toString();
            if (matRel.isEmpty()) continue;   // "command" pass'i (copy vb.): shader yok, test dışı
            // Materyal yolu efekt klasörüne göre (yerleşik efektler) ya da paket köküne göre
            // (workshop paketleri: "materials/effects/x.json") yazılmış olabilir; ikisini de dene.
            QString matText = readFile(eroot + "/" + matRel);
            if (matText.isEmpty()) matText = readFile(assets + "/" + matRel);
            const QJsonArray matPasses = QJsonDocument::fromJson(matText.toUtf8()).object().value("passes").toArray();
            if (matPasses.isEmpty()) { failures << QString("%1 pass%2: MATERYAL YOK/OKUNAMADI (%3)").arg(e).arg(pi).arg(matRel); ++total; errClass["materyal yok"]++; continue; }
            const QJsonObject mp = matPasses.first().toObject();
            const QString shader = mp.value("shader").toString();
            if (shader.isEmpty()) { failures << QString("%1 pass%2: materyalde shader alanı yok").arg(e).arg(pi); ++total; errClass["shader alanı yok"]++; continue; }
            QString vert = readFile(eroot + "/shaders/" + shader + ".vert");
            QString frag = readFile(eroot + "/shaders/" + shader + ".frag");
            if (vert.isEmpty()) vert = readFile(assets + "/shaders/" + shader + ".vert");
            if (frag.isEmpty()) frag = readFile(assets + "/shaders/" + shader + ".frag");
            if (vert.isEmpty()) vert = readFile(qEnvironmentVariable("WE_ASSETS", assets) + "/shaders/" + shader + ".vert");
            if (frag.isEmpty()) frag = readFile(qEnvironmentVariable("WE_ASSETS", assets) + "/shaders/" + shader + ".frag");
            if (vert.isEmpty() || frag.isEmpty()) { failures << QString("%1/%2 pass%3: SHADER DOSYASI YOK (%4)").arg(e, shader).arg(pi).arg(shader); ++total; errClass["kaynak yok"]++; continue; }

            // varyantlar: (0) sadece [COMBO] varsayılanları, (1) combo'lu tüm sampler'lar bağlı,
            // (2+) 1'in üstüne her combo'yu sırayla 0..3 (BLENDMODE için ek değerler) yapma taraması
            struct Var { int base; QString combo; int value; };
            QVector<Var> vars; vars << Var{0, "", 0} << Var{1, "", 0};
            if (qEnvironmentVariableIsSet("SWEEP")) {
                // Geçerli değerler: [COMBO] satırındaki "options" (yoksa 0/1)
                QMap<QString, QList<int>> valid;
                static const QRegularExpression cre(R"RX(//\s*\[COMBO\]\s*(\{[^\r\n]*\}))RX");
                for (const QString &src : {vert, frag}) {
                    auto it = cre.globalMatch(src);
                    while (it.hasNext()) {
                        const QJsonObject o = QJsonDocument::fromJson(it.next().captured(1).toUtf8()).object();
                        const QString name = o.value("combo").toString();
                        if (name.isEmpty() || valid.contains(name)) continue;
                        QList<int> vals;
                        const QJsonObject opts = o.value("options").toObject();
                        for (auto oi = opts.begin(); oi != opts.end(); ++oi) vals << oi.value().toInt();
                        if (vals.isEmpty()) vals = {0, 1};
                        valid[name] = vals;
                    }
                }
                const auto defs = ShaderTranspiler::parseComboDefaults(vert, frag);
                for (auto it = valid.begin(); it != valid.end(); ++it) {
                    QList<int> vals = it.value();
                    if (it.key() == "BLENDMODE") vals = {0, 9, 31, 32};
                    for (int v : vals) if (v != defs.value(it.key(), -1)) vars << Var{1, it.key(), v};
                }
            }
            for (int variant = 0; variant < vars.size(); ++variant) {
                ++total;
                QMap<QString, int> samplerCombos;
                static const QRegularExpression sre(R"RX(uniform\s+sampler2D\s+\w+\s*;[^\n]*"combo"\s*:\s*"(\w+)")RX");
                for (const QString &src : {vert, frag}) {
                    auto it = sre.globalMatch(src);
                    while (it.hasNext()) samplerCombos[it.next().captured(1)] = vars[variant].base;
                }
                QJsonObject inst;
                if (!vars[variant].combo.isEmpty()) inst[vars[variant].combo] = vars[variant].value;
                const auto combos = ShaderTranspiler::buildCombos(vert, frag, samplerCombos, mp.value("combos").toObject(), inst);
                auto tr = ShaderTranspiler::transpile(vert, frag, combos, QStringList() << (eroot + "/shaders") << (assets + "/shaders")
                    << (qEnvironmentVariable("WE_ASSETS", assets) + "/shaders"));   // WE_ASSETS: workshop klasörleri için ortak include/shader yolu
                QString err;
                QString label = QString("%1/%2 pass%3 [%4=%5 base%6]").arg(e, shader).arg(pi).arg(vars[variant].combo).arg(vars[variant].value).arg(vars[variant].base);
                if (!tr.success) { err = "transpile: " + tr.error; }
                else {
                    QString qe;
                    if (ShaderTranspiler::compileWithQsb(tr.vertGlsl, "vert", &qe).isEmpty()) err = "VERT " + qe;
                    else if (ShaderTranspiler::compileWithQsb(tr.fragGlsl, "frag", &qe).isEmpty()) err = "FRAG " + qe;
                }
                const QString dumpDir = qEnvironmentVariable("WE_DUMP");
                const bool dumpAll = qEnvironmentVariableIsSet("WE_DUMP_ALL");   // başarılıları da yaz
                if (err.isEmpty() && !dumpAll) { ++ok; continue; }
                if (!dumpDir.isEmpty() && tr.success) {
                    QDir().mkpath(dumpDir);
                    QString base = label;
                    base.replace(QRegularExpression("[^A-Za-z0-9_.=-]+"), "_");
                    for (const auto &pr : {qMakePair(QString(".vert"), tr.vertGlsl), qMakePair(QString(".frag"), tr.fragGlsl)}) {
                        QFile df(dumpDir + "/" + base + pr.first);
                        if (df.open(QIODevice::WriteOnly)) df.write(pr.second.toUtf8());
                    }
                }
                if (err.isEmpty()) { ++ok; continue; }
                // hata sınıfı: ilk ERROR satırı, satır numaraları ve tırnak içi adlar normalize
                QString first;
                for (const QString &ln : err.split('\n')) if (ln.contains("ERROR:") || ln.startsWith("transpile")) { first = ln; break; }
                first.replace(QRegularExpression(R"(ERROR: [^ ]*:\d+:)"), "ERROR:");
                first.replace(QRegularExpression(R"(ERROR: :\d+:)"), "ERROR:");
                first.replace(QRegularExpression(R"('\w+' : not allowed)"), "'X' : not allowed");
                errClass[err.left(4) + " " + first.simplified().left(140)]++;
                failures << label + " :: " + err.left(4) + " " + first.simplified().left(200);
            }
        }
    }
    std::cout << "TOPLAM " << total << "  BASARILI " << ok << "  BASARISIZ " << (total - ok) << std::endl;
    std::cout << "---- hata sınıfları ----" << std::endl;
    QList<QPair<int, QString>> sorted;
    for (auto it = errClass.begin(); it != errClass.end(); ++it) sorted << qMakePair(it.value(), it.key());
    std::sort(sorted.begin(), sorted.end(), [](auto &a, auto &b) { return a.first > b.first; });
    for (auto &p : sorted) std::cout << p.first << "  " << p.second.toStdString() << std::endl;
    std::cout << "---- başarısız liste ----" << std::endl;
    for (const QString &f : failures) std::cout << f.toStdString() << std::endl;
    return 0;
}
