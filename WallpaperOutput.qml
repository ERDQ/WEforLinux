import QtQuick
import QtQuick.Window 2.15
import QtMultimedia
import QtQuick.Particles 2.15
import WeParticles 1.0

// Tek bir fiziksel monitöre karşılık gelen duvar kağıdı çıktı penceresi.
// C++ tarafında her ekran için bir kopyası oluşturulur (bkz. OutputWindowManager, main.cpp).
Window {
    id: wallpaperOutputWindow
    objectName: "wallpaperOutputWindow"

    // Bu pencerenin hangi fiziksel monitöre ait olduğunu belirtir (QScreen::name()).
    // C++ (OutputWindowManager) bu pencereyi oluştururken initial property olarak set eder.
    property string screenName: ""

    width: Screen.width
    height: Screen.height
    visible: false
    color: "black"
    
    property string currentWallpaperFolder: ""
    property string currentWallpaperVideo: ""
    property var activeConfig: ({}) 
    property bool debugShowRippleTest: false 
    property bool debugShowParticleTest: true 

    
    
    
    
    
    property real mouseXFrac: 0.5
    property real mouseYFrac: 0.5
    property bool mousePressed: false
    signal cursorClicked(real xFrac, real yFrac)

    // WE kuralı: fare konumu her karede GLOBAL imleçten okunur (GetCursorPos + ScreenToClient),
    // imleç bir pencerenin üstündeyken de. Bölme sonucu kırpılmaz (başka monitördeyken 0..1 dışı).
    // GlobalCursor (we_globalcursor.h) Hyprland IPC ile; yoksa aşağıdaki MouseArea yolu kalır.
    Connections {
        target: FrameClock
        enabled: wallpaperOutputWindow.visible && !wallpaperOutputWindow.wePaused
        function onTick(dt) { GlobalCursor.poll() }
    }
    Connections {
        target: GlobalCursor
        function onChanged() {
            var s = wallpaperOutputWindow.screen
            if (!GlobalCursor.valid || !s || !(wallpaperOutputWindow.width > 0) || !(wallpaperOutputWindow.height > 0)) return
            wallpaperOutputWindow.mouseXFrac = (GlobalCursor.x - s.virtualX) / wallpaperOutputWindow.width
            wallpaperOutputWindow.mouseYFrac = (GlobalCursor.y - s.virtualY) / wallpaperOutputWindow.height
            if (!globalCursorLogged) {
                globalCursorLogged = true
                console.info("[CURSOR] global imleç (Hyprland IPC):", GlobalCursor.x, GlobalCursor.y,
                             "→", wallpaperOutputWindow.mouseXFrac.toFixed(3), wallpaperOutputWindow.mouseYFrac.toFixed(3))
            }
        }
        property bool globalCursorLogged: false
    }

    // ---- Performans kuralları (we_performance.cpp): 0 sürdür, 1 sustur, 2 duraklat ----
    readonly property int perfAction: Performance.actions[screenName] || 0
    readonly property bool audioSuppressed: perfAction >= 1
    // C++ öğeleri de bu adı okur (weItemPaused). Yeni wallpaper uygulanınca kısa süre çalışmasına izin
    // verilir: duraklatılmışken uygulanan sahne boş / ilk karesi gelmemiş kalmasın.
    readonly property bool wePaused: perfAction >= 2 && !pauseGrace.running
    Timer { id: pauseGrace; interval: 2500 }
    function syncPlayback(p) {
        if (wePaused) {
            if (p.playbackState === MediaPlayer.PlayingState) p.pause()
        } else if (p.playbackState === MediaPlayer.PausedState) {
            p.play()
        }
    }
    onWePausedChanged: {
        syncPlayback(player)
        syncPlayback(bgVideoPlayer)
    }

    property real sharedTime: 0
    // Shader'lardaki ses spektrumu (g_AudioSpectrum*) için doku sağlayıcı; ekran dışında, 1px
    property alias audioTextureItem: audioTexture
    WeAudioTexture { id: audioTexture; x: -8; y: -8; width: 1; height: 1 }
    // Shader zamanı (g_Time) ortak kare saatiyle ilerler (we_frameclock.h): ekran tazeleme hızında
    // (ör. 180 Hz) sürekli çizim yapılmasın
    Connections {
        target: FrameClock
        enabled: !wallpaperOutputWindow.wePaused
        function onTick(dt) { wallpaperOutputWindow.sharedTime += dt }
    }

    
    
    
    
    
    Item {
        id: wallpaperContentRoot
        anchors.fill: parent

    
    Item {
        id: bgImage
        anchors.fill: parent
        // Sadece _sceneLayers boşsa (yani obje-bazlı katman bilgisi yoksa,
        // ör. basit tek katmanlı eski format) devrede olan eski/yedek yol.
        // Çok objeli sahnelerde asıl render sceneLayersContainer üzerinden yapılır.
        visible: wallpaperOutputWindow.currentWallpaperVideo === "" &&
                 (wallpaperOutputWindow.activeConfig._sceneLayers || []).length === 0

        readonly property string resolvedVideoSrc: wallpaperOutputWindow.activeConfig._resolvedBackgroundVideo || ""
        readonly property bool isVideo: resolvedVideoSrc !== ""

        Image {
            id: bgStillImage
            visible: !bgImage.isVideo
            source: {
                if (bgImage.isVideo) return ""
                var real = wallpaperOutputWindow.activeConfig._resolvedBackgroundImage
                if (real && real !== "") return real
                return wallpaperOutputWindow.currentWallpaperFolder !== "" ? wallpaperOutputWindow.currentWallpaperFolder + "/preview.jpg" : ""
            }
            fillMode: Image.PreserveAspectCrop
            smooth: true

            
            
            width: bgImage.width + 36
            height: bgImage.height + 24
            x: -18 + (wallpaperOutputWindow.mouseXFrac - 0.5) * -30
            y: -12 + (wallpaperOutputWindow.mouseYFrac - 0.5) * -20
            Behavior on x { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
            Behavior on y { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
        }

        MediaPlayer {
            id: bgVideoPlayer
            // Yalnızca yedek arka plan GÖRÜNÜRKEN oynat. Sahne katmanları varken bgImage gizli ama oynatıcı
            // yine çalışıyordu: arka planı video olan sahnelerde (ör. loneliness, 4K 60 FPS) aynı video hem
            // burada hem katmanda iki kez çözülüyordu (CPU ve bellek iki katı).
            source: (bgImage.isVideo && bgImage.visible) ? bgImage.resolvedVideoSrc : ""
            videoOutput: bgVideoOutput
            loops: MediaPlayer.Infinite
            audioOutput: AudioOutput {
                volume: WallpaperManager.wallpaperVolume
                muted: WallpaperManager.wallpaperVolume <= 0.0 || wallpaperOutputWindow.audioSuppressed
            }
            onSourceChanged: if (source !== "") play()
            onPlaybackStateChanged: wallpaperOutputWindow.syncPlayback(bgVideoPlayer)
        }

        VideoOutput {
            id: bgVideoOutput
            anchors.fill: parent
            visible: bgImage.isVideo
            fillMode: VideoOutput.PreserveAspectCrop
        }
    }

    
    // Çok objeli sahne render zinciri (DOĞRU yol): her obje kendi görseli/videosu
    // ve KENDİ efekt zinciriyle izole bir katman olarak, SceneLayerDelegate.qml
    // aracılığıyla oluşturulur. Eski kod burada TÜM objelerin efektlerini tek
    // düz listede (_shaderEffects) birleştirip tek bir zincir gibi işliyordu;
    // bu da bir objenin efektinin başka bir objenin çıktısını girdi olarak
    // almasına ve ilk obje dışındaki objelerin hiç çizilmemesine yol açıyordu.
    Item {
        id: sceneLayersContainer
        // WE gibi: sahne canvas'ı oranı korunarak ekranı KAPLAYACAK şekilde ölçeklenir
        // (cover), ortalanır, taşan kısım pencere tarafından kesilir. Canvas boyutu
        // bilinmiyorsa (0) eski davranış: ekrana sığdır/ger.
        readonly property real canvasW: Number(wallpaperOutputWindow.activeConfig._sceneCanvasW) || 0
        readonly property real canvasH: Number(wallpaperOutputWindow.activeConfig._sceneCanvasH) || 0
        readonly property real coverScale: (canvasW > 0 && canvasH > 0)
            ? Math.max(parent.width / canvasW, parent.height / canvasH) : 0
        width: coverScale > 0 ? canvasW * coverScale : parent.width
        height: coverScale > 0 ? canvasH * coverScale : parent.height
        x: (parent.width - width) / 2
        y: (parent.height - height) / 2
        visible: (wallpaperOutputWindow.activeConfig._sceneLayers || []).length > 0
                 || (wallpaperOutputWindow.activeConfig._particleSystems || []).length > 0
                 || scene3d.ready
        readonly property var sceneGeneral: wallpaperOutputWindow.activeConfig._sceneGeneral || ({})

        // ---- Kamera sarsıntısı (general.camerashake) — WE kuralı ----
        //   t = speed² · sahneZamanı ; v = (cos t, sin 1.333t, 0)  (ortografik: z = 0)
        //   p = roughness³ ; p > 0.001 ve p ≠ 1 ise v = v/|v| · |v|^p
        //   ortografik genlik = amplitude · 0.01 · H (tuval yüksekliği); göz ve bakılan nokta v·genlik kadar ötelenir
        //   → ekranda tüm sahne −v·genlik kayar (y yukarı tuval birimi).
        readonly property bool shakeOn: sceneGeneral.cameraShake === true && sceneGeneral.ortho === true && canvasH > 0
        property real shakeTime: 0
        property real shakeX: 0
        property real shakeY: 0
        transform: Translate { x: sceneLayersContainer.shakeX; y: sceneLayersContainer.shakeY }
        Connections {
            target: FrameClock
            enabled: sceneLayersContainer.visible && sceneLayersContainer.shakeOn && !wallpaperOutputWindow.wePaused
            function onTick(frameTime) {
                var c = sceneLayersContainer, g = c.sceneGeneral
                c.shakeTime += frameTime
                var sp = Number(g.cameraShakeSpeed !== undefined ? g.cameraShakeSpeed : 3)
                var amp = Number(g.cameraShakeAmplitude !== undefined ? g.cameraShakeAmplitude : 0.5) * 0.01 * c.canvasH
                var r = Number(g.cameraShakeRoughness !== undefined ? g.cameraShakeRoughness : 1)
                var t = sp * sp * c.shakeTime
                var vx = Math.cos(t), vy = Math.sin(1.333 * t)
                var p = r * r * r
                if (p > 0.001 && p !== 1) {
                    var len = Math.sqrt(vx * vx + vy * vy)
                    if (len > 0) { var k = Math.pow(len, p) / len; vx *= k; vy *= k }
                }
                c.shakeX = -vx * amp * c.width / c.canvasW
                c.shakeY = vy * amp * c.height / c.canvasH
            }
        }
        onShakeOnChanged: if (!shakeOn) { shakeX = 0; shakeY = 0; shakeTime = 0 }

        // ---- Karışım modları için "altındaki her şey" segmentleri ----
        // WE'de bir katman karışırken arkadaki o ana kadar çizilmiş görüntüyü (_rt_FullFrameBuffer)
        // kullanır. Qt'de bunu elde etmek için z sırasına göre: karışım isteyen her katmanın ("bariyer")
        // altındaki tüm öğeler iç içe bir segment Item'ına taşınır; bariyer o segmenti
        // ShaderEffectSource ile yakalar. Segment normal şekilde de çizilmeye devam eder.
        property var blendSegments: []
        Component { id: segmentComponent; Item { property bool isBlendSegment: true } }
        onSceneGeneralChanged: arrangeTimer.restart()
        function arrangeBlendSegments() {
            var all = []
            for (var i = 0; i < children.length; ++i) {
                var c = children[i]
                if (c.isBlendSegment || c.delegate !== undefined) continue   // segment / Repeater
                all.push(c)
            }
            // önceki segmentlerin içindekileri de topla (yeniden düzenleme)
            for (var s = 0; s < blendSegments.length; ++s) {
                var seg = blendSegments[s]
                if (!seg) continue
                for (var k = seg.children.length - 1; k >= 0; --k) {
                    var ch = seg.children[k]
                    if (ch.isBlendSegment) continue
                    ch.parent = sceneLayersContainer
                    all.push(ch)
                }
            }
            for (var d = 0; d < blendSegments.length; ++d) if (blendSegments[d]) blendSegments[d].destroy()
            blendSegments = []
            all.sort(function(a, b) { return a.z - b.z })
            var prevSeg = null, prevBarrier = null
            var segs = []
            for (var j = 0; j < all.length; ++j) {
                var item = all[j]
                if (item.needsBackground !== true) continue
                var segItem = segmentComponent.createObject(sceneLayersContainer)
                segItem.width = Qt.binding(function() { return sceneLayersContainer.width })
                segItem.height = Qt.binding(function() { return sceneLayersContainer.height })
                segItem.z = item.z - 0.001
                if (prevSeg) { prevSeg.parent = segItem; prevSeg.z = -10000000 }
                if (prevBarrier) prevBarrier.parent = segItem
                for (var m = 0; m < all.length; ++m) {
                    var it = all[m]
                    if (it === item || it.needsBackground === true) continue
                    if (it.z < item.z && (!prevBarrier || it.z > prevBarrier.z)) it.parent = segItem
                }
                item.backgroundSource = segItem
                segs.push(segItem)
                prevSeg = segItem
                prevBarrier = item
            }
            blendSegments = segs
            setupScripts()
        }

        // ---- Kamera parallax'ı (general.cameraparallax) — WE kuralı ----
        // Ortografik sahnede, tuval pikseli ve y yukarı:
        //   etki  i  = mouseinfluence (fare parallax'ı yoksa 0; bkz. main.cpp cameraParallax)
        //   hedef P* = göz.xy + (W,H)·0.5·(1−i) + (W·fx, H·fy)·i      fx,fy: fare 0..1 (fy yukarı)
        //   gecikme > 0 ise P += (P* − P)·min((1 − gecikme/3)·10·dt, 1), değilse P = P*  (P başlangıçta 0,0)
        //   katman kayması = (kök.origin − P) · amount · kök.parallaxDepth   (çocuklar kökün değerleriyle)
        // Fare ortadayken bile merkezden uzak, derinlikli katmanlar kayıktır (WE'de de öyle).
        readonly property bool parallaxOn: sceneGeneral.cameraParallaxLayers === true && canvasW > 0 && canvasH > 0
        readonly property real parallaxAmount: Number(sceneGeneral.cameraParallaxAmount !== undefined ? sceneGeneral.cameraParallaxAmount : 0.5)
        property real parallaxPX: 0
        property real parallaxPY: 0
        // Katmanın ekran pikseli cinsinden kayması (eksen 0: x sağa, 1: y aşağı)
        function parallaxShift(org, pd, axis) {
            if (!parallaxOn || !org || !pd) return 0
            return axis === 0 ? (org[0] - parallaxPX) * parallaxAmount * pd[0] * width / canvasW
                              : -(org[1] - parallaxPY) * parallaxAmount * pd[1] * height / canvasH
        }
        Connections {
            target: FrameClock
            enabled: sceneLayersContainer.visible && sceneLayersContainer.parallaxOn && !wallpaperOutputWindow.wePaused
            function onTick(frameTime) {
                var c = sceneLayersContainer, g = c.sceneGeneral
                var inf = g.cameraParallax === true ? Number(g.cameraParallaxMouseInfluence) : 0
                var eye = g.cameraEye || [0, 0]
                var fx = Math.max(0, Math.min(1, wallpaperOutputWindow.mouseXFrac))
                var fy = Math.max(0, Math.min(1, 1 - wallpaperOutputWindow.mouseYFrac))
                var tx = eye[0] + c.canvasW * 0.5 * (1 - inf) + c.canvasW * fx * inf
                var ty = eye[1] + c.canvasH * 0.5 * (1 - inf) + c.canvasH * fy * inf
                var d = Number(g.cameraParallaxDelay !== undefined ? g.cameraParallaxDelay : 0.1)
                if (d > 0) {
                    var k = Math.min((1 - d / 3) * 10 * frameTime, 1)
                    c.parallaxPX += (tx - c.parallaxPX) * k
                    c.parallaxPY += (ty - c.parallaxPY) * k
                } else {
                    c.parallaxPX = tx
                    c.parallaxPY = ty
                }
            }
        }

        // ---- SceneScript (we_scenescript.cpp) ----
        property var scriptCreatedLayers: []
        Component { id: scriptLayerComponent; SceneLayerDelegate { } }
        WeSceneScripts { id: sceneScripts; layerFactory: sceneLayersContainer }
        // Fare olaylarını script'lere ilet (cursorDown/Up/Click/Move); konum tuval biriminde, y yukarı
        function scriptCursor(name, mx, my) {
            var c = sceneLayersContainer
            if (!(c.width > 0 && c.height > 0 && c.canvasW > 0)) return
            var px = mx - c.x, py = my - c.y
            sceneScripts.cursorEvent(name, px / c.width * c.canvasW, c.canvasH - py / c.height * c.canvasH,
                                     mx / Math.max(1, wallpaperOutputWindow.width), 1 - my / Math.max(1, wallpaperOutputWindow.height))
        }
        Connections {
            // tick() script yoksa hemen döner; çağrı maliyeti ihmal edilebilir
            target: FrameClock
            enabled: sceneLayersContainer.visible && !wallpaperOutputWindow.wePaused
            function onTick(frameTime) {
                // input.cursorWorldPosition (canvas, y yukarı) / cursorScreenPosition (0..1)
                var c = sceneLayersContainer
                if (c.width > 0 && c.height > 0 && c.canvasW > 0) {
                    var px = wallpaperOutputWindow.mouseXFrac * wallpaperOutputWindow.width - c.x
                    var py = wallpaperOutputWindow.mouseYFrac * wallpaperOutputWindow.height - c.y
                    sceneScripts.setCursor(px / c.width * c.canvasW, c.canvasH - py / c.height * c.canvasH,
                                           wallpaperOutputWindow.mouseXFrac, 1 - wallpaperOutputWindow.mouseYFrac)
                }
                sceneScripts.tick(frameTime)
            }
        }
        // thisScene.createLayer(model): script'in istediği modelden yeni bir görsel katman
        function createScriptLayer(model, workshopId) {
            var ld = WallpaperManager.resolveScriptLayer(wallpaperOutputWindow.activeConfig._extractDir || "", model, workshopId)
            if (!ld || !ld.imagePath) return null
            ld.scriptCreated = true
            ld.geom.canvasW = canvasW
            ld.geom.canvasH = canvasH
            var item = scriptLayerComponent.createObject(sceneLayersContainer, { layerData: ld })
            if (item) { scriptCreatedLayers.push(item); placeScriptLayer(item) }
            return item
        }
        // Sonradan oluşan / yeniden sıralanan katmanı z'sine göre doğru segmente koy: aksi halde
        // bir bariyerin (karışım, kompozisyon, kırılma) segmenti onu örtüyor ve yakalamıyordu.
        function placeScriptLayer(item) {
            if (!item) return
            for (var i = 0; i < blendSegments.length; ++i) {
                var sg = blendSegments[i]
                if (sg && item.z < sg.z + 0.001) { if (item.parent !== sg) item.parent = sg; return }
            }
            if (item.parent !== sceneLayersContainer) item.parent = sceneLayersContainer
        }
        function collectLayers(parentItem, out) {
            for (var i = 0; i < parentItem.children.length; ++i) {
                var c = parentItem.children[i]
                if (c.isBlendSegment) collectLayers(c, out)
                else if (c.layerData !== undefined && c.layerData && c.layerData.geom !== undefined) out.push(c)
            }
        }
        function setupScripts() {
            sceneScripts.clear()
            for (var d = 0; d < scriptCreatedLayers.length; ++d) if (scriptCreatedLayers[d]) scriptCreatedLayers[d].destroy()
            scriptCreatedLayers = []
            var layers = []
            collectLayers(sceneLayersContainer, layers)
            layers.sort(function(a, b) { return a.z - b.z })
            for (var i = 0; i < layers.length; ++i) sceneScripts.addLayer(layers[i])
            sceneScripts.setSceneObjects(sceneLayersContainer.sceneGeneral.objects || [])
            sceneScripts.setResolution(wallpaperOutputWindow.width, wallpaperOutputWindow.height,
                                       sceneLayersContainer.canvasW || wallpaperOutputWindow.width,
                                       sceneLayersContainer.canvasH || wallpaperOutputWindow.height)
            // Proje özellikleri: engine.userProperties + applyUserProperties() (project.json general.properties)
            var gp = ((wallpaperOutputWindow.activeConfig.general || {}).properties) || {}
            var up = {}
            for (var key in gp) if (gp[key] && gp[key].value !== undefined) up[key] = gp[key].value
            sceneScripts.setUserProperties(up)
            var n = 0
            for (var j = 0; j < layers.length; ++j) {
                var sc = layers[j].layerData.scripts || []
                for (var k = 0; k < sc.length; ++k) {
                    sceneScripts.addScript(layers[j], sc[k].property, sc[k].script, sc[k].scriptProps || ({}))
                    ++n
                }
                // Efekt örneklerinin visible script'leri (thisObject = efekt)
                var fx = layers[j].layerData.effects || []
                for (var f = 0; f < fx.length; ++f) {
                    if (!fx[f].visibleScript) continue
                    sceneScripts.addEffectScript(layers[j], f, fx[f].visibleScript.script, fx[f].visibleScript.scriptProps || ({}))
                    ++n
                }
            }
            // Sahne genel ayarlarının script'leri (bloom gücü/eşiği müziğe göre, ör. Bunk)
            var gsc = (sceneLayersContainer.sceneGeneral && sceneLayersContainer.sceneGeneral.scripts) || []
            for (var gi = 0; gi < gsc.length; ++gi) {
                if (gsc[gi].target === "bloom") {
                    // Efekt uniform'u gibi: sonuç doğrudan bloom shader'ının özelliğine yazılır
                    sceneScripts.addUniformBinding(bloomBright, gsc[gi].property, "float", gsc[gi])
                    ++n
                }
            }
            for (var u = 0; u < layers.length; ++u) {
                var ub = layers[u].uniformBindings || []
                for (var v = 0; v < ub.length; ++v)
                    for (var w = 0; w < ub[v].list.length; ++w) {
                        var su = ub[v].list[w]
                        sceneScripts.addUniformBinding(ub[v].item, su.uniform, su.type, su, layers[u])
                        ++n
                    }
            }
            for (var q = 0; q < layers.length; ++q) {
                var an = layers[q].layerData.animations || []
                for (var r = 0; r < an.length; ++r) { sceneScripts.addAnimation(layers[q], an[r].property, an[r].data); ++n }
            }
            if (n > 0 || sceneScripts.hasScripts()) sceneScripts.start()
        }
        Timer { id: arrangeTimer; interval: 0; onTriggered: sceneLayersContainer.arrangeBlendSegments() }

        // WE her kareye sahnenin "clearcolor"ı ile başlar; görsellerin şeffaf kaldığı yerlerde bu
        // renk görünür (eskiden pencerenin siyahı görünüyordu).
        // Temizleme tüm hedefi (ekranı) kaplar: kamera sarsıntısı kapsayıcıyı kaydırınca açılan kenar
        // pencerenin siyahını değil clearcolor'ı göstermeli.
        Rectangle {
            x: -sceneLayersContainer.x - sceneLayersContainer.shakeX
            y: -sceneLayersContainer.y - sceneLayersContainer.shakeY
            width: wallpaperOutputWindow.width; height: wallpaperOutputWindow.height
            z: -1000000
            visible: sceneLayersContainer.sceneGeneral.clearEnabled !== false
                     && sceneLayersContainer.sceneGeneral.hasUnsupported3D !== true
            readonly property var cc: sceneLayersContainer.sceneGeneral.clearColor || [0, 0, 0]
            color: Qt.rgba(cc[0], cc[1], cc[2], 1)
        }

        // 3B model objeleri (we_scene3d.cpp): WE shader'larıyla, kendi derinlik tamponunda çizilir.
        // 2B katmanların altında durur; kompozisyon/son işlem katmanları ve bloom onu da kapsar.
        WeScene3D {
            id: scene3d
            width: sceneLayersContainer.width; height: sceneLayersContainer.height
            // WE: objeler scene.json sırasıyla çizilir; 3B modeller ilk modelin sırasında (önceki
            // katmanların üstünde, sonrakilerin altında). Sıra bilinmiyorsa eskisi gibi en altta.
            z: Number(sceneLayersContainer.sceneGeneral.model3dOrder) >= 0
               ? Number(sceneLayersContainer.sceneGeneral.model3dOrder) - 0.5 : -999999
            sceneDir: (sceneLayersContainer.sceneGeneral.hasUnsupported3D === true && wallpaperOutputWindow.activeConfig._extractDir)
                      ? wallpaperOutputWindow.activeConfig._extractDir : ""
            visible: ready
        }

        // DOĞRULANDI (WE kodundan): ortho sahnede tüm obje türleri (görsel, parçacık,
        // metin...) objects dizisi sırasıyla çizilir. İki Repeater AYNI üst Item'ın
        // altında olduğu için Qt, çocukları z değerine göre birlikte sıralar.
        Repeater {
            model: wallpaperOutputWindow.activeConfig._sceneLayers || []
            onItemAdded: arrangeTimer.restart()
            delegate: Component {
                SceneLayerDelegate {
                    layerIndex: index
                    layerData: modelData
                }
            }
        }

    // Partikül sistemleri: WE preset'ini doğrudan simüle eden C++ item'ı (we_particles.cpp).
    // sceneLayersContainer canvas'ı kapladığı için item da canvas'ı kaplar; canvas -> piksel
    // dönüşümünü item kendisi yapar. z: objects dizisindeki sıra (katmanlarla aynı yığında).
    Repeater {
        model: wallpaperOutputWindow.activeConfig._particleSystems || []
        onItemAdded: arrangeTimer.restart()
        delegate: WeParticles {
            id: particleItem
            width: sceneLayersContainer.width; height: sceneLayersContainer.height
            // 3B sahnede (WeScene3D hazırsa) partiküller sahnenin kamerasıyla çizilir
            scene3D: scene3d.ready
            viewProjection: scene3d.viewProjection
            cameraRight: scene3d.cameraRight
            cameraUp: scene3d.cameraUp
            // REFRACT partikülleri altlarındaki sahneyi büker: segment bariyeri olur, arkadaki
            // görüntüyü bu (ekran dışında, 1px) ShaderEffectSource'tan doku olarak alır
            property var backgroundSource: null
            readonly property bool needsBackground: hasRefract
            backgroundTexture: hasRefract ? refractBg : null
            ShaderEffectSource {
                id: refractBg
                x: -4; y: -4; width: 1; height: 1
                live: true
                hideSource: false
                sourceItem: particleItem.backgroundSource
                // Ekran ölçeklemesinde (HiDPI) arka plan düşük çözünürlükte yakalanıp bulanık görünmesin
                readonly property real dpr: particleItem.Window.window ? particleItem.Window.window.devicePixelRatio : 1
                textureSize: Qt.size(Math.max(1, particleItem.width * dpr), Math.max(1, particleItem.height * dpr))
            }
            transform: Translate {
                x: sceneLayersContainer.parallaxShift(modelData.parallaxOrigin, modelData.parallaxDepth, 0)
                y: sceneLayersContainer.parallaxShift(modelData.parallaxOrigin, modelData.parallaxDepth, 1)
            }
            z: modelData.zOrder !== undefined ? modelData.zOrder : 0
            config: modelData
            mouseX: wallpaperOutputWindow.mouseXFrac * wallpaperOutputWindow.width - sceneLayersContainer.x
            mouseY: wallpaperOutputWindow.mouseYFrac * wallpaperOutputWindow.height - sceneLayersContainer.y
        }
    }

    }

    // Bloom (scene.json general.bloom): WE'nin LDR bloom zinciri — assets/shaders/
    // downsample_quarter_bloom (eşik, 1/4), downsample_eighth_blur_v (dikey gauss, 1/8),
    // blur_h_bloom (yatay gauss, 1/8), combine (sahne + bloom). Aynı formüller bloom_*.frag'da.
    Item {
        id: bloomChain
        readonly property var g: sceneLayersContainer.sceneGeneral
        readonly property bool active: sceneLayersContainer.visible && g.bloom === true
        x: sceneLayersContainer.x; y: sceneLayersContainer.y
        width: sceneLayersContainer.width; height: sceneLayersContainer.height
        z: 700
        visible: active
        readonly property size eighth: Qt.size(Math.max(1, Math.round(width / 8)), Math.max(1, Math.round(height / 8)))

        ShaderEffectSource {
            id: bloomScene
            sourceItem: bloomChain.active ? sceneLayersContainer : null
            live: true; hideSource: false; visible: false
            textureSize: Qt.size(Math.max(1, Math.round(bloomChain.width / 2)), Math.max(1, Math.round(bloomChain.height / 2)))
            smooth: true
        }
        ShaderEffect {
            id: bloomBright
            anchors.fill: parent; visible: false
            property variant source: bloomScene
            property real threshold: Number(bloomChain.g.bloomThreshold !== undefined ? bloomChain.g.bloomThreshold : 0.65)
            property real strength: Number(bloomChain.g.bloomStrength !== undefined ? bloomChain.g.bloomStrength : 2)
            property vector2d texel: Qt.vector2d(1 / Math.max(1, bloomScene.textureSize.width), 1 / Math.max(1, bloomScene.textureSize.height))
            readonly property var t: bloomChain.g.bloomTint || [1, 1, 1]
            property vector4d tint: Qt.vector4d(t[0], t[1], t[2], 1)
            fragmentShader: "qrc:/shaders/bloom_bright.frag.qsb"
        }
        ShaderEffectSource { id: bloomBrightSrc; sourceItem: bloomChain.active ? bloomBright : null; textureSize: bloomChain.eighth; visible: false; smooth: true }
        ShaderEffect {
            id: bloomBlurV
            anchors.fill: parent; visible: false
            property variant source: bloomBrightSrc
            property vector2d step: Qt.vector2d(0, 1 / bloomChain.eighth.height)
            fragmentShader: "qrc:/shaders/bloom_blur.frag.qsb"
        }
        ShaderEffectSource { id: bloomBlurVSrc; sourceItem: bloomChain.active ? bloomBlurV : null; textureSize: bloomChain.eighth; visible: false; smooth: true }
        ShaderEffect {
            id: bloomBlurH
            anchors.fill: parent; visible: false
            property variant source: bloomBlurVSrc
            property vector2d step: Qt.vector2d(1 / bloomChain.eighth.width, 0)
            fragmentShader: "qrc:/shaders/bloom_blur.frag.qsb"
        }
        ShaderEffectSource { id: bloomBlurHSrc; sourceItem: bloomChain.active ? bloomBlurH : null; textureSize: bloomChain.eighth; visible: false; smooth: true }
        ShaderEffect {
            anchors.fill: parent
            property variant source: bloomBlurHSrc
            fragmentShader: "qrc:/shaders/bloom_combine.frag.qsb"
        }
    }

    
    
    MediaPlayer {
        id: player
        objectName: "player"
        source: wallpaperOutputWindow.currentWallpaperVideo.includes(".html") ? "" : wallpaperOutputWindow.currentWallpaperVideo
        videoOutput: videoOutput
        loops: MediaPlayer.Infinite
        
        
        
        audioOutput: AudioOutput {
            volume: WallpaperManager.wallpaperVolume
            muted: WallpaperManager.wallpaperVolume <= 0.0 || wallpaperOutputWindow.audioSuppressed
        }
        onPlaybackStateChanged: wallpaperOutputWindow.syncPlayback(player)
    }

    VideoOutput {
        id: videoOutput
        anchors.fill: parent
        fillMode: VideoOutput.PreserveAspectCrop
        visible: !wallpaperOutputWindow.currentWallpaperVideo.includes(".html") && wallpaperOutputWindow.currentWallpaperVideo !== ""
    }

    
    // Web wallpaper'ı yalnızca HTML açıkken oluştur. Eskiden WebEngineView her zaman vardı: web sayfası
    // olmayan her wallpaper'da da Chromium alt süreçleri (~300 MB) başlatılıp açık kalıyordu.
    Loader {
        id: webWallpaper
        anchors.fill: parent
        active: wallpaperOutputWindow.currentWallpaperVideo.includes(".html")
        visible: active
        // Ayrı dosya: QtWebEngine modülü ancak bu Loader etkinleşince yüklenir.
        source: active ? "WebWallpaper.qml" : ""
        onLoaded: {
            item.pageUrl = Qt.binding(() => wallpaperOutputWindow.currentWallpaperVideo)
            item.paused = Qt.binding(() => wallpaperOutputWindow.wePaused)
            item.muted = Qt.binding(() => wallpaperOutputWindow.audioSuppressed)
        }
    }

    // ---- Ses objeleri (scene.json objects[].sound) — WE kuralı ----
    //   etkin ses = volume² · genel ses ; parça i = min(int(u·N), N−1)
    //   loop: N == 1 kesintisiz döngü, N > 1 parça bitince yeni rastgele parça
    //   random: parça bitince mintime..maxtime sn sessizlik (u·(max−min)+min), sonra yeni rastgele parça
    //   single: bir kez çalar. startsilent: kendiliğinden başlamaz (script play() ister).
    //   Bekleme sahne zamanıyla sayılır (duraklatılınca durur).
    Repeater {
        model: (sceneLayersContainer.visible && wallpaperOutputWindow.activeConfig._sceneGeneral
                && wallpaperOutputWindow.activeConfig._sceneGeneral.sounds) || []
        delegate: Item {
            id: snd
            required property var modelData
            readonly property var files: modelData.files || []
            readonly property int mode: modelData.mode || 0
            property real waitLeft: -1
            function pick() {
                var n = files.length
                return Math.min(Math.floor(Math.random() * n), n - 1)
            }
            function start() {
                if (files.length === 0) return
                sndPlayer.stop()
                sndPlayer.loops = (mode === 0 && files.length === 1) ? MediaPlayer.Infinite : 1
                sndPlayer.source = files[pick()]
                sndPlayer.play()
            }
            MediaPlayer {
                id: sndPlayer
                audioOutput: AudioOutput {
                    volume: Number(snd.modelData.volume) * Number(snd.modelData.volume) * WallpaperManager.wallpaperVolume
                    muted: WallpaperManager.wallpaperVolume <= 0.0 || wallpaperOutputWindow.audioSuppressed
                }
                onMediaStatusChanged: {
                    if (mediaStatus !== MediaPlayer.EndOfMedia) return
                    if (snd.mode === 0 && snd.files.length > 1) snd.start()
                    else if (snd.mode === 1) {
                        var mn = Number(snd.modelData.mintime) || 0, mx = Number(snd.modelData.maxtime) || 0
                        snd.waitLeft = Math.random() * (mx - mn) + mn
                    }
                }
            }
            Connections {
                target: FrameClock
                enabled: snd.waitLeft >= 0 && !wallpaperOutputWindow.wePaused
                function onTick(frameTime) {
                    snd.waitLeft -= frameTime
                    if (snd.waitLeft <= 0) { snd.waitLeft = -1; snd.start() }
                }
            }
            readonly property bool hold: wallpaperOutputWindow.wePaused
            onHoldChanged: {
                if (hold) { if (sndPlayer.playbackState === MediaPlayer.PlayingState) sndPlayer.pause() }
                else if (sndPlayer.playbackState === MediaPlayer.PausedState) sndPlayer.play()
            }
            Component.onCompleted: if (!modelData.startsilent) start()
        }
    }

    MouseArea {
        id: cursorCatcher
        anchors.fill: parent
        z: 800
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons
        
        enabled: !webWallpaper.visible

        onPositionChanged: (mouse) => {
            wallpaperOutputWindow.mouseXFrac = mouse.x / Math.max(1, width)
            wallpaperOutputWindow.mouseYFrac = mouse.y / Math.max(1, height)
            sceneLayersContainer.scriptCursor("cursorMove", mouse.x, mouse.y)
        }
        onPressed: (mouse) => {
            wallpaperOutputWindow.mousePressed = true
            if (mouse.button === Qt.LeftButton) sceneLayersContainer.scriptCursor("cursorDown", mouse.x, mouse.y)
        }
        onReleased: (mouse) => {
            wallpaperOutputWindow.mousePressed = false
            if (mouse.button === Qt.LeftButton) {
                sceneLayersContainer.scriptCursor("cursorUp", mouse.x, mouse.y)
                sceneLayersContainer.scriptCursor("cursorClick", mouse.x, mouse.y)
            }
            const xf = mouse.x / Math.max(1, width)
            const yf = mouse.y / Math.max(1, height)
            wallpaperOutputWindow.cursorClicked(xf, yf)
            clickRipple.x = mouse.x - clickRipple.width / 2
            clickRipple.y = mouse.y - clickRipple.height / 2
            clickRipple.scale = 1.0
            clickRipple.opacity = 0.85
            clickRippleAnim.restart()
        }
    }

    
    Rectangle {
        id: clickRipple
        width: 26
        height: 26
        radius: width / 2
        color: "transparent"
        border.color: "#ffffff"
        border.width: 2
        opacity: 0
        scale: 1.0
        transformOrigin: Item.Center
        z: 900
    }

    ParallelAnimation {
        id: clickRippleAnim
        NumberAnimation { target: clickRipple; property: "opacity"; to: 0.0; duration: 420; easing.type: Easing.OutQuad }
        NumberAnimation { target: clickRipple; property: "scale"; to: 4.2; duration: 420; easing.type: Easing.OutQuad }
    }

    } 

    
    
    
    
    
    
    
    
    
    
    Image {
        id: crossfadeOverlay
        anchors.fill: parent
        z: 1000
        fillMode: Image.PreserveAspectCrop
        opacity: 0.0
        asynchronous: true
        cache: false
    }

    SequentialAnimation {
        id: crossfadeTransition
        PauseAnimation { duration: 120 }
        NumberAnimation {
            target: crossfadeOverlay
            property: "opacity"
            to: 0.0
            duration: 500
            easing.type: Easing.InOutQuad
        }
        ScriptAction {
            script: {
                crossfadeOverlay.source = ""
                if (typeof gc === "function") gc()
            }
        }
    }

    Connections {
        target: WallpaperManager
        function onWallpaperReady(videoUrl, pkgPath, configData, targetScreenName) {
            // Bu sinyal her monitör için ayrı ayrı (ya da hepsi için birden) tetiklenir.
            // Sadece kendi monitörümüzü ilgilendiren güncellemeyi uygula; aksi halde
            // bir monitöre uygulanan duvar kağıdı yanlışlıkla diğerine sızabilir.
            if (targetScreenName !== "" && targetScreenName !== wallpaperOutputWindow.screenName) return

            wallpaperContentRoot.grabToImage(function(result) {
                crossfadeOverlay.source = result.url
                crossfadeOverlay.opacity = 1.0

                
                
                pauseGrace.restart()
                wallpaperOutputWindow.currentWallpaperFolder = "file://" + pkgPath
                wallpaperOutputWindow.currentWallpaperVideo = videoUrl
                wallpaperOutputWindow.activeConfig = configData
                if (videoUrl !== "" && !videoUrl.includes(".html")) {
                    player.play()
                }

                
                
                crossfadeTransition.restart()
            })
        }
    }
} 
