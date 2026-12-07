#pragma once

// Bu dosya, moc (Qt Meta-Object Compiler) ile ilgisi olmayan sade C++ yardimci
// siniflarini icerir: PkgExtractor, TexDecoder, ShaderTranspiler ve customLogHandler.
// Bunlar Q_OBJECT / sinyal-slot KULLANMAZ. main.cpp icinde tek parca halindeyken
// moc, bu blok icindeki bir yerde (buyuk/karmasik regex + raw string kombinasyonu)
// takilip WallpaperManager sinifini SESSIZCE atliyordu (derleme hatasi vermeden,
// sadece linker asamasinda "undefined reference to vtable/sinyaller" olarak ortaya
// cikan bir bug). Bu siniflari ayri bir header dosyasina tasimak, moc'un main.cpp'yi
// tararken bu bloga hic girmemesini saglayarak sorunu kalici olarak cozer.

#include <QString>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDirIterator>
#include <QDataStream>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QVariantMap>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>
#include <QDebug>
#include <QCryptographicHash>
#include <QImage>
#include <QLibraryInfo>
#include <zlib.h>
#include <iostream>
#include <cstring>
#include <functional>
#include <QPair>
#include <QVector>


inline void customLogHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg) {
    Q_UNUSED(context);
    std::string prefix;
    switch (type) {
        case QtDebugMsg:   prefix = "[DEBUG] => "; break;
        case QtInfoMsg:    prefix = "[INFO]  => "; break;
        case QtWarningMsg: prefix = "[WARN]  => "; break;
        case QtCriticalMsg:prefix = "[CRIT]  => "; break;
        case QtFatalMsg:   prefix = "[FATAL] => "; break;
    }
    std::cerr << prefix << msg.toStdString() << std::endl;
}

// .pkg konteyner açar
class PkgExtractor {
public:
    struct Entry {
        QString path;
        qint32 offset = 0;
        qint32 length = 0;
    };

    
    
    static bool extract(const QString &pkgPath, const QString &outputDir, QString *errorOut = nullptr) {
        QFile file(pkgPath);
        if (!file.open(QIODevice::ReadOnly)) {
            if (errorOut) *errorOut = "Dosya açılamadı: " + pkgPath;
            return false;
        }

        QDataStream stream(&file);
        stream.setByteOrder(QDataStream::LittleEndian);

        QString magic = readLengthPrefixedString(stream);
        if (stream.status() != QDataStream::Ok || !magic.startsWith("PKGV")) {
            if (errorOut) *errorOut = "Geçersiz veya tanınmayan PKG imzası: '" + magic + "'";
            return false;
        }

        qint32 entryCount = 0;
        stream >> entryCount;

        
        
        if (stream.status() != QDataStream::Ok || entryCount < 0 || entryCount > 100000) {
            if (errorOut) *errorOut = "Şüpheli entry sayısı: " + QString::number(entryCount);
            return false;
        }

        QVector<Entry> entries;
        entries.reserve(entryCount);

        for (int i = 0; i < entryCount; ++i) {
            Entry e;
            e.path = readLengthPrefixedString(stream);
            stream >> e.offset;
            stream >> e.length;

            if (stream.status() != QDataStream::Ok) {
                if (errorOut) *errorOut = "Entry tablosu okunurken hata (index " + QString::number(i) + ")";
                return false;
            }
            entries.append(e);
        }

        
        const qint64 dataStart = file.pos();

        if (!QDir().mkpath(outputDir)) {
            if (errorOut) *errorOut = "Çıktı klasörü oluşturulamadı: " + outputDir;
            return false;
        }

        int extracted = 0;
        for (const Entry &e : entries) {
            if (e.offset < 0 || e.length < 0) continue;

            
            QString safePath = e.path;
            safePath.replace('\\', '/');
            if (safePath.startsWith('/') || safePath.contains("..")) {
                std::cerr << "[PKG] Şüpheli path atlandı: " << safePath.toStdString() << std::endl;
                continue;
            }

            const QString outPath = outputDir + "/" + safePath;
            const QFileInfo fi(outPath);
            if (!QDir().mkpath(fi.absolutePath())) continue;

            if (!file.seek(dataStart + e.offset)) continue;
            const QByteArray data = file.read(e.length);
            if (data.size() != e.length) {
                std::cerr << "[PKG] Eksik veri: " << safePath.toStdString() << std::endl;
                continue;
            }

            QFile outFile(outPath);
            if (outFile.open(QIODevice::WriteOnly)) {
                outFile.write(data);
                outFile.close();
                ++extracted;
            }
        }

        std::cerr << "[PKG] " << extracted << "/" << entries.size()
                   << " dosya çıkarıldı -> " << outputDir.toStdString() << std::endl;
        return extracted > 0;
    }

private:
    static QString readLengthPrefixedString(QDataStream &stream) {
        qint32 len = 0;
        stream >> len;
        if (stream.status() != QDataStream::Ok || len < 0 || len > 10 * 1024 * 1024) {
            stream.setStatus(QDataStream::ReadCorruptData);
            return QString();
        }
        QByteArray buf(len, Qt::Uninitialized);
        int read = stream.readRawData(buf.data(), len);
        if (read != len) {
            stream.setStatus(QDataStream::ReadCorruptData);
            return QString();
        }
        return QString::fromUtf8(buf);
    }
};

// .tex dosyalarını görüntüye çözer
// WE .tex format kodları (bkz. Almamu/linux-wallpaperengine docs/textures/TEXTURE_FORMAT.md):
//   0 => ARGB8888, 4 => DXT5, 6 => DXT3, 7 => DXT1, 8 => RG88, 9 => R8
class TexDecoder {
public:
    struct Result {
        bool success = false;
        QImage image;
        QString error;
        qint32 width = 0;       // başlıktaki (pad'li) doku boyutu
        qint32 height = 0;
        qint32 format = -1;
        qint32 imageWidth = 0;  // gerçek görüntü boyutu (TEXI +16/+20); image bu boyuta kırpılır
        qint32 imageHeight = 0;
        qint32 flags = 0;           // TEXI bayrakları: 1=NoInterpolation 2=ClampUVs 4=IsGif 8=ClampUVsBorder 32=Video
        bool isVideo = false;       // video dokusu (flags & 32): payload bir MP4/WEBM dosyası
        QByteArray videoData;
        QString videoExt;
    };

private:
    // --- BC1/DXT1 blok çözücü: 8 bayt/blok, 4x4 piksel, 1 bitlik alfa (renk index 3 + c0<=c1) ---
    static void decodeBC1Block(const uchar *block, uchar out[4 * 4 * 4]) {
        const quint16 c0 = quint16(block[0]) | (quint16(block[1]) << 8);
        const quint16 c1 = quint16(block[2]) | (quint16(block[3]) << 8);
        const quint32 bits = quint32(block[4]) | (quint32(block[5]) << 8)
                            | (quint32(block[6]) << 16) | (quint32(block[7]) << 24);

        auto unpack565 = [](quint16 c, int &r, int &g, int &b) {
            r = ((c >> 11) & 0x1F) * 255 / 31;
            g = ((c >> 5) & 0x3F) * 255 / 63;
            b = (c & 0x1F) * 255 / 31;
        };

        int r0, g0, b0, r1, g1, b1;
        unpack565(c0, r0, g0, b0);
        unpack565(c1, r1, g1, b1);

        int colors[4][4]; // r,g,b,a
        colors[0][0] = r0; colors[0][1] = g0; colors[0][2] = b0; colors[0][3] = 255;
        colors[1][0] = r1; colors[1][1] = g1; colors[1][2] = b1; colors[1][3] = 255;

        if (c0 > c1) {
            colors[2][0] = (2 * r0 + r1) / 3; colors[2][1] = (2 * g0 + g1) / 3; colors[2][2] = (2 * b0 + b1) / 3; colors[2][3] = 255;
            colors[3][0] = (r0 + 2 * r1) / 3; colors[3][1] = (g0 + 2 * g1) / 3; colors[3][2] = (b0 + 2 * b1) / 3; colors[3][3] = 255;
        } else {
            colors[2][0] = (r0 + r1) / 2; colors[2][1] = (g0 + g1) / 2; colors[2][2] = (b0 + b1) / 2; colors[2][3] = 255;
            colors[3][0] = 0; colors[3][1] = 0; colors[3][2] = 0; colors[3][3] = 0; // şeffaf siyah
        }

        for (int i = 0; i < 16; ++i) {
            const int idx = (bits >> (i * 2)) & 0x3;
            out[i * 4 + 0] = uchar(colors[idx][0]);
            out[i * 4 + 1] = uchar(colors[idx][1]);
            out[i * 4 + 2] = uchar(colors[idx][2]);
            out[i * 4 + 3] = uchar(colors[idx][3]);
        }
    }

    // Ortak yardımcı: BC1/2/3'ün paylaştığı 8 baytlık renk bloğunu çözer (alfasız)
    static void decodeColorBlockRGB(const uchar *colorBlock, int outColors[4][3]) {
        const quint16 c0 = quint16(colorBlock[0]) | (quint16(colorBlock[1]) << 8);
        const quint16 c1 = quint16(colorBlock[2]) | (quint16(colorBlock[3]) << 8);

        auto unpack565 = [](quint16 c, int &r, int &g, int &b) {
            r = ((c >> 11) & 0x1F) * 255 / 31;
            g = ((c >> 5) & 0x3F) * 255 / 63;
            b = (c & 0x1F) * 255 / 31;
        };

        int r0, g0, b0, r1, g1, b1;
        unpack565(c0, r0, g0, b0);
        unpack565(c1, r1, g1, b1);

        outColors[0][0] = r0; outColors[0][1] = g0; outColors[0][2] = b0;
        outColors[1][0] = r1; outColors[1][1] = g1; outColors[1][2] = b1;
        // BC2/BC3'te renk kısmı her zaman 4-renkli (interpolated) modda çalışır
        outColors[2][0] = (2 * r0 + r1) / 3; outColors[2][1] = (2 * g0 + g1) / 3; outColors[2][2] = (2 * b0 + b1) / 3;
        outColors[3][0] = (r0 + 2 * r1) / 3; outColors[3][1] = (g0 + 2 * g1) / 3; outColors[3][2] = (b0 + 2 * b1) / 3;
    }

    // --- BC2/DXT3 blok çözücü: 16 bayt/blok — ilk 8 bayt 4-bit'lik açık alfa, son 8 bayt BC1 renk ---
    static void decodeBC2Block(const uchar *block, uchar out[4 * 4 * 4]) {
        int colors[4][3];
        decodeColorBlockRGB(block + 8, colors);
        const quint32 colorBits = quint32(block[8 + 4]) | (quint32(block[8 + 5]) << 8)
                                 | (quint32(block[8 + 6]) << 16) | (quint32(block[8 + 7]) << 24);

        for (int i = 0; i < 16; ++i) {
            const int colorIdx = (colorBits >> (i * 2)) & 0x3;
            const int byteIdx = i / 2;
            const int nibble = (i % 2 == 0) ? (block[byteIdx] & 0xF) : (block[byteIdx] >> 4);
            const uchar alpha = uchar(nibble * 17); // 0..15 -> 0..255

            out[i * 4 + 0] = uchar(colors[colorIdx][0]);
            out[i * 4 + 1] = uchar(colors[colorIdx][1]);
            out[i * 4 + 2] = uchar(colors[colorIdx][2]);
            out[i * 4 + 3] = alpha;
        }
    }

    // --- BC3/DXT5 blok çözücü: 16 bayt/blok — ilk 8 bayt interpolated alfa, son 8 bayt BC1 renk ---
    static void decodeBC3Block(const uchar *block, uchar out[4 * 4 * 4]) {
        const uchar a0 = block[0];
        const uchar a1 = block[1];
        quint64 alphaBits = 0;
        for (int i = 0; i < 6; ++i) alphaBits |= quint64(block[2 + i]) << (8 * i);

        uchar alphas[8];
        alphas[0] = a0; alphas[1] = a1;
        if (a0 > a1) {
            for (int i = 1; i <= 6; ++i) alphas[1 + i] = uchar(((7 - i) * a0 + i * a1) / 7);
        } else {
            for (int i = 1; i <= 4; ++i) alphas[1 + i] = uchar(((5 - i) * a0 + i * a1) / 5);
            alphas[6] = 0;
            alphas[7] = 255;
        }

        int colors[4][3];
        decodeColorBlockRGB(block + 8, colors);
        const quint32 colorBits = quint32(block[8 + 4]) | (quint32(block[8 + 5]) << 8)
                                 | (quint32(block[8 + 6]) << 16) | (quint32(block[8 + 7]) << 24);

        for (int i = 0; i < 16; ++i) {
            const int colorIdx = (colorBits >> (i * 2)) & 0x3;
            const int alphaIdx = (alphaBits >> (i * 3)) & 0x7;
            out[i * 4 + 0] = uchar(colors[colorIdx][0]);
            out[i * 4 + 1] = uchar(colors[colorIdx][1]);
            out[i * 4 + 2] = uchar(colors[colorIdx][2]);
            out[i * 4 + 3] = alphas[alphaIdx];
        }
    }

