import QtQuick 2.15
import QtQuick.Window 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15
import QtMultimedia
import QtWebEngine
import "translations.js" as Tr

// Ana pencere — kütüphane arayüzü. Yerleşim orijinal Wallpaper Engine'e benzer:
// üstte küçük düğmeler (Ekranlar / Ayarlar), büyük sekmeler (Yüklü / Keşfet / Atölye),
// arama + filtre + sıralama, ızgara ve sağda seçili wallpaper'ın detay paneli.
// (WE'nin mobil, oynatma listesi ve editör kısımları bilerek yok.)
Window {
    id: root

    SettingsWindow { id: settingsWindow }

    width: 1280
    height: 760
    visible: true
    color: theme.bgBottom
    title: "Wallpaper Engine Studio CLIENT"
    minimumWidth: 980
    minimumHeight: 620

    // ---- Tema (WE'nin koyu lacivert görünümü) ----
    QtObject {
        id: theme
        readonly property color bgTop: "#22364c"
        readonly property color bgBottom: "#0c141d"
        readonly property color panel: "#cc111b26"
        readonly property color panelSolid: "#131e2a"
        readonly property color smallBtn: "#1b2d40"
        readonly property color smallBtnHover: "#284562"
        readonly property color tab: "#1a2a3a"
        readonly property color tabHover: "#223a52"
        readonly property color tabActive: "#5b89b3"
        readonly property color border: "#2c4157"
        readonly property color field: "#03070b"
        readonly property color accent: "#62a4e0"
        readonly property color accentHover: "#7db6ea"
        readonly property color good: "#7fcf6a"
        readonly property color warn: "#e8a54b"
        readonly property color bad: "#e05a5a"
        readonly property color text: "#e8eef4"
        readonly property color textDim: "#9db0c4"
        readonly property color textFaint: "#62778c"
    }

    property string lang: WallpaperManager.appLanguage
    function tr(k) { return Tr.t(k, lang) }

    property string activeCategory: "Hepsi"
    property string currentTab: "library"        // library | discover | workshop
    property string selectedMonitor: ""
    property string selectedId: ""               // kütüphanede seçili wallpaper
    property var selectedWorkshop: null          // atölyede seçili öğe
    property int sortMode: 0                     // 0 ad, 1 eklenme tarihi
    property bool sortAsc: true

    function assignedMonitorsFor(wallpaperId) {
        var result = []
        var screens = WallpaperManager.connectedScreens
        var map = WallpaperManager.monitorAssignments
        for (var i = 0; i < screens.length; i++) {
            if (map[screens[i]] === wallpaperId) result.push(screens[i])
        }
        return result
    }

    function sortedWallpapers(list, mode, asc) {
        var a = list.slice()
        a.sort(function (x, y) {
            var r
            if (mode === 1) r = (x.added || 0) - (y.added || 0)
            else r = String(x.title).toLowerCase().localeCompare(String(y.title).toLowerCase())
            return asc ? r : -r
        })
        return a
    }

    function findWallpaper(id) {
        var list = WallpaperManager.wallpapers
        for (var i = 0; i < list.length; i++) if (list[i].id === id) return list[i]
        return null
    }
    readonly property var selectedWallpaper: {
        WallpaperManager.wallpapers   // bağımlılık
        return selectedId === "" ? null : findWallpaper(selectedId)
    }

    function applyItem(wp) {
        if (!wp) return
        if (root.selectedMonitor === "")
            WallpaperManager.applyWallpaper(wp.pkgPath, wp.id, wp.mediaType)
        else
            WallpaperManager.applyWallpaperToScreen(wp.pkgPath, wp.id, wp.mediaType, root.selectedMonitor)
    }

    // Workshop açıklamalarındaki BBCode etiketlerini ([b], [url=...], [h1]) temizle
    function plainDescription(s) {
        return String(s || "").replace(/\[[^\]]*\]/g, "").replace(/\n{3,}/g, "\n\n").trim()
    }

    function typeLabel(t) {
        t = String(t || "").toLowerCase()
        if (t === "scene") return "Scene"
        if (t === "video") return "Video"
        if (t === "web") return "Web"
        return t.length ? t.charAt(0).toUpperCase() + t.slice(1) : "?"
    }

    Connections {
        target: WallpaperManager
        function onConnectedScreensChanged() {
            if (root.selectedMonitor !== "" && WallpaperManager.connectedScreens.indexOf(root.selectedMonitor) === -1)
                root.selectedMonitor = ""
        }
    }

    // NOT: Duvar kağıdı çıktı pencereleri burada değil; C++ tarafında (OutputWindowManager)
    // her monitör için WallpaperOutput.qml'den oluşturuluyor.

    // ---- Arka plan ----
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: theme.bgTop }
            GradientStop { position: 0.55; color: "#132131" }
            GradientStop { position: 1.0; color: theme.bgBottom }
        }
    }

    // ================================================================ yeniden kullanılan parçalar
    component SmallButton: Rectangle {
        id: sb
        property string label: ""
        property string glyph: ""
        property bool highlighted: false
        signal clicked()
        height: 26
        radius: 2
        color: sbMouse.pressed ? theme.smallBtnHover : (sbMouse.containsMouse || highlighted ? theme.smallBtnHover : theme.smallBtn)
        border.color: theme.border
        border.width: 1
        Row {
            anchors.centerIn: parent
            spacing: 6
            Text { text: sb.glyph; color: theme.text; font.pixelSize: 13; visible: sb.glyph !== ""; anchors.verticalCenter: parent.verticalCenter }
            Text { text: sb.label; color: theme.text; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter }
        }
        MouseArea { id: sbMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: sb.clicked() }
    }

    component BigTab: Rectangle {
        id: bt
        property string label: ""
        property string glyph: ""
        property bool active: false
        signal clicked()
        height: 38
        radius: 2
        color: active ? theme.tabActive : (btMouse.containsMouse ? theme.tabHover : theme.tab)
        border.color: active ? "#7aa6cc" : theme.border
        border.width: 1
        Row {
            anchors.centerIn: parent
            spacing: 8
            Text { text: bt.glyph; color: theme.text; font.pixelSize: 15; anchors.verticalCenter: parent.verticalCenter }
            Text { text: bt.label; color: theme.text; font.pixelSize: 16; anchors.verticalCenter: parent.verticalCenter }
        }
        MouseArea { id: btMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: bt.clicked() }
    }

    component FlatButton: Rectangle {
        id: fb
        property string label: ""
        property color base: theme.smallBtn
        property color hover: theme.smallBtnHover
        property color fg: theme.text
        property bool bold: false
        signal clicked()
        implicitWidth: fbText.implicitWidth + 24
        height: 32
        radius: 2
        opacity: enabled ? 1 : 0.5
        color: fbMouse.containsMouse ? hover : base
        border.color: theme.border
        border.width: 1
        Text { id: fbText; anchors.centerIn: parent; text: fb.label; color: fb.fg; font.pixelSize: 12; font.bold: fb.bold; elide: Text.ElideRight; width: Math.min(implicitWidth, fb.width - 12); horizontalAlignment: Text.AlignHCenter }
        MouseArea { id: fbMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: fb.clicked() }
    }

    component DarkField: TextField {
        color: theme.text
        placeholderTextColor: theme.textFaint
        font.pixelSize: 13
        leftPadding: 10
        background: Rectangle { color: theme.field; border.color: parent.activeFocus ? theme.accent : theme.border; border.width: 1; radius: 2 }
    }

    component DarkCombo: ComboBox {
        id: dc
        height: 32
        font.pixelSize: 12
        background: Rectangle { color: dc.hovered ? theme.smallBtnHover : "#1d3550"; border.color: theme.border; radius: 2 }
        contentItem: Text { leftPadding: 10; text: dc.displayText; color: theme.text; font: dc.font; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
        indicator: Text { x: dc.width - width - 10; anchors.verticalCenter: parent.verticalCenter; text: "▾"; color: theme.textDim; font.pixelSize: 12 }
        popup.background: Rectangle { color: theme.panelSolid; border.color: theme.border }
        delegate: ItemDelegate {
            width: dc.width
            height: 30
            highlighted: dc.highlightedIndex === index
            contentItem: Text { text: modelData; color: theme.text; font.pixelSize: 12; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
            background: Rectangle { color: highlighted ? theme.smallBtnHover : "transparent" }
        }
    }

    // Önizleme: GIF ise oynatılır (AnimatedImage statik görselleri de açar)
    component Preview: Item {
        id: pv
        property url source
        property bool play: true
        clip: true
        Rectangle { anchors.fill: parent; color: "#0a1119" }
        AnimatedImage {
            id: pvImg
            anchors.fill: parent
            source: pv.source
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            cache: true
            // Kartlar küçük: önizlemeyi en fazla 512 px'e ölçekleyerek çöz. Eskiden tam çözünürlükte
            // (ör. 1920×1080 JPG = 8 MB RAM) açılıyordu; kütüphanedeki yüzlerce kart yüzlerce MB tutuyordu.
            sourceSize: Qt.size(512, 512)
            playing: pv.play && pv.visible && frameCount > 1
            smooth: true
        }
        Text {
            anchors.centerIn: parent
            visible: pvImg.status !== Image.Ready
            text: pvImg.status === Image.Loading ? "…" : "▣"
            color: theme.textFaint
            font.pixelSize: 22
        }
    }

    // ================================================================ ana içerik
    Item {
        id: content
        anchors.fill: parent
        anchors.margins: 12
        visible: WallpaperManager.isLoggedIn || WallpaperManager.offlineMode

        readonly property int sideWidth: Math.max(280, Math.min(360, width * 0.26))

        // ---------------- sol sütun ----------------
        ColumnLayout {
            id: leftCol
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: parent.width - content.sideWidth - 12
            spacing: 8

            // Küçük düğmeler + hesap
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                SmallButton {
                    Layout.fillWidth: true
                    glyph: "🖵"
                    label: root.tr("btn_displays") + ": " + (root.selectedMonitor === "" ? root.tr("all_monitors") : root.selectedMonitor)
                    highlighted: displaysPopup.opened
                    onClicked: displaysPopup.opened ? displaysPopup.close() : displaysPopup.open()

                    Popup {
                        id: displaysPopup
                        y: parent.height + 2
                        width: parent.width
                        padding: 4
                        background: Rectangle { color: theme.panelSolid; border.color: theme.border }
                        contentItem: Column {
                            spacing: 2
                            Repeater {
                                model: [""].concat(WallpaperManager.connectedScreens)
                                delegate: Rectangle {
                                    width: displaysPopup.width - 8
                                    height: 30
                                    color: dMouse.containsMouse || root.selectedMonitor === modelData ? theme.smallBtnHover : "transparent"
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        x: 10
                                        text: (root.selectedMonitor === modelData ? "● " : "○ ") + (modelData === "" ? root.tr("all_monitors") : modelData)
                                        color: theme.text
                                        font.pixelSize: 12
                                    }
                                    MouseArea { id: dMouse; anchors.fill: parent; hoverEnabled: true; onClicked: { root.selectedMonitor = modelData; displaysPopup.close() } }
                                }
                            }
                        }
                    }
                }
                SmallButton {
                    Layout.fillWidth: true
                    glyph: "⚙"
                    label: root.tr("btn_settings")
                    onClicked: { settingsWindow.show(); settingsWindow.raise(); settingsWindow.requestActivate() }
                }
            }

            // Büyük sekmeler
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                BigTab {
                    Layout.fillWidth: true
                    glyph: "💾"
                    label: root.tr("tab_installed")
                    active: root.currentTab === "library"
                    onClicked: root.currentTab = "library"
                }
                BigTab {
                    Layout.fillWidth: true
                    glyph: "🧭"
                    label: root.tr("tab_discover")
                    active: root.currentTab === "discover"
                    onClicked: {
                        root.currentTab = "discover"
                        if (!WallpaperManager.offlineMode) WallpaperManager.searchSteamWorkshop("")
                    }
                }
                BigTab {
                    Layout.fillWidth: true
                    glyph: "☁"
                    label: root.tr("tab_workshop")
                    active: root.currentTab === "workshop"
                    onClicked: {
                        root.currentTab = "workshop"
                        if (!WallpaperManager.offlineMode && WallpaperManager.searchResults.length === 0) WallpaperManager.searchSteamWorkshop("")
                    }
                }
            }

            // ---------- Yüklü: arama / filtre / sıralama ----------
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                visible: root.currentTab === "library"
                DarkField {
                    id: librarySearchInput
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    placeholderText: root.tr("search_library_placeholder")
                    onTextChanged: WallpaperManager.searchLibrary(text)
                }
                DarkCombo {
                    id: tagCombo
                    Layout.preferredWidth: 170
                    model: WallpaperManager.categories
                    displayText: currentText === "Hepsi" ? root.tr("filter_all") : currentText
                    onActivated: { root.activeCategory = currentText; WallpaperManager.filterByCategory(currentText) }
                }
                FlatButton {
                    Layout.preferredWidth: 32
                    label: root.sortAsc ? "▲" : "▼"
                    onClicked: root.sortAsc = !root.sortAsc
                }
                DarkCombo {
                    Layout.preferredWidth: 160
                    model: [root.tr("sort_name"), root.tr("sort_added")]
                    currentIndex: root.sortMode
                    onActivated: root.sortMode = currentIndex
                }
            }

            // ---------- Atölye: arama ----------
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                visible: root.currentTab === "workshop"
                enabled: !WallpaperManager.offlineMode
                DarkField {
                    id: searchInput
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    placeholderText: root.tr("search_workshop_placeholder")
                    onAccepted: WallpaperManager.searchSteamWorkshop(text)
                }
                FlatButton {
                    Layout.preferredWidth: 110
                    label: root.tr("search_workshop_button")
                    base: theme.tabActive
                    hover: theme.accentHover
                    bold: true
                    onClicked: WallpaperManager.searchSteamWorkshop(searchInput.text)
                }
            }
            Text {
                Layout.fillWidth: true
                visible: root.currentTab !== "library"
                text: WallpaperManager.downloadStatus.length > 0 && WallpaperManager.downloadStatus !== "Bekleniyor..."
                      ? WallpaperManager.downloadStatus : root.tr("workshop_hint")
                color: String(text).indexOf("Hata") >= 0 ? theme.bad : theme.textDim
                font.pixelSize: 11
                wrapMode: Text.WordWrap
            }

            // ---------- Izgaralar ----------
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                GridView {
                    id: wallpaperGrid
                    anchors.fill: parent
                    visible: root.currentTab === "library"
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    readonly property int cols: Math.max(2, Math.floor(width / 168))
                    cellWidth: Math.floor(width / cols)
                    cellHeight: cellWidth
                    model: root.sortedWallpapers(WallpaperManager.wallpapers, root.sortMode, root.sortAsc)

                    delegate: Item {
                        width: wallpaperGrid.cellWidth
                        height: wallpaperGrid.cellHeight
                        readonly property var active: root.assignedMonitorsFor(modelData.id)
                        readonly property bool isSelected: root.selectedId === modelData.id

                        Rectangle {
                            id: tile
                            anchors.fill: parent
                            anchors.margins: 4
                            color: "#0a1119"
                            border.width: isSelected ? 2 : 1
                            border.color: isSelected ? theme.accent : (cardMouse.containsMouse ? "#4b6886" : "#1c2c3c")

                            Preview {
                                anchors.fill: parent
                                anchors.margins: tile.border.width
                                source: modelData.preview
                            }
                            Rectangle {
                                anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                                anchors.margins: tile.border.width
                                height: 40
                                gradient: Gradient {
                                    GradientStop { position: 0.0; color: "#00000000" }
                                    GradientStop { position: 1.0; color: "#e6000000" }
                                }
                            }
                            Text {
                                anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                                anchors.margins: 8
                                text: modelData.title
                                color: "white"
                                font.pixelSize: 12
                                horizontalAlignment: Text.AlignHCenter
                                elide: Text.ElideRight
                            }
                            // Etkin olduğu ekran rozeti (WE'deki köşe rozetine benzer)
                            Rectangle {
                                visible: active.length > 0
                                anchors.left: parent.left; anchors.top: parent.top
                                anchors.margins: 6
                                width: badgeText.implicitWidth + 10
                                height: 18
                                radius: 2
                                color: "#cc0d1a12"
                                border.color: theme.good
                                Text { id: badgeText; anchors.centerIn: parent; text: "✓ " + active.join(", "); color: theme.good; font.pixelSize: 10; font.bold: true }
                            }
                            MouseArea {
                                id: cardMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                onClicked: (mouse) => {
                                    root.selectedId = modelData.id
                                    if (mouse.button === Qt.RightButton) { cardMenu.popup(); return }
                                    root.applyItem(modelData)
                                }
                            }
                            Menu {
                                id: cardMenu
                                MenuItem { text: root.tr("details_apply"); onTriggered: root.applyItem(modelData) }
                                MenuItem { text: root.tr("ctx_open_location"); onTriggered: WallpaperManager.openWallpaperLocation(modelData.id) }
                                MenuItem {
                                    text: root.tr("ctx_delete")
                                    onTriggered: { deleteDialog.targetId = modelData.id; deleteDialog.targetTitle = modelData.title; deleteDialog.open() }
                                }
                            }
                        }
                    }
                }

                GridView {
                    id: searchResultGrid
                    anchors.fill: parent
                    visible: root.currentTab !== "library"
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    readonly property int cols: Math.max(2, Math.floor(width / 168))
                    cellWidth: Math.floor(width / cols)
                    cellHeight: cellWidth
                    model: WallpaperManager.searchResults
                    onModelChanged: positionViewAtBeginning()   // yeni sayfa en baştan

                    delegate: Item {
                        width: searchResultGrid.cellWidth
                        height: searchResultGrid.cellHeight
                        readonly property bool isSelected: root.selectedWorkshop !== null && root.selectedWorkshop.id === modelData.id
                        Rectangle {
                            id: wtile
                            anchors.fill: parent
                            anchors.margins: 4
                            color: "#0a1119"
                            border.width: isSelected ? 2 : 1
                            border.color: isSelected ? theme.accent : (wMouse.containsMouse ? "#4b6886" : "#1c2c3c")
                            Preview { anchors.fill: parent; anchors.margins: wtile.border.width; source: modelData.preview }
                            Rectangle {
                                anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                                anchors.margins: wtile.border.width
                                height: 40
                                gradient: Gradient {
                                    GradientStop { position: 0.0; color: "#00000000" }
                                    GradientStop { position: 1.0; color: "#e6000000" }
                                }
                            }
                            Text {
                                anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                                anchors.margins: 8
                                text: modelData.title
                                color: "white"
                                font.pixelSize: 12
                                horizontalAlignment: Text.AlignHCenter
                                elide: Text.ElideRight
                            }
                            MouseArea {
                                id: wMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.selectedWorkshop = modelData
                                onDoubleClicked: WallpaperManager.downloadFromWorkshop(modelData.id)
                            }
                        }
                    }
                }

                // Atölye çevrimdışı uyarısı
                Rectangle {
                    anchors.fill: parent
                    visible: root.currentTab !== "library" && WallpaperManager.offlineMode
                    color: "#e60c141d"
                    Column {
                        anchors.centerIn: parent
                        spacing: 10
                        width: Math.min(parent.width - 60, 420)
                        Text { text: root.tr("offline_title"); color: theme.warn; font.bold: true; font.pixelSize: 16; horizontalAlignment: Text.AlignHCenter; width: parent.width }
                        Text { text: root.tr("offline_desc"); color: theme.textDim; font.pixelSize: 12; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter; width: parent.width }
                        FlatButton {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 160
                            label: root.tr("login_button")
                            base: theme.tabActive; hover: theme.accentHover; bold: true
                            onClicked: WallpaperManager.logout()
                        }
                    }
                }
            }

            // ---------- Atölye / Keşfet sayfalama ----------
            Item {
                id: pager
                Layout.fillWidth: true
                Layout.preferredHeight: 34
                visible: root.currentTab !== "library" && !WallpaperManager.offlineMode
                readonly property int page: WallpaperManager.searchPage
                readonly property int total: Math.max(1, WallpaperManager.searchTotalPages)
                // Gösterilecek sayfa numaraları: 1 … (c-2 .. c+2) … son; -1 = "…"
                readonly property var pages: {
                    var out = [], c = page, t = total
                    var lo = Math.max(1, c - 2), hi = Math.min(t, c + 2)
                    if (lo > 1) { out.push(1); if (lo > 2) out.push(-1) }
                    for (var i = lo; i <= hi; i++) out.push(i)
                    if (hi < t) { if (hi < t - 1) out.push(-1); out.push(t) }
                    return out
                }
                function go(p) {
                    if (p < 1 || p > total || p === page || WallpaperManager.searchLoading) return
                    WallpaperManager.searchSteamWorkshop(WallpaperManager.searchQuery, p)
                }

                Row {
                    anchors.centerIn: parent
                    spacing: 4
                    FlatButton {
                        width: 90
                        label: "‹ " + root.tr("page_prev")
                        enabled: pager.page > 1 && !WallpaperManager.searchLoading
                        onClicked: pager.go(pager.page - 1)
                    }
                    Repeater {
                        model: pager.pages
                        FlatButton {
                            width: modelData === -1 ? 24 : Math.max(32, implicitWidth)
                            label: modelData === -1 ? "…" : String(modelData)
                            enabled: modelData !== -1
                            base: modelData === pager.page ? theme.tabActive : theme.smallBtn
                            bold: modelData === pager.page
                            onClicked: pager.go(modelData)
                        }
                    }
                    FlatButton {
                        width: 90
                        label: root.tr("page_next") + " ›"
                        enabled: pager.page < pager.total && !WallpaperManager.searchLoading
                        onClicked: pager.go(pager.page + 1)
                    }
                }
                Text {
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    visible: WallpaperManager.searchLoading
                    text: root.tr("loading")
                    color: theme.textDim
                    font.pixelSize: 11
                }
            }

            // ---------- Alt çubuk: ses + etkileşimli mod ----------
            Rectangle {
                id: bottomBar
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                color: theme.panel
                border.color: theme.border
                property real lastVolumeBeforeMute: 0.7

                readonly property bool interactiveOn: {
                    // interactiveScreens property'si doğrudan okunur (fonksiyon çağrısı binding'i izlemez)
                    var map = WallpaperManager.interactiveScreens
                    if (root.selectedMonitor !== "") return map[root.selectedMonitor] === true
                    var screens = WallpaperManager.connectedScreens
                    if (screens.length === 0) return false
                    for (var i = 0; i < screens.length; i++) if (map[screens[i]] !== true) return false
                    return true
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 12
                    spacing: 10

                    Text {
                        text: WallpaperManager.wallpaperVolume <= 0.0 ? "🔇" : (WallpaperManager.wallpaperVolume < 0.4 ? "🔉" : "🔊")
                        font.pixelSize: 15
                        color: theme.text
                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -4
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                if (WallpaperManager.wallpaperVolume > 0.0) {
                                    bottomBar.lastVolumeBeforeMute = WallpaperManager.wallpaperVolume
                                    WallpaperManager.wallpaperVolume = 0.0
                                } else {
                                    WallpaperManager.wallpaperVolume = bottomBar.lastVolumeBeforeMute > 0.0 ? bottomBar.lastVolumeBeforeMute : 0.7
                                }
                            }
                        }
                    }
                    Slider {
                        id: volumeSlider
                        Layout.preferredWidth: 180
                        from: 0.0; to: 1.0; stepSize: 0.01; live: true
                        value: WallpaperManager.wallpaperVolume
                        onMoved: WallpaperManager.wallpaperVolume = value
                        background: Rectangle {
                            x: volumeSlider.leftPadding
                            y: volumeSlider.topPadding + volumeSlider.availableHeight / 2 - height / 2
                            width: volumeSlider.availableWidth
                            height: 4
                            color: "#2a3c50"
                            Rectangle { width: volumeSlider.visualPosition * parent.width; height: parent.height; color: theme.accent }
                        }
                        handle: Rectangle {
                            x: volumeSlider.leftPadding + volumeSlider.visualPosition * (volumeSlider.availableWidth - width)
                            y: volumeSlider.topPadding + volumeSlider.availableHeight / 2 - height / 2
                            width: 14; height: 14; radius: 7
                            color: volumeSlider.pressed ? theme.accentHover : theme.text
                        }
                    }
                    Text { text: Math.round(WallpaperManager.wallpaperVolume * 100) + "%"; color: theme.textDim; font.pixelSize: 11; Layout.preferredWidth: 34 }

                    Rectangle { width: 1; Layout.preferredHeight: 22; color: theme.border }

                    Rectangle {
                        width: 34; height: 18; radius: 9
                        color: bottomBar.interactiveOn ? theme.good : "#2a3c50"
                        Behavior on color { ColorAnimation { duration: 120 } }
                        Rectangle {
                            width: 14; height: 14; radius: 7
                            anchors.verticalCenter: parent.verticalCenter
                            x: bottomBar.interactiveOn ? parent.width - width - 2 : 2
                            color: theme.bgBottom
                            Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
                        }
                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -4
                            cursorShape: Qt.PointingHandCursor
                            onClicked: WallpaperManager.setInteractiveMode(root.selectedMonitor, !bottomBar.interactiveOn)
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        text: root.tr("interactive_toggle") + (bottomBar.interactiveOn ? "  • " + root.tr("interactive_hint") : "")
                        color: bottomBar.interactiveOn ? theme.warn : theme.textDim
                        font.pixelSize: 11
                        elide: Text.ElideRight
                    }
                    Text {
                        text: root.currentTab === "library"
                              ? WallpaperManager.wallpapers.length + " " + root.tr("items_count")
                              : WallpaperManager.searchResults.length + " " + root.tr("items_count")
                        color: theme.textFaint
                        font.pixelSize: 11
                    }
                }
            }
        }

        // ---------------- sağ panel: hesap + detaylar ----------------
        Rectangle {
            id: sidePanel
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: content.sideWidth
            color: theme.panel
            border.color: theme.border

            // Hesap satırı
            Rectangle {
                id: accountRow
                anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                anchors.margins: 1
                height: 34
                color: "#101a25"
                Text {
                    anchors.left: parent.left; anchors.leftMargin: 10
                    anchors.right: logoutText.left; anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: WallpaperManager.isLoggedIn
                          ? ((WallpaperManager.usingSteamClient ? "Steam: " : root.tr("account_prefix"))
                             + (WallpaperManager.usingSteamClient ? WallpaperManager.steamClientAccount : WallpaperManager.savedAccountName))
                          : root.tr("offline_mode")
                    color: WallpaperManager.isLoggedIn ? theme.textDim : theme.warn
                    font.pixelSize: 11
                    elide: Text.ElideRight
                }
                Text {
                    id: logoutText
                    anchors.right: parent.right; anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.tr("logout")
                    color: logoutMouse.containsMouse ? theme.warn : theme.accent
                    font.pixelSize: 11
                    MouseArea { id: logoutMouse; anchors.fill: parent; anchors.margins: -6; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: WallpaperManager.logout() }
                }
            }

            // Seçim yokken
            Text {
                anchors.centerIn: parent
                width: parent.width - 40
                visible: root.currentTab === "library" ? root.selectedWallpaper === null : root.selectedWorkshop === null
                text: root.tr("select_hint")
                color: theme.textDim
                font.pixelSize: 17
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
            }

            // ---- Kütüphane detayı ----
            Flickable {
                id: libDetails
                anchors.top: accountRow.bottom
                anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                anchors.margins: 12
                visible: root.currentTab === "library" && root.selectedWallpaper !== null
                clip: true
                contentHeight: libCol.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                readonly property var wp: root.selectedWallpaper

                Column {
                    id: libCol
                    width: libDetails.width
                    spacing: 10

                    Preview {
                        width: parent.width
                        height: width
                        source: libDetails.wp ? libDetails.wp.preview : ""
                    }
                    Text {
                        width: parent.width
                        text: libDetails.wp ? libDetails.wp.title : ""
                        color: theme.text
                        font.pixelSize: 16
                        font.bold: true
                        wrapMode: Text.WordWrap
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        Repeater {
                            model: libDetails.wp ? [root.typeLabel(libDetails.wp.type)].concat(libDetails.wp.rating ? [libDetails.wp.rating] : []) : []
                            Rectangle {
                                height: 20; width: chipT.implicitWidth + 12; radius: 2
                                color: "#1d3550"; border.color: theme.border
                                Text { id: chipT; anchors.centerIn: parent; text: modelData; color: theme.text; font.pixelSize: 11 }
                            }
                        }
                        Text { text: libDetails.wp ? "#" + libDetails.wp.id : ""; color: theme.textFaint; font.pixelSize: 11; height: 20; verticalAlignment: Text.AlignVCenter }
                    }

                    FlatButton {
                        width: parent.width
                        height: 36
                        label: root.tr("details_apply") + (root.selectedMonitor === "" ? "" : " → " + root.selectedMonitor)
                        base: theme.tabActive; hover: theme.accentHover; bold: true
                        onClicked: root.applyItem(libDetails.wp)
                    }
                    Text {
                        width: parent.width
                        visible: libDetails.wp !== null && root.assignedMonitorsFor(libDetails.wp.id).length > 0
                        text: libDetails.wp ? root.tr("details_active_on") + " " + root.assignedMonitorsFor(libDetails.wp.id).join(", ") : ""
                        color: theme.good
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                    }

                    Text {
                        visible: libDetails.wp !== null && libDetails.wp.tags && libDetails.wp.tags.length > 0
                        text: root.tr("details_tags")
                        color: theme.textDim
                        font.pixelSize: 11
                    }
                    Flow {
                        width: parent.width
                        spacing: 4
                        Repeater {
                            model: libDetails.wp && libDetails.wp.tags ? libDetails.wp.tags : []
                            Rectangle {
                                height: 20; width: tagT.implicitWidth + 12; radius: 10
                                color: tagMouse.containsMouse ? theme.smallBtnHover : "#162637"; border.color: theme.border
                                Text { id: tagT; anchors.centerIn: parent; text: modelData; color: theme.textDim; font.pixelSize: 10 }
                                MouseArea {
                                    id: tagMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        var idx = WallpaperManager.categories.indexOf(modelData)
                                        if (idx >= 0) tagCombo.currentIndex = idx
                                        root.activeCategory = modelData
                                        WallpaperManager.filterByCategory(modelData)
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        width: parent.width
                        visible: text.length > 0
                        text: libDetails.wp ? root.plainDescription(libDetails.wp.description) : ""
                        color: theme.textDim
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        maximumLineCount: 12
                        elide: Text.ElideRight
                    }

                    Row {
                        width: parent.width
                        spacing: 6
                        FlatButton {
                            width: (parent.width - 6) / 2
                            label: root.tr("ctx_open_location")
                            onClicked: WallpaperManager.openWallpaperLocation(libDetails.wp.id)
                        }
                        FlatButton {
                            width: (parent.width - 6) / 2
                            label: root.tr("ctx_delete")
                            fg: "#f0a0a0"
                            onClicked: {
                                deleteDialog.targetId = libDetails.wp.id
                                deleteDialog.targetTitle = libDetails.wp.title
                                deleteDialog.open()
                            }
                        }
                    }
                }
            }

            // ---- Atölye detayı ----
            Column {
                anchors.top: accountRow.bottom
                anchors.left: parent.left; anchors.right: parent.right
                anchors.margins: 12
                spacing: 10
                visible: root.currentTab !== "library" && root.selectedWorkshop !== null
                readonly property var item: root.selectedWorkshop

                Preview {
                    width: parent.width
                    height: width
                    source: parent.item ? parent.item.preview : ""
                }
                Text {
                    width: parent.width
                    text: parent.item ? parent.item.title : ""
                    color: theme.text
                    font.pixelSize: 16
                    font.bold: true
                    wrapMode: Text.WordWrap
                }
                Text { text: parent.item ? "#" + parent.item.id : ""; color: theme.textFaint; font.pixelSize: 11 }
                FlatButton {
                    width: parent.width
                    height: 36
                    label: root.tr("download_button")
                    base: theme.tabActive; hover: theme.accentHover; bold: true
                    enabled: !WallpaperManager.offlineMode
                    onClicked: WallpaperManager.downloadFromWorkshop(parent.item.id)
                }
                FlatButton {
                    width: parent.width
                    label: root.tr("details_open_page")
                    onClicked: Qt.openUrlExternally("https://steamcommunity.com/sharedfiles/filedetails/?id=" + parent.item.id)
                }
                Text {
                    width: parent.width
                    text: root.tr("workshop_hint")
                    color: theme.textFaint
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
            }
        }
    }

    // ================================================================ oturum kontrolü
    Rectangle {
        id: sessionCheckOverlay
        anchors.fill: parent
        color: theme.bgBottom
        z: 101
        visible: WallpaperManager.loginCheckInProgress
        Column {
            anchors.centerIn: parent
            spacing: 14
            width: 300
            BusyIndicator { anchors.horizontalCenter: parent.horizontalCenter; running: sessionCheckOverlay.visible; width: 48; height: 48 }
            Text { text: WallpaperManager.loginStatus; color: theme.textDim; font.pixelSize: 12; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; width: parent.width }
        }
    }

    // ================================================================ giriş
    Item {
        id: fullLoginOverlay
        anchors.fill: parent
        z: 100
        visible: !WallpaperManager.isLoggedIn && !WallpaperManager.offlineMode && !WallpaperManager.loginCheckInProgress
        property bool guardStepNeeded: String(WallpaperManager.loginStatus).includes("Steam Guard")
        property bool hasClient: WallpaperManager.steamClientAccount !== ""
        property bool showManual: !hasClient

        MouseArea { anchors.fill: parent }   // arkadaki arayüze tıklanmasın

        Rectangle {
            width: 440
            height: loginCol.implicitHeight + 50
            color: theme.panelSolid
            radius: 2
            anchors.centerIn: parent
            border.color: theme.border

            Column {
                id: loginCol
                anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                anchors.margins: 25
                spacing: 14

                Text {
                    text: "Wallpaper Engine Studio"
                    color: theme.text
                    font.pixelSize: 20
                    horizontalAlignment: Text.AlignHCenter
                    width: parent.width
                }
                Text {
                    text: root.tr("login_steam_client_desc")
                    visible: fullLoginOverlay.hasClient
                    color: theme.textDim
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    horizontalAlignment: Text.AlignHCenter
                    width: parent.width
                }
                FlatButton {
                    visible: fullLoginOverlay.hasClient
                    width: parent.width
                    height: 42
                    label: root.tr("login_steam_client") + " (" + WallpaperManager.steamClientAccount + ")"
                    base: theme.tabActive; hover: theme.accentHover; bold: true
                    onClicked: WallpaperManager.loginWithSteamClient()
                }
                Text {
                    visible: fullLoginOverlay.hasClient
                    text: (fullLoginOverlay.showManual ? "▾ " : "▸ ") + root.tr("login_manual")
                    color: manualMouse.containsMouse ? theme.accentHover : theme.accent
                    font.pixelSize: 11
                    MouseArea { id: manualMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: fullLoginOverlay.showManual = !fullLoginOverlay.showManual }
                }

                Column {
                    width: parent.width
                    spacing: 10
                    visible: fullLoginOverlay.showManual

                    Text {
                        text: WallpaperManager.hasSavedAccount
                              ? ("Oturumun sona ermiş görünüyor. " + WallpaperManager.savedAccountName + " için şifreni tekrar gir.")
                              : "Atölye öğelerini indirmek için Steam bağlantısı gereklidir."
                        color: theme.textFaint
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        horizontalAlignment: Text.AlignHCenter
                        width: parent.width
                    }
                    DarkField { id: globalUser; width: parent.width; height: 36; placeholderText: "Steam Kullanıcı Adı"; text: WallpaperManager.savedAccountName }
                    DarkField { id: globalPass; width: parent.width; height: 36; placeholderText: "Şifre"; echoMode: TextInput.Password }
                    DarkField { id: guardCodeField; width: parent.width; height: 36; visible: fullLoginOverlay.guardStepNeeded; placeholderText: "Steam Guard Kodu" }
                    FlatButton {
                        width: parent.width
                        height: 38
                        enabled: !WallpaperManager.loginCheckInProgress
                        label: fullLoginOverlay.guardStepNeeded ? "Kodu Gönder" : root.tr("login_button")
                        base: fullLoginOverlay.hasClient ? theme.smallBtn : theme.tabActive
                        hover: theme.accentHover
                        bold: true
                        onClicked: WallpaperManager.loginToSteam(globalUser.text, globalPass.text, guardCodeField.text)
                    }
                }

                FlatButton {
                    width: parent.width
                    label: "Çevrimdışı Devam Et"
                    onClicked: WallpaperManager.continueOffline()
                }

                Text {
                    text: WallpaperManager.loginStatus
                    color: String(text).includes("başarısız") || String(text).includes("Hata") ? theme.bad
                           : (String(text).includes("Guard") ? theme.warn : theme.textDim)
                    font.pixelSize: 11
                    horizontalAlignment: Text.AlignHCenter
                    width: parent.width
                    wrapMode: Text.WordWrap
                }
            }
        }
    }

    // Silme onayı
    Dialog {
        id: deleteDialog
        property string targetId: ""
        property string targetTitle: ""
        title: root.tr("delete_confirm_title")
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Yes | Dialog.No
        Label {
            width: 360
            wrapMode: Text.WordWrap
            text: "<b>" + deleteDialog.targetTitle + "</b> (#" + deleteDialog.targetId + ")<br><br>"
                  + root.tr("delete_confirm_text")
        }
        onAccepted: {
            WallpaperManager.deleteWallpaper(targetId)
            if (root.selectedId === targetId) root.selectedId = ""
        }
    }
}
