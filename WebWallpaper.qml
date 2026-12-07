import QtQuick
import QtWebEngine

// Web (HTML) wallpaper. Ayrı dosyada: QtWebEngine (Chromium) yalnızca bir web wallpaper açıldığında
// yüklenir; sahne/video wallpaper'larda süreç WebEngine kütüphanelerini hiç belleğe almaz.
Item {
    id: root
    property url pageUrl
    property bool paused: false
    property bool muted: false

    // Duraklatma: son kare resim olarak gösterilir, sayfa gizlenip dondurulur (JS, video, ses durur)
    onPausedChanged: {
        if (paused) {
            webView.grabToImage(function(result) {
                if (!root.paused) return
                frozenFrame.source = result.url
                webView.visible = false
                webView.lifecycleState = WebEngineView.LifecycleState.Frozen
            })
        } else {
            webView.lifecycleState = WebEngineView.LifecycleState.Active
            webView.visible = true
            frozenFrame.source = ""
        }
    }
    Image { id: frozenFrame; anchors.fill: parent; cache: false }
    WebEngineView {
        id: webView
        anchors.fill: parent
        audioMuted: root.muted
        url: root.pageUrl
        backgroundColor: "transparent"

        settings.javascriptEnabled: true
        settings.localContentCanAccessRemoteUrls: true
        // Qt 6.12'de varsayılanı kapalı: sayfanın kendi klasöründeki css/js/görselleri yüklenmiyordu
        // (yalnız index.html açılıyor, stilsiz/siyah sayfa).
        settings.localContentCanAccessFileUrls: true
        settings.allowRunningInsecureContent: true
        // Sayfa hatalarını günlüğe yaz (web wallpaper'larda neyin kırıldığını görmek için)
        onJavaScriptConsoleMessage: function(level, message, line, source) {
            if (level >= 1) console.warn("[WEB-JS]", message, "(" + source + ":" + line + ")")
        }
        onLoadingChanged: function(r) {
            if (r.status === WebEngineView.LoadFailedStatus) console.warn("[WEB-LOAD] başarısız:", r.errorString, r.url)
        }
    }
}