    // format: 4=>DXT5, 6=>DXT3, 7=>DXT1. Bloklar 4x4'lük gridde satır satır dizilidir.
    static QImage decompressBlockCompressed(const uchar *data, qint64 dataSize, int width, int height, qint32 format) {
        const int blockBytes = (format == 7) ? 8 : 16;
        const int blockW = (width + 3) / 4;
        const int blockH = (height + 3) / 4;
        const qint64 needed = qint64(blockW) * qint64(blockH) * blockBytes;
        if (needed <= 0 || needed > dataSize) return QImage();

        QImage img(width, height, QImage::Format_RGBA8888);

        for (int by = 0; by < blockH; ++by) {
            for (int bx = 0; bx < blockW; ++bx) {
                const uchar *block = data + (qint64(by) * blockW + bx) * blockBytes;
                uchar pixels[4 * 4 * 4];
                if (format == 7) decodeBC1Block(block, pixels);
                else if (format == 6) decodeBC2Block(block, pixels);
                else decodeBC3Block(block, pixels);

                for (int py = 0; py < 4; ++py) {
                    const int y = by * 4 + py;
                    if (y >= height) continue;
                    uchar *dst = img.scanLine(y);
                    for (int px = 0; px < 4; ++px) {
                        const int x = bx * 4 + px;
                        if (x >= width) continue;
                        const uchar *src = pixels + (py * 4 + px) * 4;
                        dst[x * 4 + 0] = src[0];
                        dst[x * 4 + 1] = src[1];
                        dst[x * 4 + 2] = src[2];
                        dst[x * 4 + 3] = src[3];
                    }
                }
            }
        }
        return img;
    }

    // =====================================================================
    // YENİ: Katı (strict) TEX ayrıştırıcısı.
    // Eski tahmin tabanlı yöntem (offset/zlib/ham deneme) tamamen kaldırıldı: dosya ya biçime
    // uygun okunur ya da nedeniyle birlikte hata verir.
    //
    // Düzen (RePKG / linux-wallpaperengine'den):
    //   "TEXV0005\0" "TEXI0001\0" [format, flags, texW, texH, imgW, imgH, unk] (7 x i32)
    //   "TEXB000N\0" imageCount(i32) [N>=3: freeImageFormat(i32)] [N>=4: isVideo(i32)]
    //   her image: mipCount(i32), her mip:
    //       (layout 0) w,h,byteCount,bytes
    //       (layout 1) w,h,lz4(i32),decompressedSize(i32),byteCount,bytes
    //       (layout 2) p1,p2,condition(NUL'lu string),p3, sonra layout 1 gibi
    // Sürüm -> layout eşlemesinden emin olunamayan yerler için tüm kombinasyonlar
    // denenir; kabul ölçütü: açılmış boyut, başlıktaki formatın beklenen boyutuna
    // TAM eşit olmalı (ya da veri gömülü PNG/JPG/GIF/WEBP olmalı). Böylece yanlış
    // layout kazara geçemez.
    // =====================================================================

    // LZ4 blok formatı (frame başlığı YOK). Başarıda tam dstSize bayt üretmiş olmalı.
    static bool lz4DecompressBlock(const uchar *src, qint64 srcSize, uchar *dst, qint64 dstSize) {
        qint64 ip = 0, op = 0;
        while (ip < srcSize) {
            const uint token = src[ip++];
            qint64 litLen = token >> 4;
            if (litLen == 15) {
                uint s;
                do {
                    if (ip >= srcSize) return false;
                    s = src[ip++];
                    litLen += s;
                } while (s == 255);
            }
            if (ip + litLen > srcSize || op + litLen > dstSize) return false;
            std::memcpy(dst + op, src + ip, size_t(litLen));
            ip += litLen;
            op += litLen;
            if (ip >= srcSize) break; // son sequence: sadece literal

            if (ip + 2 > srcSize) return false;
            const qint64 offset = qint64(src[ip]) | (qint64(src[ip + 1]) << 8);
            ip += 2;
            if (offset == 0 || offset > op) return false;

            qint64 matchLen = token & 15;
            if (matchLen == 15) {
                uint s;
                do {
                    if (ip >= srcSize) return false;
                    s = src[ip++];
                    matchLen += s;
                } while (s == 255);
            }
            matchLen += 4;
            if (op + matchLen > dstSize) return false;
            for (qint64 i = 0; i < matchLen; ++i) dst[op + i] = dst[op - offset + i]; // örtüşmeye karşı güvenli
            op += matchLen;
        }
        return op == dstSize;
    }

    static qint64 expectedRawSize(qint32 format, int w, int h) {
        const qint64 bw = (qint64(w) + 3) / 4;
        const qint64 bh = (qint64(h) + 3) / 4;
        switch (format) {
        case 0: return qint64(w) * h * 4;   // RGBA8888
        case 4: return bw * bh * 16;        // DXT5
        case 6: return bw * bh * 16;        // DXT3
        case 7: return bw * bh * 8;         // DXT1
        case 8: return qint64(w) * h * 2;   // RG88
        case 9: return qint64(w) * h;       // R8
        default: return -1;
        }
    }

    // RG88 -> (r, g, 0, 255)  (D3D/GL RG8 örnekleme semantiği: flow/phase haritaları .rg okur)
    // R8   -> (r, r, r, 255)  (maske dokuları .r okur; gri olarak da görüntülenebilir)
    static QImage imageFromRaw(qint32 format, const uchar *d, qint64 size, int w, int h) {
        switch (format) {
        case 0:
            if (size < qint64(w) * h * 4) return QImage();
            return QImage(d, w, h, w * 4, QImage::Format_RGBA8888).copy();
        case 4: return decompressBlockCompressed(d, size, w, h, 4);
        case 6: return decompressBlockCompressed(d, size, w, h, 6);
        case 7: return decompressBlockCompressed(d, size, w, h, 7);
        case 8: {
            if (size < qint64(w) * h * 2) return QImage();
            QImage img(w, h, QImage::Format_RGBA8888);
            for (int y = 0; y < h; ++y) {
                uchar *dst = img.scanLine(y);
                const uchar *src = d + qint64(y) * w * 2;
                for (int x = 0; x < w; ++x) {
                    dst[x * 4 + 0] = src[x * 2 + 0];
                    dst[x * 4 + 1] = src[x * 2 + 1];
                    dst[x * 4 + 2] = 0;
                    dst[x * 4 + 3] = 255;
                }
            }
            return img;
        }
        case 9: {
            if (size < qint64(w) * h) return QImage();
            QImage img(w, h, QImage::Format_RGBA8888);
            for (int y = 0; y < h; ++y) {
                uchar *dst = img.scanLine(y);
                const uchar *src = d + qint64(y) * w;
                for (int x = 0; x < w; ++x) {
                    dst[x * 4 + 0] = src[x];
                    dst[x * 4 + 1] = src[x];
                    dst[x * 4 + 2] = src[x];
                    dst[x * 4 + 3] = 255;
                }
            }
            return img;
        }
        default: return QImage();
        }
    }

    static int findTag(const QByteArray &d, const char *tag4, int from) {
        int pos = from;
        while (true) {
            pos = d.indexOf(tag4, pos);
            if (pos < 0) return -1;
            if (pos + 8 <= d.size()) {
                bool ok = true;
                for (int i = 4; i < 8; ++i) {
                    const char c = d[pos + i];
                    if (c < '0' || c > '9') { ok = false; break; }
                }
                if (ok) return pos;
            }
            pos += 1;
        }
    }

    static bool rdI32(const QByteArray &d, qint64 off, qint32 *out) {
        if (off < 0 || off + 4 > d.size()) return false;
        const uchar *p = reinterpret_cast<const uchar *>(d.constData()) + off;
        *out = qint32(quint32(p[0]) | (quint32(p[1]) << 8) | (quint32(p[2]) << 16) | (quint32(p[3]) << 24));
        return true;
    }

