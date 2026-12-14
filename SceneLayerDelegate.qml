import QtQuick 2.15
import QtMultimedia
import WeParticles 1.0

Item {
    id: layerRoot

    property int layerIndex: 0
    property var layerData: ({})

    // SceneScript'in yazdığı değerler (we_scenescript.cpp); null/-1 = script dokunmadı
    property var scriptOrigin: null
    property var scriptScale: null
    property var scriptAngles: null
    property var scriptColor: null
    property real scriptAlpha: -1
    property int scriptVisible: -1
    property string scriptText: ""
    // Bir atanın dönüşümü script/animasyonla değişince canlı ebeveyn matrisi (a b c d tx ty; WeSceneScripts)
    property var scriptParentWorld: null
    // Gizli bir ata (WE: görünürlük ebeveynden miras alınır)
    property bool scriptParentHidden: false
    // Script'in denetlediği doku animasyonu zamanı (sn; -1 = ortak saat). WeSceneScripts::texAnim
    property real scriptTexTime: -1
    readonly property bool scriptGeom: scriptOrigin !== null || scriptScale !== null || scriptAngles !== null
                                       || scriptParentWorld !== null
                                       || !!(layerData && layerData.scriptCreated)
    // Script konumu değiştirdiyse dikdörtgen ham geometriden hesaplanır (WE: y yukarı, açı derece,
    // saat yönü tersi). Ebeveyn zinciri bu yolda yok sayılır.
    readonly property var scriptRect: {
        if (!scriptGeom || !layerData || !layerData.geom || !parent) return null
        var g = layerData.geom
        var cw = Number(g.canvasW) || Number(parent.canvasW) || 1920, ch = Number(g.canvasH) || Number(parent.canvasH) || 1080
        var k = parent.width / cw
        // scriptAngles derece; ham g.angles sahne JSON'u gibi radyan
        var o = scriptOrigin || g.origin, sc = scriptScale || g.scale
        var an = scriptAngles || [g.angles[0] * 180 / Math.PI, g.angles[1] * 180 / Math.PI, g.angles[2] * 180 / Math.PI]
        var w = Math.abs(g.size[0] * sc[0]), h = Math.abs(g.size[1] * sc[1])
        var a = an[2] * Math.PI / 180
        var dx = (0.5 - (g.fx !== undefined ? g.fx : 0.5)) * w, dy = (0.5 - (g.fy !== undefined ? g.fy : 0.5)) * h
        var cx = o[0] + dx * Math.cos(a) - dy * Math.sin(a), cy = o[1] + dx * Math.sin(a) + dy * Math.cos(a)
        var rot = an[2]
        // Ebeveynli katman: yerel değerler ebeveynin dünya matrisiyle (a b c d tx ty) dünyaya taşınır
        var P = scriptParentWorld || g.parentWorld
        var psx = 1, psy = 1
        if (P && P.length === 6) {
            var px = P[0] * cx + P[2] * cy + P[4], py = P[1] * cx + P[3] * cy + P[5]
            psx = Math.sqrt(P[0] * P[0] + P[1] * P[1]); psy = Math.sqrt(P[2] * P[2] + P[3] * P[3])
            cx = px; cy = py; w *= psx; h *= psy
            rot += Math.atan2(P[1], P[0]) * 180 / Math.PI
        }
        // Metin: yazı boyutu yükleme anındaki (durağan) ölçeğe göre; script/ebeveyn ölçeği değişince oranı
        var P0 = g.parentWorld, s0x = Math.abs(g.scale[0]), s0y = Math.abs(g.scale[1])
        if (P0 && P0.length === 6) { s0x *= Math.sqrt(P0[0] * P0[0] + P0[1] * P0[1]); s0y *= Math.sqrt(P0[2] * P0[2] + P0[3] * P0[3]) }
        var tx = s0x > 1e-9 ? Math.abs(sc[0]) * psx / s0x : 1, ty = s0y > 1e-9 ? Math.abs(sc[1]) * psy / s0y : 1
        return { x: cx * k - w * k / 2, y: (ch - cy) * k - h * k / 2, w: w * k, h: h * k, r: -rot, tx: tx, ty: ty }
    }
    // Tam ekran katman (models/util/fullscreenlayer): WE'de kırpma uzayında çizilir, canvas'ı değil
    // görünür EKRANI kaplar. Canvas ekrandan farklı oranlıysa (cover ile taşan kısım kesilir) canvas'a
    // oturtmak katmanın ortasını gösteriyordu: Minimal Sky'da (1024² canvas, 16:9 ekran) ufuk
    // parlaması ekranın altından taşıp görünmüyordu.
    readonly property var screenRect: {
        if (scriptGeom || !layerData || !layerData.isFullscreen) return null
        var sc = parallaxScene
        if (!sc || !sc.parent) return null
        // Kırpma uzayı: kamera sarsıntısının ötelemesinden de etkilenmez
        return { x: -sc.x - (sc.shakeX || 0), y: -sc.y - (sc.shakeY || 0), w: sc.parent.width, h: sc.parent.height }
    }
    x: scriptRect ? scriptRect.x : screenRect ? screenRect.x : (layerData && layerData.xFrac !== undefined ? layerData.xFrac : 0) * parent.width
    y: scriptRect ? scriptRect.y : screenRect ? screenRect.y : (layerData && layerData.yFrac !== undefined ? layerData.yFrac : 0) * parent.height
    width: scriptRect ? scriptRect.w : screenRect ? screenRect.w : (layerData && layerData.wFrac !== undefined ? layerData.wFrac : 1) * parent.width
    height: scriptRect ? scriptRect.h : screenRect ? screenRect.h : (layerData && layerData.hFrac !== undefined ? layerData.hFrac : 1) * parent.height
    rotation: scriptRect ? scriptRect.r : ((layerData && layerData.rotation !== undefined) ? layerData.rotation : 0)
    z: (layerData && layerData.zOrder !== undefined) ? layerData.zOrder : layerIndex
    opacity: scriptAlpha >= 0 ? scriptAlpha : ((layerData && layerData.alpha !== undefined) ? layerData.alpha : 1)
    visible: !scriptParentHidden && (scriptVisible >= 0 ? scriptVisible === 1 : !(layerData && layerData.scriptHidden))
    // Kamera parallax'ı: sahne kaymasını bu katmanın derinliğiyle ölçekle (WallpaperOutput.qml)
    readonly property var parallaxScene: {
        var p = parent
        while (p && p.parallaxOn === undefined) p = p.parent
        return p
    }
    transform: [
        // Negatif x ölçeği (ayna), katmanın kendi merkezinde
        Scale {
            origin.x: layerRoot.width / 2; origin.y: layerRoot.height / 2
            xScale: (layerRoot.layerData && layerRoot.layerData.mirrorX === true) ? -1 : 1
        },
        Translate {
            // WE kuralı: WallpaperOutput.qml parallaxShift (kök origin − P) × amount × kök derinliği
            readonly property var sc: layerRoot.parallaxScene
            x: (sc && sc.parallaxOn && layerRoot.layerData) ? sc.parallaxShift(layerRoot.layerData.parallaxOrigin, layerRoot.layerData.parallaxDepth, 0) : 0
            y: (sc && sc.parallaxOn && layerRoot.layerData) ? sc.parallaxShift(layerRoot.layerData.parallaxOrigin, layerRoot.layerData.parallaxDepth, 1) : 0
        }
    ]
    // Metin kutusu WE'nin kaydettiği andaki metne göre boyutlanmış; içerik değişince (saat vb.)
    // taşabiliyor ve WE bunu kırpmıyor.
    clip: !(layerData && layerData.isText)

    // Katmanın çıktı referansı — şu an başka bir katman tarafından
    // kullanılmıyor, ama ileride (ör. gerçek ekran-uzayı framebuffer
    // yakalama eklenirse) diye tutuluyor.
    property var layerOutput: null

    // ÖNEMLİ: Gerçek Wallpaper Engine shader'ları (ör. shake.frag) g_Texture0'ı
    // "framebuffer" (gizli/otomatik dolan) olarak tanımlıyor — yani WE
    // içeride objenin kendi render edilmiş halini + altındaki içeriği o
    // objenin KENDİ dikdörtgeninde yakalayıp efekte veriyor. Bizim basit
    // motorumuzda bunun en yakın ve doğru yaklaşımı: HER ZAMAN bu katmanın
    // kendi görselini/videosunu göstermek VE efektlerin girdisi olarak
    // kullanmak. Önceki sürüm "copybackground" true olduğunda objenin kendi
    // görselini gizleyip bambaşka boyuttaki bir önceki katmanın TAM çıktısını
    // bu katmanın küçük dikdörtgenine basmaya çalışıyordu; bu hem objelerin
    // görsellerinin tamamen kaybolmasına hem de gerinmiş/yanlış görüntüye
    // yol açıyordu. Katmanlar artık birbirinden tamamen izole.
    readonly property bool isPuppet: !!(layerData && layerData.puppetPath)
    readonly property bool showOwnImage: !(layerData && layerData.isVideo) && !isPuppet && !isCompose

    // Kompozisyon katmanının girdisi: altındaki sahnenin bu katmanın dikdörtgenine düşen kısmı
    // WE kompozisyon katmanı arka planı EKRAN koordinatlarında okur: katman döndürülse de içerik ekranla
    // hizalı kalır. Arka plan, katmanın içine katmanın dönüşünün tersiyle (merkez etrafında) yerleştirilir.
    // Eskiden dönmemiş dikdörtgenden yakalanıp dönmüş katmana çiziliyordu: God of War IV'te -90° dönmüş,
    // 1.86× büyütülmüş Compose katmanı sahnenin dönmüş bir kopyasını ortada şerit olarak gösteriyordu.
    Item {
        id: composeViewport
        width: layerRoot.width
        height: layerRoot.height
        clip: true
        visible: layerRoot.isCompose
        ShaderEffectSource {
            readonly property real th: -layerRoot.rotation * Math.PI / 180
            readonly property real dx: -(layerRoot.x + layerRoot.width / 2)
            readonly property real dy: -(layerRoot.y + layerRoot.height / 2)
            transformOrigin: Item.TopLeft
            rotation: -layerRoot.rotation
            x: Math.cos(th) * dx - Math.sin(th) * dy + layerRoot.width / 2
            y: Math.sin(th) * dx + Math.cos(th) * dy + layerRoot.height / 2
            width: layerRoot.backgroundSource ? layerRoot.backgroundSource.width : 0
            height: layerRoot.backgroundSource ? layerRoot.backgroundSource.height : 0
            live: true
            sourceItem: layerRoot.isCompose ? layerRoot.backgroundSource : null
        }
    }
    ShaderEffectSource {
        id: composeView
        anchors.fill: parent
        visible: layerRoot.isCompose
        live: true
        hideSource: true
        sourceItem: layerRoot.isCompose ? composeViewport : null
    }

    // Puppet warp: iskeletle bükülen ağ (we_puppet.cpp); düz görselin yerine geçer
    WePuppet {
        id: layerPuppet
        anchors.fill: parent
        visible: layerRoot.isPuppet
        puppetPath: layerRoot.isPuppet ? layerData.puppetPath : ""
        texturePath: layerRoot.isPuppet && layerData.imagePath ? layerData.imagePath : ""
        meshSize: (layerRoot.isPuppet && layerData.meshSize) ? layerData.meshSize : Qt.size(0, 0)
        animationLayers: (layerRoot.isPuppet && layerData.animationLayers) ? layerData.animationLayers : []
    }

    // Katmanın kendi görseli. Doku animasyonlu bir sprite sheet ise (TEXS kareleri) içteki görsel
    // büyütülüp kaydırılarak o anki kare kırpılır; efektler bu kapsayıcıyı kaynak alır.
    Item {
        id: layerImage
        anchors.fill: parent
        // Katman kendi materyal shader'ıyla çiziliyorsa (main.cpp: materialShader) düz görsel çizilmez:
        // shader girdilerini kendi dokularından alır; görsel altta kalınca saydam yerlerden sızıyordu.
        visible: showOwnImage && !(layerData && layerData.materialShader)
        readonly property var frames: (layerData && layerData.spriteFrames) ? layerData.spriteFrames : []
        readonly property bool animated: frames.length > 1
        readonly property real sheetDuration: {
            var t = 0
            for (var i = 0; i < frames.length; ++i) t += Math.max(0, frames[i][4])
            return t
        }
        readonly property int frameIndex: {
            if (!animated || sheetDuration <= 0) return 0
            var t = (layerRoot.scriptTexTime >= 0 ? layerRoot.scriptTexTime : wallpaperOutputWindow.sharedTime) % sheetDuration
            for (var i = 0; i < frames.length; ++i) {
                t -= Math.max(0, frames[i][4])
                if (t < 0) return i
            }
            return frames.length - 1
        }
        readonly property var fr: animated ? frames[frameIndex] : [0, 0, 1, 1, 0]
        clip: animated
        Image {
            width: layerImage.width / Math.max(1e-6, layerImage.fr[2] - layerImage.fr[0])
            height: layerImage.height / Math.max(1e-6, layerImage.fr[3] - layerImage.fr[1])
            x: -layerImage.fr[0] * width
            y: -layerImage.fr[1] * height
            source: showOwnImage ? (layerData && layerData.imagePath ? layerData.imagePath : "") : ""
            fillMode: Image.Stretch
            asynchronous: true
            smooth: !layerRoot.noInterpolation
        }
    }

    // Düz renkli katman (models/util/solidlayer.json): rengi objenin "color" alanı.
    Rectangle {
        id: layerSolidRect
        anchors.fill: parent
        visible: !!(layerData && layerData.isSolid && !layerData.zeroSize)
        color: (layerData && layerData.colorHex) ? layerData.colorHex : "#ffffff"
    }

    // Metin objesi. İçerik script'li alanlarda başlangıç değeridir (SceneScript yok).
    FontLoader {
        id: layerFont
        source: (layerData && layerData.fontFile) ? layerData.fontFile : ""
    }
    // WE metin satırını yalnızca ascent kadar yüksek sayıyor (descent yok sayılır): ortalanmış metin
    // Qt'ninkinden descent/2, alta hizalı metin descent kadar aşağıda. Porsche 911 saatinde ölçüldü:
    // fark tam descent/2 (Atami 400 px: 95.6 × ölçek 1.629 / 2 = 78 canvas birimi).
    FontMetrics { id: layerTextMetrics; font: layerTextItem.font }
    readonly property real textBaselineShift: {
        if (!(layerData && layerData.isText)) return 0
        if (layerData.valign === "top") return 0
        return layerData.valign === "bottom" ? layerTextMetrics.descent : layerTextMetrics.descent / 2
    }
    // WE: opaquebackground → metin hedefi backgroundcolor ile temizlenir, alfa = obje alfası
    Rectangle {
        anchors.fill: parent
        visible: !!(layerData && layerData.isText && layerData.opaqueBackground)
        color: (layerData && layerData.backgroundHex) ? layerData.backgroundHex : "#000000"
    }
    Text {
        id: layerTextItem
        // Yatay ölçek (textScaleX) ayrı: metin ölçeksiz genişlikte dizilir, sonra yatayda sıkıştırılır.
        // Efekt zincirine giren metin kendi dikdörtgeninden yakalanıp katman boyutuna gerildiği için
        // aynı sonucu verir (dönüşüm ShaderEffectSource'ta yok sayılır, genişlik farkı yeterli).
        readonly property real scaleX: (layerData && layerData.textScaleX > 0) ? layerData.textScaleX : 1
        // Script/ebeveyn ölçeğinin durağan ölçeğe oranı (ör. medya paneli kapanırken x ölçeği 0'a iner)
        readonly property real dynX: layerRoot.scriptRect ? layerRoot.scriptRect.tx : 1
        readonly property real dynY: layerRoot.scriptRect ? layerRoot.scriptRect.ty : 1
        width: parent.width / (scaleX * Math.max(dynX, 0.001))
        height: parent.height / Math.max(dynY, 0.001)
        transform: Scale { xScale: layerTextItem.scaleX * layerTextItem.dynX; yScale: layerTextItem.dynY }
        visible: !!(layerData && layerData.isText) && dynX > 0.001 && dynY > 0.001
        // Script'li metinler (saat, tarih): her saniye çalıştırılır; script yoksa ya da
        // hata verirse sahnedeki başlangıç değeri gösterilir.
        property string dynText: ""
        text: layerRoot.scriptText !== "" ? layerRoot.scriptText
              : (dynText !== "" ? dynText : ((layerData && layerData.text) ? layerData.text : ""))
        Timer {
            interval: 1000
            repeat: true
            triggeredOnStart: true
            running: !!(layerData && layerData.isText && layerData.script)
            onTriggered: layerTextItem.dynText = WallpaperManager.evalTextScript(
                layerData.script, layerData.scriptProps || ({}), layerData.text || "")
        }
        color: (layerData && layerData.colorHex) ? layerData.colorHex : "#ffffff"
        font.family: layerFont.status === FontLoader.Ready ? layerFont.name
                     : ((layerData && layerData.fontFamily) ? layerData.fontFamily : "sans-serif")
        font.pixelSize: Math.max(1, ((layerData && layerData.pointFrac) ? layerData.pointFrac : 0.02) * layerRoot.parent.height)
        // WE font motoru: limitwidth → maxwidth genişlikte son boşluktan kaydırma; limitrows → en çok maxrows satır,
        // limituseellipsis ise son satır "…" ile kesilir; blockalign → kaydırılan satırlar iki yana yaslanır.
        readonly property bool weLimitWidth: !!(layerData && layerData.limitWidth)
        wrapMode: weLimitWidth ? Text.WordWrap : Text.NoWrap
        maximumLineCount: (layerData && layerData.limitRows) ? layerData.maxRows : 2147483647
        elide: (layerData && layerData.limitRows && layerData.ellipsis) ? Text.ElideRight : Text.ElideNone
        // Kaydırma öğe konumuyla değil iç boşlukla: karışım modlu metin ShaderEffectSource ile kendi
        // dikdörtgeninden yakalanıyor, öğeyi taşımak yakalanan görüntüyü değiştirmiyordu.
        readonly property real basePad: ((layerData && layerData.paddingFrac) ? layerData.paddingFrac : 0) * layerRoot.parent.height
        // Kaydırma genişliği = maxwidth: kutu daha genişse fazlası hizaya göre yan boşluklara eklenir.
        readonly property real wrapExtra: weLimitWidth
            ? Math.max(0, width - 2 * basePad - (layerData.maxWidthFrac || 0) * layerRoot.parent.height) : 0
        padding: basePad
        leftPadding: basePad + (layerData && layerData.halign === "left" ? 0 : layerData && layerData.halign === "right" ? wrapExtra : wrapExtra / 2)
        rightPadding: basePad + (layerData && layerData.halign === "right" ? 0 : layerData && layerData.halign === "left" ? wrapExtra : wrapExtra / 2)
        topPadding: basePad + layerRoot.textBaselineShift
        bottomPadding: basePad - layerRoot.textBaselineShift
        horizontalAlignment: (layerData && layerData.blockAlign && weLimitWidth) ? Text.AlignJustify
                             : (layerData && layerData.halign === "left") ? Text.AlignLeft
                             : (layerData && layerData.halign === "right") ? Text.AlignRight : Text.AlignHCenter
        verticalAlignment: (layerData && layerData.valign === "top") ? Text.AlignTop
                           : (layerData && layerData.valign === "bottom") ? Text.AlignBottom : Text.AlignVCenter
    }

    MediaPlayer {
        id: layerPlayer
        source: (layerData && layerData.isVideo && layerData.imagePath) ? layerData.imagePath : ""
        videoOutput: layerVideoOutput
        loops: MediaPlayer.Infinite
        audioOutput: AudioOutput { volume: 0; muted: true }
        onSourceChanged: if (source !== "") play()
        // Performans kuralı duraklattıysa (WallpaperOutput.wePaused) video da durur
        readonly property bool hold: layerRoot.Window.window ? layerRoot.Window.window.wePaused === true : false
        function sync() {
            if (hold) { if (playbackState === MediaPlayer.PlayingState) pause() }
            else if (playbackState === MediaPlayer.PausedState) play()
        }
        onHoldChanged: sync()
        onPlaybackStateChanged: sync()
    }

    VideoOutput {
        id: layerVideoOutput
        anchors.fill: parent
        visible: !!(layerData && layerData.isVideo)
        fillMode: VideoOutput.Stretch
    }

    // WE genericimage2'nin katman başı işlemleri: brightness, color (tint) ve toplama türü
    // colorBlendMode (9 add, 31 linear add). Sadece gerektiğinde zincire girer.
    readonly property real layerBrightness: (layerData && layerData.brightness !== undefined) ? Number(layerData.brightness) : 1
    readonly property var layerTint: (layerData && layerData.tint) ? layerData.tint : [1, 1, 1]
    readonly property bool layerAdditive: !!(layerData && (layerData.blendMode === 9 || layerData.blendMode === 31))
    // Arkadaki görüntüyü gerektiren karışım modları: WallpaperOutput bu katmana "altındaki her şey"in
    // yakalandığı bir öğe verir (backgroundSource); sonuç layer_blend.frag ile hesaplanır.
    readonly property int layerBlendMode: (layerData && layerData.blendMode) ? Number(layerData.blendMode) : 0
    readonly property bool needsBackgroundBlend: layerBlendMode > 0 && !layerAdditive
    // Kompozisyon/son işlem katmanı: girdisi altındaki sahne (WallpaperOutput segmenti)
    readonly property bool isCompose: !!(layerData && layerData.isCompose)
    // Görselin .tex'inde NoInterpolation (TEXI bayrağı 1): piksel sanatı, en yakın piksel ile örneklenir
    readonly property bool noInterpolation: !!(layerData && layerData.noInterpolation)
    readonly property bool needsBackground: needsBackgroundBlend || isCompose
    property var backgroundSource: null
    onBackgroundSourceChanged: rebuildLayerEffects()
    readonly property bool needsBase: Math.abs(layerBrightness - 1) > 0.001 || layerTint[0] !== 1 || layerTint[1] !== 1 || layerTint[2] !== 1
                                      || layerAdditive

    Component {
        id: layerBaseComponent
        ShaderEffect {
            anchors.fill: parent
            property variant source: ShaderEffectSource { hideSource: true; smooth: !layerRoot.noInterpolation }
            property real brightness: 1
            property real additive: 0
            property vector4d tint: Qt.vector4d(1, 1, 1, 1)
            fragmentShader: "qrc:/shaders/layer_base.frag.qsb"
        }
    }

    Component {
        id: layerBlendComponent
        ShaderEffect {
            anchors.fill: parent
            property variant source: ShaderEffectSource { hideSource: true; smooth: true }
            property variant background: ShaderEffectSource { smooth: true; live: true }
            property real mode: 0
            fragmentShader: "qrc:/shaders/layer_blend.frag.qsb"
        }
    }

    Item {
        id: layerEffectsHost
        anchors.fill: parent
    }

    // Tek bir "eff" (vertQsb/fragQsb/samplerNames/textures/uniformValues/
    // allUniformTypes) tanımından bir ShaderEffect için QML kaynak metni üretir.
    // Hem tek-pass efektler HEM DE çok-pass efektlerin (blur/godrays/shine gibi)
    // HER BİR alt pass'ı için kullanılıyor.
    function buildEffectQmlString(eff) {
        var qmlString = "import QtQuick 2.15\nimport WeParticles 1.0\n"
        qmlString += "ShaderEffect {\n"
        qmlString += "    anchors.fill: parent\n"
        qmlString += "    vertexShader: " + JSON.stringify(String(eff.vertQsb)) + "\n"
        qmlString += "    fragmentShader: " + JSON.stringify(String(eff.fragQsb)) + "\n"
        qmlString += "    property real g_Time: wallpaperOutputWindow.sharedTime\n"
        qmlString += "    property size g_Resolution: Qt.size(width, height)\n"
        qmlString += "    property size we_ItemSize: Qt.size(width, height)\n"
        // SceneScript efekt görünürlüğü: kapalı efekt çizilmez, zincirde girdisi (fxInput) bir sonrakine geçer
        qmlString += "    property bool fxEnabled: true\n"
        qmlString += "    property var fxInput: null\n"
        qmlString += "    visible: fxEnabled\n"

        var declaredProps = { "g_Time": true, "g_Resolution": true, "we_ItemSize": true }

        if (eff.textures && eff.samplerNames) {
            for (var t = 0; t < eff.samplerNames.length; t++) {
                var samplerName = eff.samplerNames[t]
                var texPath = eff.textures[t]

                if (samplerName === "we_AudioTex") {
                    // Ses spektrumu dokusu (WallpaperOutput.qml'deki WeAudioTexture)
                    qmlString += "    property var we_AudioTex: wallpaperOutputWindow.audioTextureItem\n"
                } else if (texPath) {
                    // WE doku bayrakları (TEXI): 1=NoInterpolation, 2=ClampUVs, 8=ClampUVsBorder.
                    // VARSAYILAN sarma REPEAT'tir (açık kaynak linux-wallpaperengine ile doğrulandı);
                    // Qt'de çıplak Image her zaman clamp olduğundan kayan/döşenen dokular (gürültü,
                    // akış, dalga) bozuluyordu. ShaderEffectSource wrapMode'u bunu düzeltir.
                    var texFlags = (eff.textureFlags && eff.textureFlags[t] !== undefined) ? Number(eff.textureFlags[t]) : 0
                    var wrapClamp = ((texFlags & 2) !== 0) || ((texFlags & 8) !== 0)
                    var smoothTex = ((texFlags & 1) === 0)
                    // WeTexture (we_texture.cpp): tek GPU dokusu, CPU kopyası yüklemeden sonra bırakılır.
                    // Eskiden ShaderEffectSource{ Image } sarmalayıcısı her doku için görüntü önbelleği +
                    // GPU dokusu + mipmap'li ara FBO tutuyordu (116 maskeli sahnede 1 GB+).
                    qmlString += "    property var " + samplerName + ": WeTexture {\n"
                    qmlString += "        repeat: " + (!wrapClamp) + "\n"
                    qmlString += "        smooth: " + smoothTex + "\n"
                    qmlString += "        mipmap: " + smoothTex + "\n"
                    qmlString += "        source: " + JSON.stringify(String(texPath)) + "\n"
                    qmlString += "    }\n"
                } else {
                    // Katmanın kendi görseli / önceki efekt / ara FBO: NoInterpolation katmanda en yakın piksel
                    qmlString += "    property ShaderEffectSource " + samplerName + ": ShaderEffectSource { wrapMode: ShaderEffectSource.ClampToEdge; smooth: !layerRoot.noInterpolation }\n"
                }
                declaredProps[samplerName] = true
                // DÜZELTME: "g_Texture{N}Resolution" burada eskiden sabit olarak
                // "Qt.size(width,height)" ile eziliyordu — bu hem YANLIŞ değer
                // (katmanın EKRANDAKİ piksel boyutu, kaynak dokunun GERÇEK piksel
                // boyutu değil) hem de YANLIŞ TİP (size = vec2, ama shader vec4
                // bekliyor; .zw kısmı hep sıfır kalıyordu). main.cpp zaten doğru
                // "kendi boyut / gerçek doku boyutu" vec4'ünü uniformValues +
                // allUniformTypes içinde hesaplayıp gönderiyor — aşağıdaki genel
                // uniform döngüsü bunu doğru işleyecek, burada artık dokunmuyoruz
                // ki o doğru değerin üstüne yazılmasın. Bu, blur/godrays gibi
                // çok-pass efektlerin gauss offsetlerinin doğru hesaplanması için
                // gerekli (bkz. runMultiPassEffect).
            }
        }

        if (eff.allUniformTypes) {
            for (var uniformName in eff.allUniformTypes) {
                if (uniformName === "g_Time" || uniformName === "qt_Matrix" || uniformName === "qt_Opacity") continue
                if (declaredProps[uniformName]) continue

                var type = eff.allUniformTypes[uniformName]

                // QML'de yerel bir "mat3" değer tipi yok (std140 dizilimi 3x vec4
                // dolgusu gerektirir, manuel eşleştirme ister); gerçek shader'larda
                // nadir görülüyor, şimdilik atlanıyor.
                if (type === "mat3") continue

                var val = (eff.uniformValues && eff.uniformValues[uniformName] !== undefined)
                               ? eff.uniformValues[uniformName] : undefined

                var qmlType = "real"
                if (type === "vec2") qmlType = "vector2d"
                else if (type === "vec3") qmlType = "vector3d"
                else if (type === "vec4") qmlType = "vector4d"
                else if (type === "int") qmlType = "int"
                else if (type === "mat4") qmlType = "matrix4x4"

                if (val !== undefined) {
                    // JSON'un ("constantshadervalues") elle verdiği açık değer — eski davranış.
                    if (qmlType === "real" || qmlType === "int") {
                        var numVal = Number(val)
                        if (isNaN(numVal)) numVal = 0
                        qmlString += "    property " + qmlType + " " + uniformName + ": " + numVal + "\n"
                    } else {
                        var neededArgs = 4
                        if (qmlType === "vector2d") neededArgs = 2
                        else if (qmlType === "vector3d") neededArgs = 3

                        var parts = String(val).trim().split(/\s+/).map(Number)
                        while (parts.length < neededArgs) parts.push(0)
                        parts = parts.slice(0, neededArgs)
                        qmlString += "    property " + qmlType + " " + uniformName + ": Qt." + qmlType + "(" + parts.join(",") + ")\n"
                    }
                } else {
                    // DÜZELTME: JSON'da açık değeri OLMAYAN uniform'lar — WE motorunun
                    // otomatik doldurduğu "global" uniform'lar (kamera/ekran matrisleri,
                    // parallax pozisyonu, ekran boyutu vb.) — eskiden HİÇ QML property'si
                    // almıyordu. Bu yüzden Qt "does not have a matching property" diye
                    // uyarıyordu ve o uniform'u kullanan efektler (ör. depthparallax)
                    // tanımsız/rastgele veriyle render oluyordu. Şimdi bilinen isimler için
                    // makul bir varsayılan, bilinmeyenler için tipe uygun nötr bir varsayılan
                    // (matris: birim, vektör: sıfır) veriliyor — shader en azından tanımlı,
                    // öngörülebilir veri alıyor.
                    if (/^g_Texture\d+Resolution$/.test(uniformName) && qmlType === "vector4d") {
                        // Değeri verilmemiş doku çözünürlüğü (kompozisyon katmanı vb. kendi görseli
                        // olmayan girdiler): sıfır bırakmak 1/0 = sonsuz örnekleme ofsetleri üretip
                        // (ör. blur_downsample4) tüm görüntüyü kenar pikseline çökertiyordu.
                        qmlString += "    property vector4d " + uniformName + ": Qt.vector4d(width, height, width, height)\n"
                    } else if (qmlType === "matrix4x4") {
                        qmlString += "    property matrix4x4 " + uniformName + ": Qt.matrix4x4()\n"
                    } else if (uniformName === "g_Screen") {
                        qmlString += "    property vector4d " + uniformName +
                                     ": Qt.vector4d(width, height, width > 0 ? 1/width : 0, height > 0 ? 1/height : 0)\n"
                    } else if ((uniformName === "g_TexelSize" || uniformName === "g_TexelSizeHalf")
                               && (qmlType === "vector2d" || qmlType === "vector4d")) {
                        // WE: vec2(1/genişlik, 1/yükseklik) çizilen hedefin (Half: yarısı). vec4 bildirilirse
                        // yalnız xy dolu. Verilmeyince 0 kalıyordu: Minimal Sky'da en-boy oranı 0/0 = NaN
                        // olup yıldızlar ve ufuk hiç çizilmiyordu.
                        var k = uniformName === "g_TexelSize" ? "1" : "0.5"
                        qmlString += "    property " + qmlType + " " + uniformName + ": Qt." + qmlType +
                                     "(width > 0 ? " + k + "/width : 0, height > 0 ? " + k + "/height : 0" +
                                     (qmlType === "vector4d" ? ", 0, 0" : "") + ")\n"
                    } else if (uniformName === "g_ParallaxPosition") {
                        // depthparallax.vert: prlxInput = g_ParallaxPosition * 2 - 1 → 0..1, merkez 0.5.
                        // WE: clamp(P / (W,H), 0, 1); P = kamera parallax noktası (gecikmeli).
                        // Sahnenin kamera parallax'ı kapalıysa sabit merkez (Leviathan Axe: WE'de fareyle
                        // oynamıyor). Eskiden -1..1 veriliyordu: fare dururken bile görüntü tam kayıyordu.
                        qmlString += "    property vector2d " + uniformName +
                                     ": (layerRoot.parallaxScene && layerRoot.parallaxScene.parallaxOn) ? Qt.vector2d(Math.max(0, Math.min(1, layerRoot.parallaxScene.parallaxPX / layerRoot.parallaxScene.canvasW)), Math.max(0, Math.min(1, layerRoot.parallaxScene.parallaxPY / layerRoot.parallaxScene.canvasH))) : Qt.vector2d(0.5, 0.5)\n"
                    } else if (uniformName === "g_PointerPosition" || uniformName === "g_PointerPositionLast") {
                        // 0..1, y yukarı (xray.vert: "Flip pointer screen space Y to match texture space Y")
                        qmlString += "    property vector2d " + uniformName +
                                     ": Qt.vector2d(wallpaperOutputWindow.mouseXFrac, 1 - wallpaperOutputWindow.mouseYFrac)\n"
                    } else if (uniformName.indexOf("Parallax") >= 0 || uniformName.indexOf("PointerPosition") >= 0 || uniformName.indexOf("MousePosition") >= 0) {
                        // -1..1 aralığında, ekran merkezine göre fare konumu (yaklaşık değer;
                        // WE'nin tam semantiği bilinmiyor ama statik/rastgele veriden iyi).
                        qmlString += "    property vector2d " + uniformName +
                                     ": Qt.vector2d((wallpaperOutputWindow.mouseXFrac - 0.5) * 2, (wallpaperOutputWindow.mouseYFrac - 0.5) * 2)\n"
                    } else if (qmlType === "vector2d") {
                        qmlString += "    property vector2d " + uniformName + ": Qt.vector2d(0,0)\n"
                    } else if (qmlType === "vector3d") {
                        qmlString += "    property vector3d " + uniformName + ": Qt.vector3d(0,0,0)\n"
                    } else if (qmlType === "vector4d") {
                        qmlString += "    property vector4d " + uniformName + ": Qt.vector4d(0,0,0,0)\n"
                    } else if (qmlType === "int") {
                        qmlString += "    property int " + uniformName + ": 0\n"
                    } else {
                        qmlString += "    property real " + uniformName + ": 0\n"
                    }
                }
                declaredProps[uniformName] = true
            }
        }

        qmlString += "}\n"
        return qmlString
    }

    // "eff" tanımından gerçek bir ShaderEffect QML nesnesi yaratır.
    // Script'e / keyframe'e bağlı efekt uniform'ları: WallpaperOutput.setupScripts bunları
    // WeSceneScripts'e kaydeder ({item, list})
    property var uniformBindings: []
    // Efekt dizinine göre oluşturulan öğe (SceneScript getEffect; çok-pass efektlerde kutu öğesi)
    property var effectItems: []
    // Kapalı efektleri atlayarak zincirin gerçek çıktısı
    function fxOut(it) {
        var guard = 0
        while (it && it.fxEnabled === false && guard++ < 64) it = it.fxInput
        return it
    }
    function bindChainInput(item, eff, inputItem) {
        if (!item || !eff.samplerNames || eff.samplerNames.length === 0) return
        if (eff.textures && eff.textures[0]) return
        var src = item[eff.samplerNames[0]]
        if (!src) return
        src.sourceItem = Qt.binding(function() { return item.fxEnabled ? layerRoot.fxOut(inputItem) : null })
        src.hideSource = true
    }
    // SceneScript'ten: efektin görünürlüğü ve materyal değerleri
    function setEffectVisible(index, on) {
        var it = effectItems[index]
        if (it && it.fxEnabled !== undefined) it.fxEnabled = !!on
    }
    function setEffectMaterial(index, key, value) {
        var it = effectItems[index]
        var effs = (layerData && layerData.effects) ? layerData.effects : []
        var eff = effs[index]
        if (!it || !eff || !eff.materialKeys) return
        var u = eff.materialKeys[key]
        if (!u || it[u] === undefined) return
        var t = (eff.allUniformTypes && eff.allUniformTypes[u]) || (eff.uniformTypes && eff.uniformTypes[u]) || ""
        var v = value
        // C++'tan gelen QVariantList JS dizisi değil (Array.isArray false); uzunluğa bak
        if (v !== null && typeof v === "object" && v.length !== undefined) {
            if (t === "vec2" || v.length === 2) v = Qt.vector2d(v[0], v[1])
            else if (t === "vec3" || v.length === 3) v = Qt.vector3d(v[0], v[1], v[2])
            else v = Qt.vector4d(v[0], v[1], v[2], v.length > 3 ? v[3] : 1)
        }
        it[u] = v
    }
    function createEffectItem(eff, uniqueName) {
        try {
            var created = Qt.createQmlObject(buildEffectQmlString(eff), layerEffectsHost, uniqueName)
            if (created && eff.scriptedUniforms && eff.scriptedUniforms.length > 0)
                uniformBindings.push({ item: created, list: eff.scriptedUniforms })
            return created
        } catch (err) {
            console.error("[QML Hatası - Katman '" + ((layerData && layerData.name) || "?") + "'] " + err.message)
            return null
        }
    }

    // "item"ın "index" numaralı sampler'ını "sourceItem"a bağlar — SADECE o
    // sampler statik bir dosyaya (eff.textures[index]) sahip DEĞİLSE (aksi halde
    // zaten sabit bir Image kullanıyordur, bağlamaya gerek yok).
    function bindSampler(item, eff, index, sourceItem) {
        if (!item || !eff.samplerNames || index >= eff.samplerNames.length) return
        if (eff.textures && eff.textures[index]) return
        var samplerName = eff.samplerNames[index]
        if (item[samplerName] && sourceItem) {
            item[samplerName].sourceItem = sourceItem
            // WE'de sadece zincirin SON çıktısı görünür; girdiyi (orijinal görsel / önceki
            // efekt) ekranda ayrıca çizme. Eskiden hepsi üst üste çiziliyordu ve son efektin
            // şeffaf bıraktığı yerlerden (ör. shake'in kaydırdığı kenarlar) eski görüntü sızıyordu.
            item[samplerName].hideSource = true
        }
    }

    // Bir ara FBO'ya bağlanan sampler için GERÇEK render boyutunu (downsample
    // dahil) hem dokunun kendisine (ShaderEffectSource.textureSize — gerçek GPU
    // rasterizasyonu bu boyutta yapılsın) hem de shader'a giden
    // "g_Texture{N}Resolution" uniform'una (offset/blur matematiği doğru
    // hesaplansın) yansıtır. "previous" bağlarında buna gerek yok — o değer
    // zaten main.cpp'de doğru hesaplanıp gömülüyor.
    // Katmanın canvas pikseli cinsinden boyutu: WE efekt yarıçaplarını (blur vb.) canvas
    // çözünürlüğündeki FBO piksellerine göre hesaplıyor; ekran boyutu kullanılırsa küçük
    // pencerede/ekranda efekt orantısız büyüyor (720px'te blur 5 kat).
    function canvasScale() {
        var sc = parallaxScene
        return (sc && sc.canvasW > 0 && sc.width > 0) ? sc.canvasW / sc.width : 1
    }
    // WE fbo biçimi: kayan noktalı biçimler (…16f, HDR sahnede rgba/rgb_backbuffer)
    // 16 bit float doku; 16 bit tamsayılı biçimler (rgba16161616, rgb161616) için Qt'de karşılık yok → 16F.
    // "uvs": "repeat" → sarmalı örnekleme (varsayılan kenara kırpma). width/height → sabit boyut.
    function applyFboFormat(item, eff, index, def) {
        if (!def || !item || !eff.samplerNames || index >= eff.samplerNames.length) return
        var src = item[eff.samplerNames[index]]
        if (!src) return
        var fmt = def.format || ""
        var hdr = !!(parallaxScene && parallaxScene.sceneGeneral && parallaxScene.sceneGeneral.hdr === true)
        var isFloat = fmt.indexOf("16") >= 0 || ((fmt === "rgba_backbuffer" || fmt === "rgb_backbuffer") && hdr)
        if (isFloat && src.format !== undefined) src.format = ShaderEffectSource.RGBA16F
        if (def.repeat && src.wrapMode !== undefined) src.wrapMode = ShaderEffectSource.Repeat
        if (def.width > 0 && def.height > 0 && src.textureSize !== undefined) src.textureSize = Qt.size(def.width, def.height)
    }
    function overrideFboResolution(item, eff, index, pixelW, pixelH, fboScale) {
        if (!item || !eff.samplerNames || index >= eff.samplerNames.length) return
        var resName = "g_Texture" + index + "Resolution"
        if (item[resName] !== undefined) {
            var k = canvasScale()
            var cw = Math.max(1, Math.round(layerRoot.width * k / (fboScale || 1)))
            var ch = Math.max(1, Math.round(layerRoot.height * k / (fboScale || 1)))
            item[resName] = Qt.vector4d(cw, ch, cw, ch)
        }
        var samplerName = eff.samplerNames[index]
        if (item[samplerName] && item[samplerName].textureSize !== undefined) {
            item[samplerName].textureSize = Qt.size(pixelW, pixelH)
        }
    }

    // Çok-pass bir efektin (eff.multiPass === true) tüm alt-pass'larını gerçek
    // bir render-graph olarak kurar: her pass kendi ShaderEffect'i, "target"ı
    // olan pass'lar bir sonraki pass'lara "fboItems" üzerinden isimle bağlanan
    // ara ShaderEffectSource'lar üretir, "target"ı OLMAYAN pass zincirin
    // GÖRÜNÜR son çıktısıdır (dıştaki katman zincirine oradan devam edilir).
    // NOT: FBO'lar gerçek ayrı bir framebuffer nesnesi değil — QtQuick'in
    // ShaderEffectSource + textureSize mekanizmasıyla eşdeğer şekilde taklit
    // ediliyor; bu, WE'nin asıl davranışına (downsample + ping-pong render
    // hedefleri) pratikte eşdeğer bir sonuç verir.
    function runMultiPassEffect(eff, uniqueBaseName, inputSourceItem) {
        var fboScaleByName = {}
        var fboDefByName = {}
        if (eff.fbos) {
            for (var f = 0; f < eff.fbos.length; f++) {
                fboScaleByName[eff.fbos[f].name] = eff.fbos[f].scale || 1
                fboDefByName[eff.fbos[f].name] = eff.fbos[f]
            }
        }

        var fboItems = {}
        var finalItem = null
        var pending = []   // henüz üretilmemiş FBO'yu okuyan bağlar: önceki karenin içeriği

        for (var p = 0; p < eff.passes.length; p++) {
            var subEff = eff.passes[p]
            // WE komut pass'ları: "copy" hedef FBO'ya kaynağın içeriğini, "swap" iki FBO'yu
            // değiş tokuş eder. Canlı ShaderEffectSource modelinde bu, ad -> üretici eşlemesinin
            // güncellenmesidir; kare sonundaki eşleme bir sonraki karede okunan içeriktir.
            if (subEff.command) {
                if (subEff.command === "copy") {
                    if (fboItems[subEff.source]) fboItems[subEff.target] = fboItems[subEff.source]
                } else if (subEff.command === "swap") {
                    var tmp = fboItems[subEff.source]
                    fboItems[subEff.source] = fboItems[subEff.target]
                    fboItems[subEff.target] = tmp
                }
                continue
            }
            var item = createEffectItem(subEff, uniqueBaseName + "_p" + p)
            if (!item) { finalItem = null; break }
            // Pass'ın script/animasyonlu sabitleri de bağlanır (WE her pass'ın constantshadervalues
            // script'ini çalıştırır; Game of Life: Canvas pass 2 birthSurvive -> shared.rulesetValid)
            if (subEff.scriptedUniforms && subEff.scriptedUniforms.length > 0)
                uniformBindings.push({ item: item, list: subEff.scriptedUniforms })

            var binds = subEff.bind || []
            for (var b = 0; b < binds.length; b++) {
                var bindName = binds[b].name
                var idx = binds[b].index
                if (bindName === "previous") {
                    bindSampler(item, subEff, idx, inputSourceItem)
                } else {
                    var producer = fboItems[bindName]
                    if (producer) bindSampler(item, subEff, idx, producer)
                    else pending.push({ item: item, eff: subEff, index: idx, name: bindName })
                    var scale = fboScaleByName[bindName] || 1
                    var fw = Math.max(1, Math.round(layerRoot.width / scale))
                    var fh = Math.max(1, Math.round(layerRoot.height / scale))
                    overrideFboResolution(item, subEff, idx, fw, fh, scale)
                    applyFboFormat(item, subEff, idx, fboDefByName[bindName])
                }
            }

            if (subEff.target) {
                fboItems[subEff.target] = item
            } else {
                finalItem = item
            }
        }

        // Kalıcı ("memory") FBO'lar: üreticisi kare sonunda belli olan ad. Kaynak öğe aynı zincirde
        // kendisini dolaylı okuduğu için ShaderEffectSource recursive olmalı (önceki kare dokusu).
        // İlk karede içerik boş (WE'de de FBO sıfırla başlar).
        for (var q = 0; q < pending.length; q++) {
            var pb = pending[q]
            var prod = fboItems[pb.name]
            if (!prod) continue
            bindSampler(pb.item, pb.eff, pb.index, prod)
            var sn = pb.eff.samplerNames ? pb.eff.samplerNames[pb.index] : null
            if (sn && pb.item[sn] && pb.item[sn].recursive !== undefined) pb.item[sn].recursive = true
        }

        return finalItem
    }

    function rebuildLayerEffects() {
        uniformBindings = []
        effectItems = []
        for (var i = layerEffectsHost.children.length - 1; i >= 0; i--) {
            layerEffectsHost.children[i].destroy()
        }

        var effects = (layerData && layerData.effects) ? layerData.effects : []

        // İlk efektin g_Texture0'ına bağlanacak sourceItem HER ZAMAN bu
        // katmanın kendi Image/VideoOutput'udur.
        var firstSourceItem = isCompose ? composeView
                            : isPuppet ? layerPuppet
                            : (layerData && layerData.isText) ? layerTextItem
                            : (layerData && layerData.isSolid) ? layerSolidRect
                            : ((layerImage.visible || (layerData && layerData.materialShader && !layerData.isVideo)) ? layerImage : layerVideoOutput)

        // brightness/tint (ve efekt yoksa toplama karışımı) temel görsel üzerinde
        if (needsBase && !(layerData && layerData.isSolid) && !(layerData && layerData.isText)) {
            var base = layerBaseComponent.createObject(layerEffectsHost)
            if (base) {
                base.brightness = layerBrightness
                base.tint = Qt.vector4d(layerTint[0], layerTint[1], layerTint[2], 1)
                base.additive = (layerAdditive && effects.length === 0) ? 1 : 0
                base.source.sourceItem = firstSourceItem
                firstSourceItem = base
            }
        }

        if (effects.length === 0) {
            layerOutput = firstSourceItem
            applyBackgroundBlend()
            return
        }

        var previousEffect = null
        var items = []

        for (var e = 0; e < effects.length; e++) {
            var eff = effects[e]
            var inputItem = (e === 0) ? firstSourceItem : previousEffect
            items.push(null)

            if (eff.multiPass) {
                // Çok-pass efekt kutusu kapatılamıyor: başlangıçta gizliyse hiç kurulmaz
                if (eff.fxHidden) continue
                // Çok-pass efekt (blur/godrays/shine vb.) — DÜZELTME: eskiden bu
                // efektler main.cpp tarafında komple atlanıyordu, hiç render
                // edilmiyordu. Şimdi gerçek bir alt render-graph olarak kuruluyor;
                // dıştaki katman zinciri için tek bir "kutu" gibi davranır (girdi
                // olarak inputItem'ı alır, çıktısı previousEffect olarak zincire
                // devam eder).
                var result = runMultiPassEffect(eff, "LayerEffect_" + layerIndex + "_" + e, layerRoot.fxOut(inputItem))
                if (result) { previousEffect = result; items[e] = result }
                continue
            }

            var newEffect = createEffectItem(eff, "LayerEffect_" + layerIndex + "_" + e)
            if (!newEffect) continue
            newEffect.fxInput = inputItem
            newEffect.fxEnabled = !eff.fxHidden
            bindChainInput(newEffect, eff, inputItem)

            previousEffect = newEffect
            items[e] = newEffect
        }
        effectItems = items

        layerOutput = layerRoot.fxOut(previousEffect) || firstSourceItem

        applyBackgroundBlend()

        // Toplama karışımı efekt zincirinin SONUNA uygulanır (WE: son birleştirme adımı)
        if (layerAdditive && previousEffect) {
            var blend = layerBaseComponent.createObject(layerEffectsHost)
            if (blend) {
                blend.additive = 1
                var lastFx = previousEffect
                blend.source.sourceItem = Qt.binding(function() { return layerRoot.fxOut(lastFx) })
                layerOutput = blend
            }
        }
    }

    // Zincirin son çıktısını arkadaki görüntüyle karıştır (WE genericimage BLENDMODE yolu)
    function applyBackgroundBlend() {
        if (!needsBackgroundBlend || !backgroundSource || !layerOutput) return
        var b = layerBlendComponent.createObject(layerEffectsHost)
        if (!b) return
        b.mode = layerBlendMode
        b.source.sourceItem = layerOutput
        b.background.sourceItem = backgroundSource
        // arkadaki görüntünün bu katmanın dikdörtgenine düşen kısmı (döndürme yok sayılır)
        b.background.sourceRect = Qt.binding(function() { return Qt.rect(layerRoot.x, layerRoot.y, layerRoot.width, layerRoot.height) })
        layerOutput = b
    }

    Component.onCompleted: rebuildLayerEffects()
    onLayerDataChanged: rebuildLayerEffects()
}