    static bool looksLikeImageFile(const uchar *b, qint64 n) {
        static const uchar png[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        if (n >= 8 && std::memcmp(b, png, 8) == 0) return true;
        if (n >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return true;
        if (n >= 4 && std::memcmp(b, "GIF8", 4) == 0) return true;
        if (n >= 12 && std::memcmp(b, "RIFF", 4) == 0 && std::memcmp(b + 8, "WEBP", 4) == 0) return true;
        return false;
    }

    // "pos": ilk image bloğunun başı (mipCount alanı). Sadece mip 0 (en büyük) çözülür.
    static bool tryMip0(const QByteArray &d, qint64 pos, int layout, qint32 headerFormat,
                        QImage *outImage, bool *embedded, QString *why,
                        QByteArray *outVideo = nullptr, QString *outVideoExt = nullptr) {
        qint64 q = pos;
        qint32 mipCount = 0, w = 0, h = 0, lz4 = 0, dec = 0, bc = 0;
        if (!rdI32(d, q, &mipCount)) { *why = "eof(mipCount)"; return false; }
        q += 4;
        if (mipCount < 1 || mipCount > 32) { *why = "mipCount=" + QString::number(mipCount); return false; }

        if (layout == 2) {
            qint32 p1 = 0, p2 = 0, p3 = 0;
            if (!rdI32(d, q, &p1) || !rdI32(d, q + 4, &p2)) { *why = "eof(l2 params)"; return false; }
            q += 8;
            int len = 0;
            while (q + len < d.size() && d[int(q) + len] != '\0' && len < 4096) ++len;
            if (q + len >= d.size()) { *why = "eof(l2 condition)"; return false; }
            q += len + 1;
            if (!rdI32(d, q, &p3)) { *why = "eof(l2 p3)"; return false; }
            q += 4;
        }

        if (!rdI32(d, q, &w) || !rdI32(d, q + 4, &h)) { *why = "eof(w/h)"; return false; }
        q += 8;
        if (layout >= 1) {
            if (!rdI32(d, q, &lz4) || !rdI32(d, q + 4, &dec)) { *why = "eof(lz4)"; return false; }
            q += 8;
        }
        if (!rdI32(d, q, &bc)) { *why = "eof(byteCount)"; return false; }
        q += 4;

        if (w < 1 || h < 1 || w > 16384 || h > 16384) { *why = QString("boyut %1x%2").arg(w).arg(h); return false; }
        if (layout >= 1 && (lz4 != 0 && lz4 != 1)) { *why = "lz4 bayrağı=" + QString::number(lz4); return false; }
        // decompressedSize sadece LZ4'lü dokularda anlamlı; gömülü resim/video dokularında 0 yazılabiliyor.
        if (layout >= 1 && lz4 == 1 && (dec <= 0 || dec > 512 * 1024 * 1024)) { *why = "decompressedSize=" + QString::number(dec); return false; }
        if (bc <= 0 || q + bc > d.size()) { *why = "byteCount=" + QString::number(bc); return false; }

        const uchar *payload = reinterpret_cast<const uchar *>(d.constData()) + q;
        QByteArray rawBuf;
        const uchar *raw = payload;
        qint64 rawSize = bc;
        if (layout >= 1 && lz4 == 1) {
            rawBuf.resize(dec);
            if (!lz4DecompressBlock(payload, bc, reinterpret_cast<uchar *>(rawBuf.data()), dec)) {
                *why = "lz4 açma hatası";
                return false;
            }
            raw = reinterpret_cast<const uchar *>(rawBuf.constData());
            rawSize = dec;
        }

        // Video dokusu: payload doğrudan bir MP4 (ftyp) veya WEBM (EBML) dosyası.
        if (outVideo && rawSize > 12) {
            const bool isMp4 = std::memcmp(raw + 4, "ftyp", 4) == 0;
            const bool isWebm = raw[0] == 0x1A && raw[1] == 0x45 && raw[2] == 0xDF && raw[3] == 0xA3;
            if (isMp4 || isWebm) {
                *outVideo = QByteArray(reinterpret_cast<const char *>(raw), int(rawSize));
                if (outVideoExt) *outVideoExt = isMp4 ? ".mp4" : ".webm";
                *embedded = true;
                return true;
            }
        }

        if (looksLikeImageFile(raw, rawSize)) {
            QImage img;
            if (img.loadFromData(raw, int(rawSize))) {
                *outImage = img;
                *embedded = true;
                return true;
            }
        }

        const qint64 expected = expectedRawSize(headerFormat, w, h);
        if (expected < 0) { *why = "bilinmeyen format " + QString::number(headerFormat); return false; }
        if (rawSize != expected) {
            *why = QString("boyut uyumsuz (%1 != %2, fmt=%3, %4x%5)").arg(rawSize).arg(expected).arg(headerFormat).arg(w).arg(h);
            return false;
        }
        QImage img = imageFromRaw(headerFormat, raw, rawSize, w, h);
        if (img.isNull()) { *why = "imageFromRaw null"; return false; }
        *outImage = img;
        *embedded = false;
        return true;
    }

    static bool decodeStrict(const QByteArray &data, Result &res, QString &diag) {
        if (!data.startsWith("TEXV")) { diag = "TEXV imzası yok"; return false; }
        const int texiPos = findTag(data, "TEXI", 0);
        if (texiPos < 0) { diag = "TEXI yok"; return false; }
        const qint64 hdr = qint64(texiPos) + 9;
        qint32 fmt = 0, flags = 0, texW = 0, texH = 0, imgW = 0, imgH = 0;
        if (!rdI32(data, hdr, &fmt) || !rdI32(data, hdr + 4, &flags) || !rdI32(data, hdr + 8, &texW)
            || !rdI32(data, hdr + 12, &texH) || !rdI32(data, hdr + 16, &imgW) || !rdI32(data, hdr + 20, &imgH)) {
            diag = "TEXI başlığı kısa";
            return false;
        }
        const int texbPos = findTag(data, "TEXB", int(hdr));
        if (texbPos < 0) { diag = "TEXB yok"; return false; }
        const int version = data.mid(texbPos + 4, 4).toInt();

        qint64 p = qint64(texbPos) + 9;
        qint32 imageCount = 0;
        if (!rdI32(data, p, &imageCount)) { diag = "eof(imageCount)"; return false; }
        p += 4;
        if (imageCount < 1 || imageCount > 64) { diag = "imageCount=" + QString::number(imageCount); return false; }

        // Gerçek dosyalarda doğrulandı: TEXB0003 -> (prefix=1, layout=1), TEXB0004 -> (prefix=2, layout=1).
        const int prefPrefix = version >= 4 ? 2 : (version >= 3 ? 1 : 0);
        const int prefLayout = version >= 2 ? 1 : 0;
        QVector<QPair<int, int>> attempts;
        attempts << qMakePair(prefPrefix, prefLayout);
        for (int pre = 0; pre <= 2; ++pre)
            for (int lay = 0; lay <= 2; ++lay)
                if (!(pre == prefPrefix && lay == prefLayout)) attempts << qMakePair(pre, lay);

        QString firstWhy;
        for (int i = 0; i < attempts.size(); ++i) {
            QImage img;
            bool embedded = false;
            QString why;
            QByteArray video;
            QString videoExt;
            if (tryMip0(data, p + attempts[i].first * 4, attempts[i].second, fmt, &img, &embedded, &why,
                        (flags & 32) ? &video : nullptr, &videoExt)) {
                if (!video.isEmpty()) {
                    res.success = true;
                    res.isVideo = true;
                    res.flags = flags;
                    res.videoData = video;
                    res.videoExt = videoExt;
                    res.format = fmt;
                    res.width = texW;
                    res.height = texH;
                    diag = QString("(strict TEXB%1 video %2 %3 bayt)").arg(version, 4, 10, QChar('0')).arg(videoExt).arg(video.size());
                    return true;
                }
                bool cropped = false;
                // GIF/sprite sheet dokusunda (bayrak 4) başlıktaki imgW×imgH TEK KARENİN boyutu olabilir;
                // kareler (TEXS) mip'in daha geniş bir alanına yayılır. Kırpma TEXS'in kapladığı alana göre:
                // Dino Run'da vita_walk_01 (24×24 başlık, 256×64 mip, 6 kare 144×24) tek kareye kırpılıyor,
                // dinozor ve paralar 6 karenin 5'inde görünmüyordu.
                if ((flags & 4) && !embedded) {
                    const int tp = data.lastIndexOf("TEXS000");
                    if (tp >= 0 && tp + 13 <= data.size()) {
                        const int tv = data.mid(tp + 4, 4).toInt();
                        qint64 q = tp + 9;
                        auto rd = [&](void *v) { if (q + 4 > data.size()) return false; memcpy(v, data.constData() + q, 4); q += 4; return true; };
                        qint32 cnt = 0;
                        if (rd(&cnt) && cnt > 0 && cnt <= 4096) {
                            if (tv >= 3) { qint32 g; rd(&g); rd(&g); }
                            double ex = 0, ey = 0;
                            for (int k = 0; k < cnt; ++k) {
                                qint32 id; float ft; double x, y, w, h;
                                if (!rd(&id) || !rd(&ft)) break;
                                if (tv <= 1) {
                                    qint32 v[6]; bool ok = true;
                                    for (qint32 &e : v) ok = ok && rd(&e);
                                    if (!ok) break;
                                    x = v[0]; y = v[1]; w = v[2]; h = v[5];
                                } else {
                                    float v[6]; bool ok = true;
                                    for (float &e : v) ok = ok && rd(&e);
                                    if (!ok) break;
                                    x = v[0]; y = v[1]; w = v[2]; h = v[5];
                                }
                                ex = std::max(ex, x + w); ey = std::max(ey, y + h);
                            }
                            const int cw = int(std::ceil(ex)), ch = int(std::ceil(ey));
                            if (cw > imgW || ch > imgH) {
                                if (cw <= img.width() && ch <= img.height()) { imgW = cw; imgH = ch; }
                                else { imgW = img.width(); imgH = img.height(); }
                            }
                        }
                    }
                }
                if (!embedded && imgW > 0 && imgH > 0 && imgW <= img.width() && imgH <= img.height()
                    && (imgW < img.width() || imgH < img.height())) {
                    img = img.copy(0, 0, imgW, imgH);
                    cropped = true;
                }
                res.success = true;
                res.flags = flags;
                res.image = img;
                res.format = fmt;
                res.width = texW;
                res.height = texH;
                res.imageWidth = img.width();
                res.imageHeight = img.height();
                diag = QString("(strict TEXB%1 prefix=%2 layout=%3%4%5)")
                           .arg(version, 4, 10, QChar('0')).arg(attempts[i].first).arg(attempts[i].second)
                           .arg(embedded ? " gömülü-resim" : "")
                           .arg(cropped ? QString(" kırpıldı %1x%2->%3x%4").arg(texW).arg(texH).arg(imgW).arg(imgH) : QString());
                return true;
            }
            if (i == 0) firstWhy = why;
        }
        diag = QString("TEXB%1 fmt=%2 flags=%3 tex=%4x%5: %6")
                   .arg(version, 4, 10, QChar('0')).arg(fmt).arg(flags).arg(texW).arg(texH).arg(firstWhy);
        return false;
    }

public:
    static Result decode(const QString &texPath) {
        Result res;
        QFile file(texPath);
        if (!file.open(QIODevice::ReadOnly)) {
            res.error = "Dosya açılamadı: " + texPath;
            return res;
        }
        const QByteArray data = file.readAll();
        file.close();

        QString diag;
        if (decodeStrict(data, res, diag)) {
            res.error = diag;
            qDebug().noquote() << "[TexDecoder]" << QFileInfo(texPath).fileName() << diag;
            return res;
        }
        // Tahmin yok: katı ayrıştırıcı başarısız olduysa nedenini döndür.
        res.success = false;
        res.error = "strict: " + diag;
        return res;
    }
};

// Shader lehçesini GLSL'e çevirir
class ShaderTranspiler {
public:
    struct Result {
        bool success = false;
        QString error;
        QString vertGlsl;
        QString fragGlsl;
        QStringList samplerNames;              
        QMap<QString, QString> uniformTypeByName;   
        QMap<QString, QString> uniformNameByMaterialKey; 
        QMap<QString, QVariant> uniformDefaultByName;    
    };

    // Shader kaynaklarındaki "// [COMBO] {"combo":"X","default":N,...}" satırlarından
    // {combo -> varsayılan} haritası. Eskiden bu satırlar hiç okunmuyordu; varsayılanı
    // 0 olmayan her combo yanlış #if dalına giriyordu.
    static QMap<QString, int> parseComboDefaults(const QString &vertSrc, const QString &fragSrc) {
        QMap<QString, int> out;
        static const QRegularExpression re(R"(//\s*\[COMBO\]\s*(\{[^\r\n]*\}))");
        for (const QString &src : {vertSrc, fragSrc}) {
            QRegularExpressionMatchIterator it = re.globalMatch(src);
            while (it.hasNext()) {
                const QJsonObject o = QJsonDocument::fromJson(it.next().captured(1).toUtf8()).object();
                const QString name = o.value("combo").toString();
                if (name.isEmpty() || out.contains(name)) continue;
                out[name] = o.value("default").toVariant().toInt();
            }
        }
        return out;
    }

    // Combo değerlerini öncelik sırasıyla birleştirir (sonraki öncekini ezer):
    //   1) shader'ın [COMBO] varsayılanları
    //   2) PERSPECTIVE=0 / SPECULAR=0 (matris/ışık uniform'larımız yok; bilinçli zorlama)
    //   3) sampler yorumundaki {"combo":...} -> doku bağlıysa 1 (samplerCombos)
    //   4) materyal pass JSON'undaki "combos"
    //   5) sahne instance pass JSON'undaki "combos"  (eskiden hiç okunmuyordu)
    static QMap<QString, int> buildCombos(const QString &vertSrc, const QString &fragSrc,
                                          const QMap<QString, int> &samplerCombos,
                                          const QJsonObject &materialCombos,
                                          const QJsonObject &instanceCombos) {
        QMap<QString, int> combos = parseComboDefaults(vertSrc, fragSrc);
        combos["PERSPECTIVE"] = 0;
        combos["SPECULAR"] = 0;
        for (auto it = samplerCombos.constBegin(); it != samplerCombos.constEnd(); ++it) combos[it.key()] = it.value();
        for (const QJsonObject &obj : {materialCombos, instanceCombos}) {
            for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
                // Combo adları büyük harfli makrolardır: materyal "dots": 1 yazabiliyor, shader
                // "#if DOTS" bekliyor (Retro: nokta deseni hiç açılmıyordu)
                combos[it.key().toUpper()] = it.value().toVariant().toInt();
            }
        }
        return combos;
    }

    // =====================================================================
    // Gerçek #include çözücü: "common.h" gibi dosyaları includeDirs içinde arar ve satır içi
    // açar (her dosya yalnızca bir kez). Bulunamayanlar missing'e yazılır; tahmin YOK.
    // =====================================================================
    static QString resolveIncludes(const QString &src, const QStringList &dirs, QSet<QString> &seen,
                                   QStringList &missing, int depth = 0) {
        static const QRegularExpression re(R"RX(^[ \t]*#include[ \t]+"([^"]+)"[^\n]*$)RX",
                                           QRegularExpression::MultilineOption);
        QString out;
        int last = 0;
        QRegularExpressionMatchIterator it = re.globalMatch(src);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            out += src.mid(last, m.capturedStart() - last);
            last = m.capturedEnd();
            const QString name = m.captured(1);
            if (seen.contains(name)) continue;
            seen.insert(name);
            QString path;
            for (const QString &d : dirs) {
                if (!d.isEmpty() && QFile::exists(d + "/" + name)) { path = d + "/" + name; break; }
            }
            QFile f(path);
            if (path.isEmpty() || depth > 16 || !f.open(QIODevice::ReadOnly)) {
                missing << name;
                out += "// #include bulunamadı: " + name;
                continue;
            }
            QString text = QString::fromUtf8(f.readAll());
            text.replace("\r\n", "\n");
            out += "\n" + resolveIncludes(text, dirs, seen, missing, depth + 1) + "\n";
        }
        out += src.mid(last);
        return out;
    }

    // =====================================================================
    // Önişlemci koşulları (#if/#ifdef/#ifndef/#elif/#else/#endif) combo değerleriyle burada
    // değerlendirilir; devre dışı bloklar uniform/varying taramasından ÖNCE kaldırılır.
    // Tanımsız tanımlayıcı = 0 (C önişlemcisi gibi). Satır sayısı korunur.
    // =====================================================================
    struct PPEval {
        const QMap<QString, QString> &defs;
        QString s;
        int pos = 0;
        int depth = 0;
        PPEval(const QMap<QString, QString> &d, const QString &expr) : defs(d), s(expr) {}

        void skipWs() { while (pos < s.size() && s[pos].isSpace()) ++pos; }
        bool peek(const char *tok) {
            skipWs();
            return s.mid(pos, int(strlen(tok))) == QLatin1String(tok);
        }
        bool eat(const char *tok) {
            if (peek(tok)) { pos += int(strlen(tok)); return true; }
            return false;
        }
        double lookup(const QString &name) {
            if (!defs.contains(name) || depth > 16) return 0;
            const QString v = defs.value(name).trimmed();
            if (v.isEmpty()) return 1; // "#define X" -> tanımlı
            bool ok = false;
            const double d = v.toDouble(&ok);
            if (ok) return d;
            PPEval sub(defs, v);
            sub.depth = depth + 1;
            return sub.ternary();
        }
        double primary() {
            skipWs();
            if (eat("(")) { double v = ternary(); eat(")"); return v; }
            if (eat("!")) return primary() == 0 ? 1 : 0;
            if (eat("~")) return double(~qint64(primary()));
            if (eat("-")) return -primary();
            if (eat("+")) return primary();
            if (pos < s.size() && (s[pos].isDigit() || s[pos] == '.')) {
                int st = pos;
                if (s.mid(pos, 2).toLower() == "0x") {
                    pos += 2;
                    while (pos < s.size() && (s[pos].isLetterOrNumber())) ++pos;
                    return double(s.mid(st + 2, pos - st - 2).toLongLong(nullptr, 16));
                }
                while (pos < s.size() && (s[pos].isDigit() || s[pos] == '.')) ++pos;
                const double v = s.mid(st, pos - st).toDouble();
                while (pos < s.size() && (s[pos] == 'u' || s[pos] == 'U' || s[pos] == 'f' || s[pos] == 'F')) ++pos;
                return v;
            }
            if (pos < s.size() && (s[pos].isLetter() || s[pos] == '_')) {
                int st = pos;
                while (pos < s.size() && (s[pos].isLetterOrNumber() || s[pos] == '_')) ++pos;
                const QString id = s.mid(st, pos - st);
                if (id == "defined") {
                    skipWs();
                    const bool paren = eat("(");
                    skipWs();
                    int st2 = pos;
                    while (pos < s.size() && (s[pos].isLetterOrNumber() || s[pos] == '_')) ++pos;
                    const QString n = s.mid(st2, pos - st2);
                    if (paren) eat(")");
                    return defs.contains(n) ? 1 : 0;
                }
                skipWs();
                if (pos < s.size() && s[pos] == '(') { // fonksiyon benzeri makro çağrısı: 0 say, parantezi atla
                    int lvl = 0;
                    while (pos < s.size()) { if (s[pos] == '(') ++lvl; else if (s[pos] == ')' && --lvl == 0) { ++pos; break; } ++pos; }
                    return 0;
                }
                return lookup(id);
            }
            ++pos; // tanınmayan karakter
            return 0;
        }
        double mul() { double v = primary(); for (;;) { if (eat("*")) v *= primary(); else if (peek("/") ) { eat("/"); double d = primary(); v = d != 0 ? double(qint64(v) / qint64(d)) : 0; } else if (eat("%")) { double d = primary(); v = d != 0 ? double(qint64(v) % qint64(d)) : 0; } else return v; } }
        double add() { double v = mul(); for (;;) { if (eat("+")) v += mul(); else if (eat("-")) v -= mul(); else return v; } }
        double shift() { double v = add(); for (;;) { if (eat("<<")) v = double(qint64(v) << qint64(add())); else if (eat(">>")) v = double(qint64(v) >> qint64(add())); else return v; } }
        double rel() { double v = shift(); for (;;) { if (eat("<=")) v = v <= shift(); else if (eat(">=")) v = v >= shift(); else if (peek("<") && !peek("<<")) { eat("<"); v = v < shift(); } else if (peek(">") && !peek(">>")) { eat(">"); v = v > shift(); } else return v; } }
        double eq() { double v = rel(); for (;;) { if (eat("==")) v = v == rel(); else if (eat("!=")) v = v != rel(); else return v; } }
        double band() { double v = eq(); while (peek("&") && !peek("&&")) { eat("&"); v = double(qint64(v) & qint64(eq())); } return v; }
        double bor() { double v = band(); while (peek("|") && !peek("||")) { eat("|"); v = double(qint64(v) | qint64(band())); } return v; }
        double land() { double v = bor(); while (eat("&&")) { double r = bor(); v = (v != 0 && r != 0) ? 1 : 0; } return v; }
        double lor() { double v = land(); while (eat("||")) { double r = land(); v = (v != 0 || r != 0) ? 1 : 0; } return v; }
        double ternary() { double c = lor(); if (eat("?")) { double a = ternary(); eat(":"); double b = ternary(); return c != 0 ? a : b; } return c; }
    };

    static QString evalConditionals(const QString &src, const QMap<QString, int> &combos) {
        QMap<QString, QString> defs;
        for (auto it = combos.constBegin(); it != combos.constEnd(); ++it) defs[it.key()] = QString::number(it.value());
        defs["GLSL"] = "1"; // WE kaynakları "#if GLSL" / "#if HLSL" dallarını kullanır
        struct Frame { bool parentActive; bool taken; bool active; };
        QVector<Frame> stack;
        bool active = true;
        static const QRegularExpression directiveRe(R"RX(^\s*#\s*(\w+)\s*(.*)$)RX");
        static const QRegularExpression lineCommentRe(R"RX(\s*//.*$)RX");
        QStringList out;
        const QStringList lines = src.split('\n');
        for (const QString &line : lines) {
            const QRegularExpressionMatch dm = directiveRe.match(line);
            if (!dm.hasMatch()) { out << (active ? line : QString()); continue; }
            const QString dir = dm.captured(1);
            QString rest = dm.captured(2);
            rest.remove(lineCommentRe);
            rest = rest.trimmed();
            auto evalExpr = [&](const QString &e) { PPEval ev(defs, e); return ev.ternary() != 0; };
            if (dir == "if" || dir == "ifdef" || dir == "ifndef") {
                bool cond;
                if (dir == "if") cond = active && evalExpr(rest);
                else if (dir == "ifdef") cond = active && defs.contains(rest);
                else cond = active && !defs.contains(rest);
                stack.push_back({active, cond, cond});
                active = active && cond;
                out << QString();
            } else if (dir == "elif") {
                if (!stack.isEmpty()) {
                    Frame &f = stack.last();
                    const bool cond = f.parentActive && !f.taken && evalExpr(rest);
                    if (cond) f.taken = true;
                    f.active = cond;
                    active = f.parentActive && cond;
                }
                out << QString();
            } else if (dir == "else") {
                if (!stack.isEmpty()) {
                    Frame &f = stack.last();
                    const bool cond = f.parentActive && !f.taken;
                    f.taken = true;
                    f.active = cond;
                    active = cond;
                }
                out << QString();
            } else if (dir == "endif") {
                if (!stack.isEmpty()) { active = stack.last().parentActive; stack.pop_back(); }
                out << QString();
            } else {
                if (active) {
                    if (dir == "define") {
                        static const QRegularExpression defRe(R"RX(^(\w+)(\([^)]*\))?\s*(.*)$)RX");
                        const QRegularExpressionMatch m = defRe.match(rest);
                        if (m.hasMatch() && m.captured(2).isEmpty()) defs[m.captured(1)] = m.captured(3).trimmed();
                        else if (m.hasMatch()) defs[m.captured(1)] = "0"; // fonksiyon benzeri: tanımlı say
                    } else if (dir == "undef") {
                        defs.remove(rest);
                    }
                    out << line;
                } else {
                    out << QString();
                }
            }
        }
        return out.join('\n');
    }

    // =====================================================================
    // HLSL örtük dönüşümleri. WE shader'ları HLSL gibi derlenir: büyük vektör, küçük vektör
    // beklenen yerde sessizce KISALTILIR (vec4 -> vec2/vec3) ve skaler, vektör beklenen
    // yerde YAYILIR. GLSL ikisini de reddeder. Bu geçiş yalnızca türü KESİN bilinen
    // (tanımlayıcı, swizzle, sayı, texSample2D çağrısı) ifadelerde, geçerli GLSL'in zaten asla
    // üretmeyeceği (derlenmeyecek) dönüşümleri açık hale getirir. Belirsiz isimlere dokunulmaz.
    // =====================================================================
    static int compsOf(const QString &t) {
        if (t == "float") return 1;
        if (t == "vec2") return 2;
        if (t == "vec3") return 3;
        if (t == "vec4") return 4;
        return 0;
    }
    static QString vecTypeOf(int n) { return n == 1 ? "float" : QString("vec%1").arg(n); }

    // Dengeli parantezli argüman listesini üst düzey virgüllerden böler. "open", '(' konumudur.
    static bool splitCallArgs(const QString &s, int open, int *closeOut, QStringList *args) {
        int depth = 0, argStart = open + 1;
        for (int i = open; i < s.size(); ++i) {
            const QChar c = s[i];
            if (c == '(' || c == '[') ++depth;
            else if (c == ')' || c == ']') {
                --depth;
                if (depth == 0) {
                    *args << s.mid(argStart, i - argStart);
                    *closeOut = i;
                    return true;
                }
            } else if (c == ',' && depth == 1) {
                *args << s.mid(argStart, i - argStart);
                argStart = i + 1;
            }
        }
        return false;
    }

    static QString fixHlslConversions(const QString &srcIn, const QMap<QString, QString> &globals) {
        QString src = srcIn;
        QMap<QString, QString> sym = globals;
        QSet<QString> ambiguous;
        static const QRegularExpression declRe(R"RX(\b(float|vec2|vec3|vec4)\s+(\w+)\s*(?=[=;,\[)]))RX");
        {
            auto it = declRe.globalMatch(src);
            while (it.hasNext()) {
                const auto m = it.next();
                const QString t = m.captured(1), n = m.captured(2);
                if (sym.contains(n) && sym[n] != t) ambiguous.insert(n);
                else sym[n] = t;
            }
        }
        // "#define AD 2.2" gibi sayısal sabitler float (color_grading: pow(rgb, 2.2 / endGamma))
        {
            static const QRegularExpression defNumRe(R"RX(^[ \t]*#define[ \t]+(\w+)[ \t]+\(?-?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?f?\)?[ \t]*$)RX",
                                                     QRegularExpression::MultilineOption);
            auto it = defNumRe.globalMatch(src);
            while (it.hasNext()) {
                const QString n = it.next().captured(1);
                if (!sym.contains(n)) sym[n] = "float";
            }
        }
        // Kullanıcı (ve include) fonksiyonlarının imzaları; aşırı yüklenenler atlanır.
        QMap<QString, QStringList> funcParams;
        QMap<QString, QString> funcRet;
        QSet<QString> overloaded;
        {
            static const QRegularExpression fnRe(
                R"RX(^[ \t]*(float|vec2|vec3|vec4|void|mat3|mat4|bool)[ \t]+(\w+)[ \t]*\(([^)]*)\)[ \t]*(?:\{|$))RX",
                QRegularExpression::MultilineOption);
            auto it = fnRe.globalMatch(src);
            while (it.hasNext()) {
                const auto m = it.next();
                const QString name = m.captured(2);
                funcRet[name] = m.captured(1);
                QStringList types;
                for (const QString &p : m.captured(3).split(',')) {
                    static const QRegularExpression pRe(R"RX((?:in|out|inout|const|\s)*\b(float|vec2|vec3|vec4|int|bool|mat3|mat4|sampler2D)\b)RX");
                    const auto pm = pRe.match(p);
                    types << (pm.hasMatch() ? pm.captured(1) : QString());
                }
                if (funcParams.contains(name)) overloaded.insert(name);
                else funcParams[name] = types;
            }
        }

        std::function<QString(const QString &)> exprType = [&](const QString &eIn) -> QString {
            const QString e = eIn.trimmed();
            static const QRegularExpression idRe(R"RX(^(\w+)$)RX");
            static const QRegularExpression swzRe(R"RX(^(\w+)\.([xyzw]{1,4}|[rgba]{1,4})$)RX");
            static const QRegularExpression numRe(R"RX(^-?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?f?$)RX");
            static const QRegularExpression texRe(R"RX(^(?:texSample2D|texSample2DLod|texture|texture2D)\s*\()RX");
            QRegularExpressionMatch m;
            if ((m = idRe.match(e)).hasMatch()) {
                const QString n = m.captured(1);
                return (sym.contains(n) && !ambiguous.contains(n)) ? sym[n] : QString();
            }
            if ((m = swzRe.match(e)).hasMatch()) {
                const QString n = m.captured(1);
                if (!sym.contains(n) || ambiguous.contains(n) || compsOf(sym[n]) < 2) return QString();
                return vecTypeOf(m.captured(2).size());
            }
            if (numRe.match(e).hasMatch()) return "float";
            // Parantezli ifade ve üst düzey + - * / ile ayrılmış aritmetik: tüm parçaların türü biliniyorsa
            // en geniş olanı (HLSL skaler yayılımı). Karşılaştırma/mantık/üçlü işleç varsa bilinmez.
            {
                if (e.startsWith('(')) {
                    int dep = 0, k = 0;
                    for (; k < e.size(); ++k) { if (e[k] == '(') ++dep; else if (e[k] == ')' && --dep == 0) break; }
                    if (k == e.size() - 1) return exprType(e.mid(1, e.size() - 2));
                }
                QStringList parts;
                int dep = 0, last = 0;
                bool bad = false;
                for (int k = 0; k < e.size(); ++k) {
                    const QChar c = e[k];
                    if (c == '(' || c == '[') ++dep;
                    else if (c == ')' || c == ']') --dep;
                    else if (dep == 0 && (c == '<' || c == '>' || c == '=' || c == '?' || c == '&' || c == '|' || c == '!' || c == ',')) { bad = true; break; }
                    else if (dep == 0 && (c == '+' || c == '-' || c == '*' || c == '/') && k > 0) {
                        // üs işareti (1e-5) ve tekli işleç (a * -b) bölme noktası değil
                        int pk = k - 1;
                        while (pk >= 0 && e[pk].isSpace()) --pk;
                        if (pk < 0 || QString("+-*/(").contains(e[pk])) continue;
                        if ((c == '+' || c == '-') && (e[pk] == 'e' || e[pk] == 'E') && pk > 0 && e[pk - 1].isDigit()) continue;
                        parts << e.mid(last, k - last); last = k + 1;
                    }
                }
                if (!bad && !parts.isEmpty()) {
                    parts << e.mid(last);
                    // HLSL: skaler yayılır, farklı boyutlu vektörler küçüğe kısaltılır
                    int vmin = 0;
                    for (QString pt : parts) {
                        pt = pt.trimmed();
                        while (pt.startsWith('-') || pt.startsWith('+')) pt = pt.mid(1).trimmed();
                        const QString t = exprType(pt);
                        if (t.isEmpty() || compsOf(t) == 0) return QString();
                        const int c = compsOf(t);
                        if (c > 1) vmin = vmin ? qMin(vmin, c) : c;
                    }
                    return vecTypeOf(vmin ? vmin : 1);
                }
            }
            // Tam ifade tek bir çağrıysa: kurucu (vec2(...)) kendi türünü, bileşen bazlı fonksiyonlar
            // (mix/min/max/clamp/abs...) en geniş bilinen argümanın türünü verir (HLSL yayılımı).
            static const QRegularExpression callRe(R"RX(^(\w+)\s*\()RX");
            if ((m = callRe.match(e)).hasMatch() && !texRe.match(e).hasMatch()) {
                const QString fn = m.captured(1);
                const int open = m.capturedEnd() - 1;
                int close = -1;
                QStringList a;
                if (splitCallArgs(e, open, &close, &a) && close == e.size() - 1) {
                    if (fn == "float" || fn == "vec2" || fn == "vec3" || fn == "vec4") return fn;
                    if (fn == "CAST2" || fn == "CAST3" || fn == "CAST4") return "vec" + fn.right(1);   // WE makrosu
                    if (funcRet.contains(fn) && !overloaded.contains(fn)) return funcRet[fn];
                    static const QSet<QString> cw{"mix", "min", "max", "clamp", "abs", "fract", "frac", "floor", "ceil",
                                                  "sqrt", "sin", "cos", "tan", "exp", "exp2", "log", "log2", "pow", "sign",
                                                  "smoothstep", "round", "trunc", "normalize", "asin", "acos", "radians",
                                                  "degrees", "saturate", "inversesqrt", "rsqrt"};
                    if (cw.contains(fn)) {
                        int vmin = 0;
                        const int nargs = (fn == "smoothstep") ? a.size() : (fn == "mix" ? qMin(2, int(a.size())) : a.size());
                        for (int k = (fn == "smoothstep" ? 2 : 0); k < nargs; ++k) {
                            const QString t = exprType(a[k]);
                            if (t.isEmpty() || compsOf(t) == 0) return QString();
                            if (compsOf(t) > 1) vmin = vmin ? qMin(vmin, compsOf(t)) : compsOf(t);
                        }
                        return vecTypeOf(vmin ? vmin : 1);
                    }
                }
            }
            if (texRe.match(e).hasMatch()) {
                const int open = e.indexOf('(');
                int close = -1;
                QStringList a;
                if (splitCallArgs(e, open, &close, &a) && close == e.size() - 1) return "vec4";
            }
            return QString();
        };
        auto narrow = [&](const QString &expr, const QString &from, const QString &to) -> QString {
            const int f = compsOf(from), t = compsOf(to);
            if (f == 0 || t == 0) return expr;
            if (f > t && t >= 1) return "(" + expr.trimmed() + ")." + QString("xyzw").left(t);
            if (f == 1 && t > 1) return to + "(" + expr.trimmed() + ")"; // skaler yayılımı
            return expr;
        };

        // HLSL aritmetiği: farklı boyutlu vektör işlenenler küçüğe kısaltılır ("vec2 * vec4" -> vec4.xy).
        // Yalnız üst düzey + - * / ile ayrılmış ve tüm parça türleri bilinen ifadelere dokunulur.
        auto narrowArith = [&](const QString &eIn) -> QString {
            const QString e = eIn;
            QList<QPair<int, int>> spans;   // [başlangıç, bitiş)
            int dep = 0, last = 0;
            for (int k = 0; k < e.size(); ++k) {
                const QChar c = e[k];
                if (c == '(' || c == '[') ++dep;
                else if (c == ')' || c == ']') --dep;
                else if (dep == 0 && (c == '<' || c == '>' || c == '=' || c == '?' || c == '&' || c == '|' || c == '!' || c == ',' || c == ':')) return eIn;
                else if (dep == 0 && (c == '+' || c == '-' || c == '*' || c == '/') && k > 0) {
                    int pk = k - 1;
                    while (pk >= 0 && e[pk].isSpace()) --pk;
                    if (pk < 0 || QString("+-*/(").contains(e[pk])) continue;
                    if ((c == '+' || c == '-') && (e[pk] == 'e' || e[pk] == 'E') && pk > 0 && e[pk - 1].isDigit()) continue;
                    spans << qMakePair(last, k); last = k + 1;
                }
            }
            if (spans.isEmpty()) return eIn;
            spans << qMakePair(last, int(e.size()));
            QList<int> comps;
            int vmin = 0;
            for (const auto &sp : spans) {
                QString pt = e.mid(sp.first, sp.second - sp.first).trimmed();
                while (pt.startsWith('-') || pt.startsWith('+')) pt = pt.mid(1).trimmed();
                const QString t = exprType(pt);
                if (t.isEmpty() || compsOf(t) == 0) return eIn;
                comps << compsOf(t);
                if (compsOf(t) > 1) vmin = vmin ? qMin(vmin, compsOf(t)) : compsOf(t);
            }
            bool any = false;
            for (int c : comps) if (c > 1 && c > vmin) any = true;
            if (!any) return eIn;
            QString out = e;
            for (int i = spans.size() - 1; i >= 0; --i) {
                if (comps[i] <= 1 || comps[i] == vmin) continue;
                const QString raw = e.mid(spans[i].first, spans[i].second - spans[i].first);
                QString core = raw.trimmed();
                QString sign;
                while (core.startsWith('-') || core.startsWith('+')) { sign += core[0]; core = core.mid(1).trimmed(); }
                out.replace(spans[i].first, spans[i].second - spans[i].first,
                            " " + sign + "(" + core + ")." + QString("xyzw").left(vmin) + " ");
            }
            return out;
        };

        // (1) Fonksiyon çağrısı argümanları (iç içe çağrılar önce).
        std::function<QString(const QString &)> rewriteCalls = [&](const QString &text) -> QString {
            QString out;
            int pos = 0;
            static const QRegularExpression callRe(R"RX(\b(\w+)\s*\()RX");
            while (true) {
                const auto m = callRe.match(text, pos);
                if (!m.hasMatch()) { out += text.mid(pos); break; }
                const QString name = m.captured(1);
                const int open = m.capturedEnd() - 1;
                int close = -1;
                QStringList args;
                if (!splitCallArgs(text, open, &close, &args)) { out += text.mid(pos); break; }
                out += text.mid(pos, open + 1 - pos);
                for (QString &a : args) a = narrowArith(rewriteCalls(a));
                // HLSL lerp(): uç noktalardan biri skaler, diğeri vektörse skaler vektöre yayılır.
                if (name == "mix" && args.size() == 3) {
                    const QString t0 = exprType(args[0]), t1 = exprType(args[1]);
                    if (compsOf(t0) > 1 && t1 == "float") args[1] = t0 + "(" + args[1].trimmed() + ")";
                    else if (t0 == "float" && compsOf(t1) > 1) args[0] = t1 + "(" + args[0].trimmed() + ")";
                    // lerp(vec4, vec3, t): HLSL büyüğü küçüğe kısaltır (hue_shift)
                    else if (compsOf(t0) > 1 && compsOf(t1) > 1 && t0 != t1) {
                        const int c = qMin(compsOf(t0), compsOf(t1));
                        if (compsOf(t0) > c) args[0] = "(" + args[0].trimmed() + ")." + QString("xyzw").left(c);
                        else args[1] = "(" + args[1].trimmed() + ")." + QString("xyzw").left(c);
                    }
                    // lerp(a, b, bool): HLSL bool'u float'a yükseltir; GLSL mix(vecN, vecN, bool) yok
                    if (exprType(args[2]) == "bool") args[2] = "float(" + args[2].trimmed() + ")";
                }
                // HLSL pow/min/max/step/atan2/fmod...: bir argüman vektör, diğeri skaler ise skaler yayılır
                // (pow(color, 2.2 / gamma) — color_grading/tone_mapping, 4 sahne). GLSL aynı tür ister.
                static const QSet<QString> bin{"pow", "min", "max", "step", "mod", "atan", "distance", "dot", "reflect"};
                if (bin.contains(name) && args.size() == 2) {
                    const QString t0 = exprType(args[0]), t1 = exprType(args[1]);
                    const bool scalarOk = (name == "min" || name == "max" || name == "mod");   // GLSL'de (vecN, float) var
                    if (!scalarOk && compsOf(t0) > 1 && t1 == "float") args[1] = t0 + "(" + args[1].trimmed() + ")";
                    else if (compsOf(t1) > 1 && t0 == "float" && name != "dot" && name != "distance")
                        args[0] = t1 + "(" + args[0].trimmed() + ")";
                }
                for (int i = 0; i < args.size(); ++i) {
                    QString a = args[i];
                    if (funcParams.contains(name) && !overloaded.contains(name) && i < funcParams[name].size()) {
                        const QString pt = funcParams[name][i];
                        const QString at = exprType(a);
                        if (compsOf(pt) > 0 && compsOf(at) > 0 && at != pt) {
                            // sadece büyük->küçük kısaltma ve skaler->vektör yayılımı
                            if (compsOf(at) > compsOf(pt) || compsOf(at) == 1) a = narrow(a, at, pt);
                        }
                    }
                    out += a;
                    if (i + 1 < args.size()) out += ",";
                }
                out += ")";
                pos = close + 1;
            }
            return out;
        };
        src = rewriteCalls(src);

        // (2) Atama / bildirim: "[tür] ad[.swz] op= İFADE;" — tek satırlık ve İFADE türü kesin bilinen.
        {
            static const QRegularExpression asgRe(
                R"RX(^([ \t]*)(?:(float|vec2|vec3|vec4)[ \t]+)?(\w+)(\.[xyzw]{1,4}|\.[rgba]{1,4})?[ \t]*(=|\+=|-=|\*=|/=)[ \t]*([^;\n]+);)RX",
                QRegularExpression::MultilineOption);
            QString out;
            int last = 0;
            auto it = asgRe.globalMatch(src);
            while (it.hasNext()) {
                const auto m = it.next();
                QString lhsType = m.captured(2);
                const QString name = m.captured(3);
                const QString swz = m.captured(4);
                if (lhsType.isEmpty()) {
                    if (!sym.contains(name) || ambiguous.contains(name)) continue;
                    lhsType = swz.isEmpty() ? sym[name] : vecTypeOf(swz.size() - 1);
                } else if (!swz.isEmpty()) continue;
                const QString orig = m.captured(6);
                const QString rhs = narrowArith(orig);
                const QString rt = exprType(rhs);
                QString fixed = rhs;
                if (compsOf(lhsType) > 0 && compsOf(rt) > 0 && rt != lhsType
                    && (compsOf(rt) > compsOf(lhsType) || compsOf(rt) == 1))
                    fixed = narrow(rhs, rt, lhsType);
                if (fixed == orig) continue;
                out += src.mid(last, m.capturedStart(6) - last) + fixed;
                last = m.capturedEnd(6);
            }
            out += src.mid(last);
            src = out;
        }
        return src;
    }

    // HLSL'de olmayan ama GLSL'de yerleşik olan adlarla (mod, mix, fract...) shader kendi fonksiyonunu
    // tanımlayabiliyor (WE HLSL derlediği için çakışma yok). GLSL'de aynı imza yerleşiği yeniden
    // tanımlar ("overloaded functions must have the same parameter precision qualifiers"). Böyle bir
    // tanım varsa o adın tüm çağrıları kullanıcı fonksiyonuna gider (HLSL'de başka anlamı yoktu):
    // tanım ve çağrılar "_u_<ad>" olarak yeniden adlandırılır. fmod->mod eşlemesi bundan sonra
    // yapıldığı için onu etkilemez. (Game of Life: aligned_halftone "float mod(float,float)")
    static QString renameBuiltinShadows(const QString &srcIn) {
        static const QStringList names{"mod", "mix", "fract", "inversesqrt", "texture", "equal", "notEqual",
                                       "lessThan", "greaterThan", "lessThanEqual", "greaterThanEqual"};
        QString src = srcIn;
        for (const QString &n : names) {
            const QRegularExpression defRe(QString(R"RX(^[ \t]*(?:float[234]?|vec[234]|int|bool|mat[234])[ \t]+%1[ \t]*\()RX").arg(n),
                                           QRegularExpression::MultilineOption);
            if (!defRe.match(src).hasMatch()) continue;
            src.replace(QRegularExpression(QString(R"RX((?<![\w.])%1(?=\s*\())RX").arg(n)), "_u_" + n);
        }
        return src;
    }

    // WE shader'ları HLSL olarak derler: `if (f)` / `while (f)` koşulu float/int olabilir (0 dışı = true).
    // GLSL bool ister; koşul bool(...) ile sarılır (bool(bool) da geçerli olduğu için her koşula güvenli).
    // Önişlemci satırları (#if/#elif) atlanır. (Game of Life: canvas_prepare_undo, diffview_acquire_step)
    static QString fixScalarConditions(const QString &src) {
        QString out;
        out.reserve(src.size() + 64);
        const int n = src.size();
        int i = 0;
        auto ident = [](QChar c) { return c.isLetterOrNumber() || c == '_'; };
        while (i < n) {
            if (src[i] == '/' && i + 1 < n && src[i + 1] == '/') {          // satır yorumu
                const int e = src.indexOf('\n', i);
                const int end = e < 0 ? n : e;
                out += src.mid(i, end - i); i = end; continue;
            }
            if (src[i] == '/' && i + 1 < n && src[i + 1] == '*') {          // blok yorum
                const int e = src.indexOf("*/", i + 2);
                const int end = e < 0 ? n : e + 2;
                out += src.mid(i, end - i); i = end; continue;
            }
            if (src[i] == '#') {                                          // önişlemci satırı
                const int e = src.indexOf('\n', i);
                const int end = e < 0 ? n : e;
                out += src.mid(i, end - i); i = end; continue;
            }
            int kw = 0;
            if ((i == 0 || !ident(src[i - 1]))) {
                if (src.mid(i, 2) == "if" && (i + 2 >= n || !ident(src[i + 2]))) kw = 2;
                else if (src.mid(i, 5) == "while" && (i + 5 >= n || !ident(src[i + 5]))) kw = 5;
            }
            if (kw) {
                int j = i + kw;
                while (j < n && src[j].isSpace()) ++j;
                if (j < n && src[j] == '(') {
                    int depth = 0, k = j;
                    for (; k < n; ++k) {
                        if (src[k] == '(') ++depth;
                        else if (src[k] == ')' && --depth == 0) break;
                    }
                    if (k < n) {
                        const QString inner = src.mid(j + 1, k - j - 1);
                        out += src.mid(i, j - i) + "(bool(" + fixScalarConditions(inner) + "))";
                        i = k + 1; continue;
                    }
                }
            }
            out += src[i++];
        }
        return out;
    }

    // WE'nin shader dili C tarzı dönüşümleri kabul eder: "(float)x", "(int)(a+b)", "(uint)f(x)[0]".
    // GLSL'de bunlar float(x), int(a+b) ... olmalı. Yalnızca dönüşümden hemen sonraki tek bir
    // "birincil ifade" (isim/sayı/üye, parantezli ifade, çağrı/indeks ekleri, öncesinde tekli - + ! ~)
    // sarılır; "(float)a / b" -> "float(a) / b". "f(float)" gibi bildirimler (öncesinde isim var,
    // "return" hariç) ve sonrasında işlenen olmayan eşleşmeler dokunulmadan bırakılır.
    // Ayrıca son eki olmayan 8 haneli işaret-bitli hex literal'lere (0xFFFFFFFF) 'u' eklenir:
    // aksi halde GLSL bunu int(-1) sayıp bölmede işareti çevirebilir.
    static QString fixCStyleCasts(const QString &src) {
        auto isId = [](QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_'); };
        auto skipBalanced = [&](qsizetype i) -> qsizetype {      // src[i] '(' veya '['; kapanıştan sonraki indeks, yoksa -1
            int depth = 0;
            for (; i < src.size(); ++i) {
                const QChar c = src[i];
                if (c == QLatin1Char('(') || c == QLatin1Char('[')) ++depth;
                else if (c == QLatin1Char(')') || c == QLatin1Char(']')) { if (--depth == 0) return i + 1; }
            }
            return -1;
        };
        static const QRegularExpression castRe(R"(\(\s*(float|int|uint|bool)\s*\))");
        QString out;
        qsizetype last = 0;
        auto it = castRe.globalMatch(src);
        while (it.hasNext()) {
            const auto m = it.next();
            const qsizetype s = m.capturedStart();
            if (s < last) continue;
            qsizetype p = s - 1;
            while (p >= 0 && src[p].isSpace()) --p;
            if (p >= 0 && isId(src[p])) {                       // f(float) gibi: önceki token isim
                qsizetype q = p;
                while (q >= 0 && isId(src[q])) --q;
                if (src.mid(q + 1, p - q) != QLatin1String("return")) continue;
            }
            qsizetype i = m.capturedEnd();
            while (i < src.size() && src[i].isSpace()) ++i;
            const qsizetype opStart = i;
            while (i < src.size() && QStringLiteral("-+!~").contains(src[i])) {
                ++i;
                while (i < src.size() && src[i].isSpace()) ++i;
            }
            const qsizetype primStart = i;
            if (i < src.size() && src[i] == QLatin1Char('(')) {
                i = skipBalanced(i);
                if (i < 0) continue;
            } else {
                while (i < src.size() && (isId(src[i]) || src[i] == QLatin1Char('.'))) ++i;
            }
            if (i == primStart) continue;                       // işlenen yok (ör. "(float);")
            while (i < src.size() && (src[i] == QLatin1Char('(') || src[i] == QLatin1Char('['))) {
                i = skipBalanced(i);
                if (i < 0) break;
                while (i < src.size() && (isId(src[i]) || src[i] == QLatin1Char('.'))) ++i;   // .xyz
            }
            if (i < 0) continue;
            out += src.mid(last, s - last);
            out += m.captured(1) + QLatin1Char('(') + src.mid(opStart, i - opStart) + QLatin1Char(')');
            last = i;
        }
        out += src.mid(last);
        static const QRegularExpression hexRe(R"(\b(0[xX][89A-Fa-f][0-9A-Fa-f]{7})\b(?![uUlL0-9A-Za-z_]))");
        out.replace(hexRe, QStringLiteral("\\1u"));
        return out;
    }

    static Result transpile(const QString &vertSrcIn, const QString &fragSrcIn,
                             const QMap<QString, int> &combosIn,
                             const QStringList &includeDirs = QStringList()) {
        Result res;

        // 1) Satır sonu normalizasyonu + gerçek include çözümü (tahmin yok: bulunamazsa hata).
        QString vertSrc = vertSrcIn, fragSrc = fragSrcIn;
        vertSrc.replace("\r\n", "\n");
        fragSrc.replace("\r\n", "\n");
        {
            QStringList missing;
            QSet<QString> seenV, seenF;
            vertSrc = resolveIncludes(vertSrc, includeDirs, seenV, missing);
            fragSrc = resolveIncludes(fragSrc, includeDirs, seenF, missing);
            if (!missing.isEmpty()) {
                missing.removeDuplicates();
                res.error = "#include bulunamadı: " + missing.join(", ") + " (aranan: " + includeDirs.join(" ; ") + ")";
                return res;
            }
        }

        vertSrc = renameBuiltinShadows(fixScalarConditions(fixCStyleCasts(vertSrc)));
        fragSrc = renameBuiltinShadows(fixScalarConditions(fixCStyleCasts(fragSrc)));

        // 2) Combo'lar: dışarıdan gelenler + (include'lar dahil) kaynaklardaki [COMBO] varsayılanları.
        QMap<QString, int> combos = combosIn;
        {
            const QMap<QString, int> defs = parseComboDefaults(vertSrc, fragSrc);
            for (auto it = defs.constBegin(); it != defs.constEnd(); ++it)
                if (!combos.contains(it.key())) combos[it.key()] = it.value();
            if (!combos.contains("BLENDMODE")) combos["BLENDMODE"] = 0;
        }

        // 3) Koşullu bloklar şimdi değerlendirilir; devre dışı kod (ve içindeki uniform'lar) silinir.
        const QString vertEval = evalConditionals(vertSrc, combos);
        const QString fragEval = evalConditionals(fragSrc, combos);

        
        
        

QString preamble = "#version 440\n\n";

preamble += "precision highp float;\n";
preamble += "precision highp int;\n\n";

for (auto it = combos.constBegin(); it != combos.constEnd(); ++it) {
    // Geçerli makro adı olmayan anahtarlar (materyaldeki küçük harfli kopyalar hariç değil; sayı vb.) atlanır
    if (it.key().isEmpty() || it.key()[0].isDigit()) continue;
    preamble += QString("#define %1 %2\n").arg(it.key()).arg(it.value());
}

{
    QSet<QString> unknownCombos;
    // "#if 1" gibi sayılar makro adı değildir ("#define 1 0" qsb hatası veriyordu)
    static const QRegularExpression comboRe(R"((?:#if\s+|#ifdef\s+|defined\s*\(\s*)([A-Za-z_]\w*))");
    for (const QString &src : {vertSrc, fragSrc}) {
        auto it = comboRe.globalMatch(src);
        while (it.hasNext()) {
            const QString name = it.next().captured(1);
            if (!combos.contains(name)) unknownCombos.insert(name);
        }
    }
for (const QString &name : unknownCombos) {
        preamble += QString("#define %1 0\n").arg(name);
    }
}

if (!combos.contains("BLENDMODE")) {
    preamble += "#define BLENDMODE 0\n";
}

preamble += R"(
#define mul(a, b) ((b) * (a))

#define frac fract
#define saturate(x) clamp(x, 0.0, 1.0)
#define atan2 atan
#define ddx dFdx
#define ddy dFdy
#define CAST2(x) vec2(x)
#define CAST3(x) vec3(x)
#define CAST4(x) vec4(x)
#define CAST3X3(x) mat3(x)

// WE shader'ları dokuları düz (straight) alfalı varsayar. 2B efekt zincirinde girdiler Qt'nin önceden
// çarpılmış (premultiplied) dokuları: WE_PREMULTIPLIED_INPUT tanımlıysa örnek düz alfaya çevrilir.
vec4 texSample2D(sampler2D s, vec2 uv) {
    vec4 c = texture(s, uv);
#ifdef WE_PREMULTIPLIED_INPUT
    if (c.a > 0.0) c.rgb /= c.a;
#endif
    return c;
}

vec4 texSample2DLod(sampler2D s, vec2 uv, float lod) { return textureLod(s, uv, lod); }
// HLSL tex2D(s, float3/float4) ilk iki bileşeni kullanır (chromatic_aberration: texSample2D(g_Texture0, v_TexCoord))
vec4 texSample2D(sampler2D s, vec3 uv) { return texSample2D(s, uv.xy); }
vec4 texSample2D(sampler2D s, vec4 uv) { return texSample2D(s, uv.xy); }

)";
// HLSL log10 GLSL'de yok (tone_mapping): kaynak kendisi tanımlamıyorsa eklenir
{
    const QString both = vertSrc + "\n" + fragSrc;
    if (both.contains(QRegularExpression("\\blog10\\s*\\(")) && !both.contains(QRegularExpression("\\b\\w+\\s+log10\\s*\\([^;{]*\\)\\s*\\{"))
        && !both.contains(QRegularExpression("#\\s*define\\s+log10\\b"))) {
        preamble += "float log10(float x) { return log(x) * 0.4342944819; }\n"
                    "vec2 log10(vec2 x) { return log(x) * 0.4342944819; }\n"
                    "vec3 log10(vec3 x) { return log(x) * 0.4342944819; }\n"
                    "vec4 log10(vec4 x) { return log(x) * 0.4342944819; }\n";
    }
}

// HLSL adları (bazı workshop shader'ları doğrudan kullanıyor): yalnızca kaynakta geçip kaynak kendisi
// tanımlamıyorsa eklenir (kendi "lerp" fonksiyonunu ya da "#define float2" tanımını yapanlarla çakışmasın)
{
    const QString both = vertSrc + "\n" + fragSrc;
    static const QList<QPair<QString, QString>> aliases = {
        {"float2", "vec2"}, {"float3", "vec3"}, {"float4", "vec4"},
        {"float2x2", "mat2"}, {"float3x3", "mat3"}, {"float4x4", "mat4"},
        {"half", "float"}, {"half2", "vec2"}, {"half3", "vec3"}, {"half4", "vec4"},
        {"int2", "ivec2"}, {"int3", "ivec3"}, {"int4", "ivec4"},
        {"lerp", "mix"}, {"rsqrt", "inversesqrt"}, {"fmod", "mod"},
    };
    for (const auto &al : aliases) {
        const QRegularExpression used("\\b" + al.first + "\\b");
        const QRegularExpression ownDefine("#\\s*define\\s+" + al.first + "\\b");
        const QRegularExpression ownFunc("\\b\\w+\\s+" + al.first + "\\s*\\([^;{]*\\)\\s*\\{");
        if (both.contains(used) && !both.contains(ownDefine) && !both.contains(ownFunc))
            preamble += QString("#define %1 %2\n").arg(al.first, al.second);
    }
}

        
        
        QString vert = vertEval;
        QString frag = fragEval;

        // HLSL float -> int örtük dönüşümü GLSL'de yok: "int2 index = floor(cell);" (Minimal Sky) ve
        // "for (int i = u_MinFreqRange; i < u_MaxFreqRange; i++)" (float uniform) derlenmiyor, katman
        // hiç çizilmiyordu. int/ivec tanımlarının sağ tarafı ve int sayaçlı for koşulunun sağ tarafı
        // tip dönüşümüne sarılır (int(int) zararsız). Üst düzeyde virgül varsa (çoklu tanım) dokunulmaz.
        {
            auto topLevelComma = [](const QString &e) {
                int d = 0;
                for (QChar c : e) {
                    if (c == '(' || c == '[') ++d;
                    else if (c == ')' || c == ']') --d;
                    else if (c == ',' && d == 0) return true;
                }
                return false;
            };
            static const QRegularExpression declRe(
                R"(\b(int|int2|int3|int4|ivec2|ivec3|ivec4)(\s+)(\w+)(\s*)=(\s*)([^;{}]+);)");
            static const QRegularExpression forCondRe(
                R"((for\s*\(\s*int\s+(\w+)\s*=[^;]*;\s*)(\2)(\s*)(<=|<|>=|>|!=)(\s*)([^;]+);)");
            for (QString *src : {&vert, &frag}) {
                QString out; int last = 0;
                for (auto it = declRe.globalMatch(*src); it.hasNext();) {
                    const auto m = it.next();
                    const QString rhs = m.captured(6).trimmed();
                    out += src->mid(last, m.capturedStart() - last);
                    if (topLevelComma(rhs)) out += m.captured(0);
                    else out += m.captured(1) + m.captured(2) + m.captured(3) + m.captured(4) + "=" + m.captured(5)
                                + m.captured(1) + "(" + rhs + ");";
                    last = m.capturedEnd();
                }
                out += src->mid(last);
                *src = out;
                // int değişkene bileşik atama: HLSL "bar *= step(...)" işlemi float'ta yapıp int'e çevirir.
                // GLSL int *= float kabul etmez -> "bar = int(float(bar) * (İFADE));". Aynı ad float/vec
                // olarak da tanımlıysa (belirsiz) dokunulmaz. (Simple_Audio_Bars)
                {
                    QSet<QString> ints, others;
                    static const QRegularExpression intDecl(R"(\bint\s+(\w+)\s*[=;,)])");
                    static const QRegularExpression otherDecl(R"(\b(?:float|vec[234]|bool|uint)\s+(\w+)\s*[=;,)\[])");
                    for (auto it = intDecl.globalMatch(*src); it.hasNext();) ints.insert(it.next().captured(1));
                    for (auto it = otherDecl.globalMatch(*src); it.hasNext();) others.insert(it.next().captured(1));
                    static const QRegularExpression compRe(R"((^|[;{}\n])([ \t]*)(\w+)[ \t]*([-+*/])=[ \t]*([^;{}]+);)");
                    out.clear(); last = 0;
                    for (auto it = compRe.globalMatch(*src); it.hasNext();) {
                        const auto m = it.next();
                        const QString n = m.captured(3);
                        if (!ints.contains(n) || others.contains(n) || topLevelComma(m.captured(5))) continue;
                        out += src->mid(last, m.capturedStart() - last);
                        out += m.captured(1) + m.captured(2) + n + " = int(float(" + n + ") " + m.captured(4) + " ("
                               + m.captured(5).trimmed() + "));";
                        last = m.capturedEnd();
                    }
                    out += src->mid(last);
                    *src = out;
                    // float/vec'e bool işlenen: HLSL bool'u 0/1 float'a yükseltir ("barLeft *= isLeftChannel;").
                    QSet<QString> bools;
                    static const QRegularExpression boolDecl(R"(\bbool\s+(\w+)\s*[=;,)])");
                    for (auto it = boolDecl.globalMatch(*src); it.hasNext();) bools.insert(it.next().captured(1));
                    for (const QString &b : std::as_const(ints)) bools.remove(b);
                    if (!bools.isEmpty()) {
                        static const QRegularExpression boolUse(R"(\b(\w+)(\s*(?:[-+*/]=|=(?!=))\s*)(\w+)\s*;)");
                        out.clear(); last = 0;
                        for (auto it = boolUse.globalMatch(*src); it.hasNext();) {
                            const auto m = it.next();
                            if (!bools.contains(m.captured(3)) || bools.contains(m.captured(1)) || ints.contains(m.captured(1))) continue;
                            out += src->mid(last, m.capturedStart(3) - last) + "float(" + m.captured(3) + ")";
                            last = m.capturedEnd(3);
                        }
                        out += src->mid(last);
                        *src = out;
                    }
                }
                out.clear(); last = 0;
                for (auto it = forCondRe.globalMatch(*src); it.hasNext();) {
                    const auto m = it.next();
                    out += src->mid(last, m.capturedStart() - last);
                    out += m.captured(1) + m.captured(3) + m.captured(4) + m.captured(5) + m.captured(6)
                           + "int(" + m.captured(7).trimmed() + ");";
                    last = m.capturedEnd();
                }
                out += src->mid(last);
                *src = out;
            }
        }

        // GERÇEK VERİDEN DOĞRULANDI: WE'nin orijinal shader kaynakları (ör.
        // effects/pulse/pulse.frag) "sample" adında bir DEĞİŞKEN kullanıyor
        // ("vec4 sample = ..."). Bu HLSL'de sorun değil, ama bizim hedeflediğimiz
        // GLSL 4.0+'ta "sample" AYRILMIŞ bir anahtar kelime (per-sample gölgeleme
        // niteleyicisi) — bu yüzden "syntax error, unexpected SAMPLE" hatası
        // alıyorduk. Sadece bağımsız "sample" tanımlayıcısını (word-boundary),
        // "texSample2D" gibi alt-dizeleri BOZMADAN yeniden adlandırıyoruz.
        {
            static const QRegularExpression sampleKeywordRe(R"(\bsample\b)");
            vert.replace(sampleKeywordRe, "we_sample_var");
            frag.replace(sampleKeywordRe, "we_sample_var");
            // Diğer GLSL 4.x rezerve kelimeleri (HLSL/eski GLSL'de serbest tanımlayıcı): yeniden adlandır.
            static const QRegularExpression reservedRe(
                R"((?<![\w.])(input|output|filter|common|patch|buffer|shared|active|partition|resource|subroutine|superp)(?!\w))");
            vert.replace(reservedRe, "we_\\1_var");
            frag.replace(reservedRe, "we_\\1_var");
        }

        // GERÇEK VERİDEN DOĞRULANDI: effects/nitro.frag'da "max(0, albedo.rgb)"
        // gibi bir kalıp var — HLSL'de tamsayı 0, vec3'e örtük olarak yayılır
        // (implicit broadcast), ama GLSL'de max(int, vec3) diye bir overload
        // YOK ("no matching overloaded function found" hatası buradan geliyordu).
        // Sadece ikinci argüman AÇIKÇA bir vektör swizzle'ı (.rgb/.rgba/.xyz/.xyzw)
        // olduğunda tamsayı 0/1 literalini float'a çeviriyoruz; saf int
        // max/min çağrılarına dokunmuyoruz.
        {
            static const QRegularExpression intFloatBroadcastRe(
                R"(\b(max|min)\(\s*(\d+)\s*,(\s*[a-zA-Z_]\w*(?:\.(?:rgb|rgba|xyz|xyzw))))");
            auto fixLiteral = [](const QRegularExpressionMatch &m) {
                return m.captured(1) + "(" + m.captured(2) + ".0," + m.captured(3);
            };
            for (QString *src : {&vert, &frag}) {
                QString result;
                int lastPos = 0;
                auto it = intFloatBroadcastRe.globalMatch(*src);
                while (it.hasNext()) {
                    const QRegularExpressionMatch m = it.next();
                    result += src->mid(lastPos, m.capturedStart() - lastPos);
                    result += fixLiteral(m);
                    lastPos = m.capturedEnd();
                }
                result += src->mid(lastPos);
                *src = result;
            }
        }

        // GERÇEK VERİDEN DOĞRULANDI: WE'nin bazı orijinal shader kaynakları
        // (ör. effects/nitro/nitro.frag: "max(0, albedo.rgb)") HLSL'de geçerli
        // olan skaler-önce/vektör-sonra argüman sırasını kullanıyor. GLSL'de
        // SADECE max(vecN, float) (vektör-önce/skaler-sonra) tanımlı — ters
        // sıra "no matching overloaded function found" hatası veriyor. max/min
        // matematiksel olarak değişmeli (commutative) olduğundan argümanları
        // güvenle takas ediyoruz. Sadece iç içe parantez İÇERMEYEN basit ikinci
        // argümanları hedefliyoruz (yanlış eşleşme riskini önlemek için).
        {
            static const QRegularExpression maxMinScalarFirstRe(
                R"(\b(max|min)\(\s*(0|0\.0)\s*,\s*([^()]+?)\)(?!\s*\.\d)\))");
            static const QRegularExpression maxMinScalarFirstSimpleRe(
                R"(\b(max|min)\(\s*(0|0\.0)\s*,\s*([^(),]+)\))");
            vert.replace(maxMinScalarFirstSimpleRe, R"(\1(\3, \2))");
            frag.replace(maxMinScalarFirstSimpleRe, R"(\1(\3, \2))");
        }

        
        
        // Ses spektrumu dizileri (g_AudioSpectrum16Left[16] vb.): Qt ShaderEffect dizi uniform'u
        // desteklemiyor. Global diziye çevrilir, main() başında we_AudioTex dokusundan (64×6,
        // satırlar 16L,16R,32L,32R,64L,64R; we_audiotexture.cpp) doldurulur.
        for (QString *src : {&vert, &frag}) {
            // Satır başı şartı: "//uniform float g_AudioSpectrum16Left[16];" gibi yorumdaki bildirimler
            // dönüştürülmemeli (yoksa kullanılmayan dizi doldurulmaya çalışılıp derleme kırılıyordu)
            static const QRegularExpression audioRe(
                R"((?m)^[ \t]*uniform\s+float\s+(g_AudioSpectrum(16|32|64)(Left|Right))\s*\[\s*(\d+)\s*\]\s*;)");
            QString fill;
            QRegularExpressionMatchIterator ai = audioRe.globalMatch(*src);
            while (ai.hasNext()) {
                const QRegularExpressionMatch m = ai.next();
                const int size = m.captured(2).toInt();
                const int row = (size == 16 ? 0 : size == 32 ? 2 : 4) + (m.captured(3) == "Right" ? 1 : 0);
                fill += QString("    for (int we_i = 0; we_i < %1; ++we_i) %2[we_i] = texelFetch(we_AudioTex, ivec2(we_i, %3), 0).r;\n")
                            .arg(size).arg(m.captured(1)).arg(row);
            }
            if (fill.isEmpty()) continue;
            src->replace(audioRe, "float \\1[\\4];");
            static const QRegularExpression mainRe(R"(\bvoid\s+main\s*\(\s*\)\s*\{)");
            src->replace(mainRe, "void main() {\n" + fill);
            // Sona eklenir: sampler sırası WE doku yuvalarıyla (g_TextureN) eşleşiyor, başa koymak kaydırıyordu
            src->append("\nuniform sampler2D we_AudioTex;\n");
        }

        static const QRegularExpression uniformRe(
            // Hassasiyet niteleyicisi (lowp/mediump/highp) olabilir: "uniform lowp vec3 g_Tint;" (Retro)
            // eskiden eşleşmiyor, blok dışında kalıp Vulkan GLSL'de derlemeyi bozuyordu.
            R"(uniform\s+(?:(?:lowp|mediump|highp)\s+)?(sampler2D|float|vec2|vec3|vec4|mat3|mat4|int)\s+(\w+)\s*(?:\[\s*(\d+)\s*\])?\s*;([^\n]*))");

        QStringList samplerOrder;
        QMap<QString, QString> uniformType; 
        QMap<QString, int> uniformArraySize; // 0 = dizi değil
        QMap<QString, QString> materialKeyMap;
        QMap<QString, QVariant> defaultMap;

        auto scanUniforms = [&](const QString &src) {
            auto it = uniformRe.globalMatch(src);
            while (it.hasNext()) {
                const QRegularExpressionMatch m = it.next();
                const QString type = m.captured(1);
                const QString name = m.captured(2);
                const QString trailingComment = m.captured(4);

                if (!uniformType.contains(name)) uniformType[name] = type;
                if (!m.captured(3).isEmpty()) uniformArraySize[name] = m.captured(3).toInt();
                if (type == "sampler2D" && !samplerOrder.contains(name)) samplerOrder << name;

                
                static const QRegularExpression matRe(R"RX("material"\s*:\s*"([^"]+)")RX");
                static const QRegularExpression defRe(R"RX("default"\s*:\s*([\-0-9.]+|"[^"]*"))RX");
                const QRegularExpressionMatch matM = matRe.match(trailingComment);
                if (matM.hasMatch()) materialKeyMap[matM.captured(1)] = name;
                const QRegularExpressionMatch defM = defRe.match(trailingComment);
                if (defM.hasMatch()) {
                    QString rawDef = defM.captured(1);
                    if (rawDef.startsWith('"')) defaultMap[name] = rawDef.mid(1, rawDef.size() - 2);
                    else defaultMap[name] = rawDef.toDouble();
                }
            }
        };
        scanUniforms(vert);
        scanUniforms(frag);
        // Ses dokusu her zaman son sampler olsun (önceki indeksler WE doku yuvalarıyla eşleşmeli)
        if (samplerOrder.removeAll("we_AudioTex") > 0) samplerOrder << "we_AudioTex";

        
        // DÜZELTME: dizi tipi varying'ler (ör. "varying vec2 v_TexCoord[4];" —
        // blur/godrays/localcontrast gibi çok-tap örnekleme yapan pass'ların
        // vertex shader'larında yaygın) eskiden regex'e hiç uymuyordu (array
        // parantezi \w+;'den önce geldiği için match başarısız oluyordu). Bu
        // yüzden bu satır ASLA kaldırılmıyor, GLSL core profile'da geçersiz
        // "varying" anahtar kelimesi olduğu gibi kalıyor ve qsb derlemesi
        // "'varying' : no longer supported in core profile" hatasıyla
        // çöküyordu. Artık isteğe bağlı "[N]" dizi boyutu da yakalanıyor.
        static const QRegularExpression varyingRe(
            R"(varying\s+(vec2|vec3|vec4|float)\s+(\w+)\s*(?:\[\s*(\d+)\s*\])?\s*;)");
        QStringList varyingOrder;
        QMap<QString, QString> varyingType;
        QMap<QString, int> varyingArraySize; // 0 = dizi değil
        {
            auto it = varyingRe.globalMatch(vert);
            while (it.hasNext()) {
                const QRegularExpressionMatch m = it.next();
                const QString type = m.captured(1);
                const QString name = m.captured(2);
                if (!varyingOrder.contains(name)) {
                    varyingOrder << name;
                    varyingType[name] = type;
                    varyingArraySize[name] = m.captured(3).isEmpty() ? 0 : m.captured(3).toInt();
                }
            }
            
            it = varyingRe.globalMatch(frag);
            while (it.hasNext()) {
                const QRegularExpressionMatch m = it.next();
                const QString name = m.captured(2);
                if (!varyingOrder.contains(name)) {
                    varyingOrder << name;
                    varyingType[name] = m.captured(1);
                    varyingArraySize[name] = m.captured(3).isEmpty() ? 0 : m.captured(3).toInt();
                }
            }
        }

        // Dizi tipi varying'ler N ardışık "location" tüketir (her eleman kendi
        // location'ında); bu yüzden konum numaraları artık basit döngü index'i
        // (i) değil, önceki dizilerin boyutlarını hesaba katan bir toplam.
        QMap<QString, int> varyingLocation;
        {
            int cursor = 0;
            for (const QString &name : varyingOrder) {
                varyingLocation[name] = cursor;
                const int arr = varyingArraySize.value(name, 0);
                cursor += (arr > 0 ? arr : 1);
            }
        }

        
        
        
        
        {
            QMap<QString, QString> globals;
            for (auto it = uniformType.constBegin(); it != uniformType.constEnd(); ++it)
                if (compsOf(it.value()) > 0 && uniformArraySize.value(it.key(), 0) == 0) globals[it.key()] = it.value();
            for (auto it = varyingType.constBegin(); it != varyingType.constEnd(); ++it)
                if (varyingArraySize.value(it.key(), 0) == 0) globals[it.key()] = it.value();
            vert = fixHlslConversions(vert, globals);
            frag = fixHlslConversions(frag, globals);
            // HLSL skaler -> vektör yayılımı: "vec2 n = (bir float);" GLSL'de vec2(...) ister. Tekil bildirimlerin
            // sağ tarafı vecN(...) ile sarılır (vecN(vecN) ve vecN(daha büyük vektör) GLSL'de de geçerli).
            auto wrapVecDecls = [](const QString &src) {
                static const QRegularExpression declRe(R"(\b(vec[234]|float[234]|half[234])\s+(\w+)\s*=\s*)");
                QString out;
                int last = 0;
                auto it = declRe.globalMatch(src);
                while (it.hasNext()) {
                    const auto m = it.next();
                    if (m.capturedStart() < last) continue;
                    const int rhs = m.capturedEnd();
                    int depth = 0, i = rhs;
                    bool topComma = false;
                    for (; i < src.size(); ++i) {
                        const QChar c = src[i];
                        if (c == '(' || c == '[') ++depth;
                        else if (c == ')' || c == ']') --depth;
                        else if (c == ',' && depth == 0) { topComma = true; break; }
                        else if (c == ';' && depth == 0) break;
                        if (depth < 0) break;
                    }
                    if (topComma || i >= src.size() || src[i] != ';') continue;
                    const QString expr = src.mid(rhs, i - rhs).trimmed();
                    if (expr.startsWith(m.captured(1) + "(")) continue;
                    out += src.mid(last, rhs - last) + m.captured(1) + "(" + expr + ")";
                    last = i;
                }
                out += src.mid(last);
                return out;
            };
            vert = wrapVecDecls(vert);
            frag = wrapVecDecls(frag);
            // HLSL örtük dönüşümü: "uint x = a % b;" a/b float olabilir; GLSL'de % yalnızca tam sayılar için
            static const QRegularExpression intModRe(R"(\b(uint|int)\s+(\w+)\s*=\s*([^;%=]+?)\s*%\s*([^;]+);)");
            vert.replace(intModRe, "\\1 \\2 = \\1(\\3) % \\1(\\4);");
            frag.replace(intModRe, "\\1 \\2 = \\1(\\3) % \\1(\\4);");
        }

        const bool hasOwnMvp = uniformType.contains("g_ModelViewProjectionMatrix");
        // Matris BİLDİRİLMİŞ ama kullanılmıyor olabilir (godrays_cast.vert: uniform tanımlı, ama
        // gl_Position = vec4(a_Position, 1.0)). Bu durumda a_Position kırpma uzayındadır; piksel
        // koordinatı (WE_POS) yapılınca dörtgen ekran dışına taşıyor, doku koordinatı ortada sabit
        // kalıyor ve hüzmeler düz renge çöküyordu (Momo's Space Cafe'de mor gökyüzü).
        const bool usesMvp = hasOwnMvp
            && vert.count(QRegularExpression(R"(\bg_ModelViewProjectionMatrix\b)"))
               > vert.count(QRegularExpression(R"(uniform\s+mat4\s+g_ModelViewProjectionMatrix\b)"));
        if (hasOwnMvp) {
            uniformType.remove("g_ModelViewProjectionMatrix");
            vert.replace(QRegularExpression(R"(\bg_ModelViewProjectionMatrix\b)"), "WE_MVP");
            frag.replace(QRegularExpression(R"(\bg_ModelViewProjectionMatrix\b)"), "qt_Matrix");
        }

        
        
        
        
        
        
        
        
        static const QString MVP_ALIAS = "g_ModelViewProjectionMatrix";

        QString uniformBlock = "layout(std140, binding = 0) uniform buf {\n"
                                "    mat4 qt_Matrix;\n"
                                "    float qt_Opacity;\n"
                                "    vec2 we_ItemSize;\n";   // katmanın piksel boyutu (QML'de property we_ItemSize)
        QStringList nonSamplerOrdered;
        for (auto it = uniformType.constBegin(); it != uniformType.constEnd(); ++it) {
            if (it.value() != "sampler2D" && it.key() != MVP_ALIAS) nonSamplerOrdered << it.key();
        }
        for (const QString &name : nonSamplerOrdered) {
            const int arr = uniformArraySize.value(name, 0);
            uniformBlock += QString("    %1 %2%3;\n").arg(uniformType[name], name,
                                    arr > 0 ? QString("[%1]").arg(arr) : QString());
        }
        uniformBlock += "};\n\n";

        QString samplerDecls;
        for (int i = 0; i < samplerOrder.size(); ++i) {
            samplerDecls += QString("layout(binding = %1) uniform sampler2D %2;\n")
                                 .arg(i + 1).arg(samplerOrder[i]);
        }


        
        {
            vert.remove(uniformRe); 
            vert.remove(QRegularExpression(R"(attribute\s+vec3\s+a_Position\s*;)"));
            vert.remove(QRegularExpression(R"(attribute\s+vec2\s+a_TexCoord\s*;)"));
            // MVP'siz vertex shader'larda (WE'nin çok-pass efekt geçişleri: blur, downsample...)
            // a_Position zaten kırpma uzayında (-1..1, tam ekran dörtgen) ve gl_Position'a doğrudan
            // yazılıyor. Bunu piksel koordinatı (WE_POS) yapmak dörtgeni ekran dışına atıp geçişin hiç
            // çizilmemesine yol açıyordu. Böyle shader'larda Qt'nin kendi dönüşümü kullanılır.
            vert.replace(QRegularExpression(R"(\ba_Position\b)"), usesMvp ? "WE_POS" : "WE_CLIPPOS");
            vert.replace(QRegularExpression(R"(\ba_TexCoord\b)"), "qt_MultiTexCoord0");
            vert.replace(QRegularExpression(R"(\b)" + MVP_ALIAS + R"(\b)"), "WE_MVP");

            
            
            
            
            const QString vertexInputDecls =
                "layout(location = 0) in vec4 qt_Vertex;\n"
                "layout(location = 1) in vec2 qt_MultiTexCoord0;\n"
                // WE'de a_Position katmanın MERKEZİNE göre (-w/2..w/2, Y yukarı); Qt'nin qt_Vertex'i
                // ise 0..w, 0..h (sol-üst orijin, Y aşağı). WE_POS merkezli/Y-yukarı değeri üretir,
                // WE_MVP da aynı noktayı tekrar item uzayına çevirir; böylece gl_Position değişmez
                // ama v_Position gibi doğrudan kullanılan değerler WE ile aynı olur.
                "#define WE_POS vec3(qt_Vertex.x - we_ItemSize.x * 0.5, we_ItemSize.y * 0.5 - qt_Vertex.y, qt_Vertex.z)\n"
                "#define WE_MVP (qt_Matrix * mat4(1.0,0.0,0.0,0.0, 0.0,-1.0,0.0,0.0, 0.0,0.0,1.0,0.0, we_ItemSize.x * 0.5, we_ItemSize.y * 0.5, 0.0, 1.0))\n"
                "#define WE_CLIPPOS ((qt_Matrix * vec4(qt_Vertex.xy, 0.0, 1.0)).xyz)\n";

            QString varyingOutDecls;
            for (int i = 0; i < varyingOrder.size(); ++i) {
                const QString &name = varyingOrder[i];
                const int arr = varyingArraySize.value(name, 0);
                const QString arraySuffix = arr > 0 ? QString("[%1]").arg(arr) : QString();
                varyingOutDecls += QString("layout(location = %1) out %2 %3%4;\n")
                                        .arg(varyingLocation[name]).arg(varyingType[name], name, arraySuffix);
            }
            vert.remove(varyingRe);

            vert = preamble + uniformBlock + samplerDecls + vertexInputDecls + varyingOutDecls + vert;
        }

        
        {
            frag.remove(uniformRe);

            QString varyingInDecls;
            for (int i = 0; i < varyingOrder.size(); ++i) {
                const QString &name = varyingOrder[i];
                const int arr = varyingArraySize.value(name, 0);
                const QString arraySuffix = arr > 0 ? QString("[%1]").arg(arr) : QString();
                varyingInDecls += QString("layout(location = %1) in %2 %3%4;\n")
                                       .arg(varyingLocation[name]).arg(varyingType[name], name, arraySuffix);
            }
            frag.remove(varyingRe);

            frag.replace("gl_FragColor", "fragColor");
            frag.replace(QRegularExpression(R"(\b)" + MVP_ALIAS + R"(\b)"), "qt_Matrix");
            // Qt ShaderEffect katman opaklığını (WE objesinin "alpha"sı + üst öğeler) qt_Opacity ile
            // veriyor ve shader'ın uygulamasını bekliyor; WE shader'ları bunu bilmiyor. Uygulanmazsa
            // efektli katmanlar alpha'yı yok sayıp tam opak çiziliyordu (ör. alpha 0.23 bulutlar).
            // Çıktı önceden çarpılmış (premultiplied) olduğundan rgba birlikte ölçeklenir.
            {
                static const QRegularExpression mainSig(R"(\bvoid\s+main\s*\(\s*(?:void)?\s*\))");
                if (frag.contains(mainSig)) {
                    frag.replace(mainSig, "void we_effect_main()");
                    // Çıktı: WE düz alfa üretir; efekt zincirinde Qt'ye önceden çarpılmış verilir
                    // (yoksa alfası 0 olan yerlerdeki renk üstüne eklenmiş gibi görünüyordu).
                    frag += "\nvoid main() {\n    we_effect_main();\n"
                            "#ifdef WE_PREMULTIPLIED_INPUT\n    fragColor.rgb *= clamp(fragColor.a, 0.0, 1.0);\n#endif\n"
                            "    fragColor *= qt_Opacity;\n}\n";
                }
            }
            const QString fragOutDecl = "layout(location = 0) out vec4 fragColor;\n";

            frag = preamble + uniformBlock + samplerDecls
                 + varyingInDecls + fragOutDecl + frag;

            // HLSL'de fragment girdileri main parametresidir ve yazılabilir ("v_TexCoord.y = 1.0 - v_TexCoord.y",
            // Simple_Audio_Bars). GLSL'de 'in' salt okunur: yazılan girdi "<ad>_we_in" olarak yeniden adlandırılır,
            // aynı adla global bir kopya tanımlanır ve main()'in başında doldurulur.
            {
                static const QRegularExpression inRe(R"RX(layout\(location = \d+\) in (\w+) (\w+);)RX");
                QStringList copies;
                for (auto it = inRe.globalMatch(frag); it.hasNext();) {
                    const auto m = it.next();
                    const QString type = m.captured(1), name = m.captured(2);
                    const QRegularExpression wr("\\b" + name + "\\b(?:\\.[xyzwrgba]{1,4}|\\[[^\\]]*\\])?\\s*(?:[-+*/]?=(?!=)|\\+\\+|--)");
                    if (!frag.contains(wr)) continue;
                    copies << QString("%1 = %1_we_in;").arg(name);
                    frag.replace(m.captured(0), QString("%1_we_in;\n%2 %3;").arg(m.captured(0).chopped(1), type, name));
                }
                if (!copies.isEmpty()) {
                    static const QRegularExpression mainRe(R"RX(void\s+main\s*\(\s*\)\s*\{)RX");
                    int at = -1;
                    for (auto it = mainRe.globalMatch(frag); it.hasNext();) at = it.next().capturedEnd();
                    if (at >= 0) frag.insert(at, "\n    " + copies.join("\n    "));
                }
            }
        }

        res.success = true;
        res.vertGlsl = vert;
        res.fragGlsl = frag;
        res.samplerNames = samplerOrder;
        res.uniformTypeByName = uniformType;
        res.uniformNameByMaterialKey = materialKeyMap;
        res.uniformDefaultByName = defaultMap;
        return res;
    }

    
    
    
    // 2B efekt zinciri için: girdileri düz alfaya çevir, çıktıyı önceden çarpılmış ver (bkz. texSample2D)
    static QString premultipliedIO(QString glsl) {
        const int v = glsl.indexOf("#version");
        const int nl = v >= 0 ? glsl.indexOf('\n', v) : -1;
        if (nl >= 0) glsl.insert(nl + 1, "#define WE_PREMULTIPLIED_INPUT 1\n");
        return glsl;
    }

    static QString compileWithQsb(const QString &glslSource, const QString &stageLabel, QString *errorOut) {
        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                  + "/shader_qsb_cache";
        QDir().mkpath(cacheDir);

        const QString hash = QString(QCryptographicHash::hash(glslSource.toUtf8(), QCryptographicHash::Md5).toHex());

        // "_s2": aşama düzeltmesinden önce yanlış aşamayla derlenmiş önbellek dosyaları kullanılmasın
        const QString qsbPath = cacheDir + "/" + stageLabel + "_s2_" + hash + ".qsb";
        if (QFile::exists(qsbPath)) return qsbPath;

        
        
        
        // Aşama uzantıdan anlaşılıyor: "pfrag"/"mfrag" gibi etiketler de fragment'tir (eskiden .vert
        // olarak kaydedilip vertex aşaması diye derleniyordu; dFdx vb. bulunamıyordu)
        const QString ext = stageLabel.endsWith("frag") ? ".frag" : ".vert";
        const QString srcPath = cacheDir + "/" + stageLabel + "_" + hash + ext;
        QFile srcFile(srcPath);
        if (!srcFile.open(QIODevice::WriteOnly)) {
            if (errorOut) *errorOut = "Geçici GLSL dosyası yazılamadı: " + srcPath;
            return QString();
        }
        srcFile.write(glslSource.toUtf8());
        srcFile.close();

        QProcess qsb;
        // Bazı dağıtımlarda (ve otomatik başlatmada) qsb PATH'te değil: Qt'nin kendi bin klasörüne bak
        QString qsbExe = QStandardPaths::findExecutable("qsb");
        if (qsbExe.isEmpty())
            qsbExe = QStandardPaths::findExecutable("qsb", {QLibraryInfo::path(QLibraryInfo::BinariesPath)});
        qsb.start(qsbExe.isEmpty() ? QStringLiteral("qsb") : qsbExe, {"--glsl", "100,310 es,320 es,430,440", "-o", qsbPath, srcPath});
        qsb.waitForFinished(15000);

        if (qsb.exitCode() != 0) {
            if (errorOut) {
                *errorOut = "qsb derleme hatası (" + srcPath + "):\n" + QString::fromUtf8(qsb.readAllStandardError())
                            + QString::fromUtf8(qsb.readAllStandardOutput());
            }
            return QString();
        }

        if (!QFile::exists(qsbPath)) {
            if (errorOut) *errorOut = "qsb sıfır hatayla çıktı ama .qsb dosyası oluşmadı.";
            return QString();
        }
        return qsbPath;
    }
};
