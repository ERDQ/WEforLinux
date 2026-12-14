import QtQuick 2.15
import QtQuick.Window 2.15
import QtQuick.Controls 2.15
import "translations.js" as Tr

// Küçük, bağımsız ayar penceresi: dil ve sistem fontu seçimi.
// main.qml içinden "SettingsWindow { id: settingsWindow }" olarak kullanılır
// ve settingsWindow.show() ile açılır.
Window {
    id: settingsRoot
    width: 440
    height: 560
    minimumWidth: 440
    minimumHeight: 560
    maximumWidth: 440
    maximumHeight: 560
    flags: Qt.Dialog
    color: "#131e2a"
    title: Tr.t("settings_title", WallpaperManager.appLanguage)

    property string currentTab: "general"      // general | performance
    function tr(k) { return Tr.t(k, WallpaperManager.appLanguage) }

    // Etiket + "sürdür / sustur / duraklat" seçimi
    component ActionRow: Column {
        id: actionRow
        property string label: ""
        property int value: 0
        signal picked(int action)
        width: parent.width
        spacing: 6
        Text { text: actionRow.label; color: "#9db0c4"; font.pixelSize: 12; width: parent.width; wrapMode: Text.WordWrap }
        ComboBox {
            width: parent.width
            height: 34
            model: [settingsRoot.tr("perf_keep"), settingsRoot.tr("perf_mute"), settingsRoot.tr("perf_pause")]
            currentIndex: actionRow.value
            onActivated: (index) => actionRow.picked(index)
        }
    }

    Column {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 18

        Text {
            text: Tr.t("settings_title", WallpaperManager.appLanguage)
            color: "#5b89b3"
            font.pixelSize: 18
            font.bold: true
        }

        // --- Sekmeler ---
        Row {
            width: parent.width
            spacing: 4
            Repeater {
                model: ["general", "performance"]
                delegate: Rectangle {
                    width: (parent.width - 4) / 2
                    height: 32
                    radius: 4
                    color: settingsRoot.currentTab === modelData ? "#5b89b3" : (tabMouse.containsMouse ? "#223a52" : "#1a2a3a")
                    Text { anchors.centerIn: parent; text: settingsRoot.tr("settings_tab_" + modelData); color: "white"; font.pixelSize: 13 }
                    MouseArea { id: tabMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: settingsRoot.currentTab = modelData }
                }
            }
        }

        // --- Dil seçimi ---
        Column {
            visible: settingsRoot.currentTab === "general"
            width: parent.width
            spacing: 6

            Text {
                text: Tr.t("settings_language", WallpaperManager.appLanguage)
                color: "#9db0c4"
                font.pixelSize: 12
            }

            ComboBox {
                id: languageCombo
                width: parent.width
                height: 38
                model: ["Türkçe", "English"]
                currentIndex: WallpaperManager.appLanguage === "en" ? 1 : 0
                onActivated: {
                    WallpaperManager.appLanguage = (currentIndex === 1) ? "en" : "tr"
                }
            }
        }

        // --- Font seçimi ---
        Column {
            visible: settingsRoot.currentTab === "general"
            width: parent.width
            spacing: 6

            Text {
                text: Tr.t("settings_font", WallpaperManager.appLanguage)
                color: "#9db0c4"
                font.pixelSize: 12
            }

            ComboBox {
                id: fontCombo
                width: parent.width
                height: 38
                model: WallpaperManager.availableFonts
                editable: true

                Component.onCompleted: {
                    const idx = model.indexOf(WallpaperManager.appFont)
                    if (idx >= 0) currentIndex = idx
                }
                onActivated: {
                    WallpaperManager.setAppFont(textAt(currentIndex))
                }
                onAccepted: {
                    // Kullanıcı elle bir font adı yazıp Enter'a bastıysa
                    WallpaperManager.setAppFont(editText)
                }
            }

            Text {
                text: Tr.t("settings_font_hint", WallpaperManager.appLanguage)
                color: "#62778c"
                font.pixelSize: 10
                wrapMode: Text.WordWrap
                width: parent.width
            }
        }

        // --- Performans ---
        Column {
            visible: settingsRoot.currentTab === "performance"
            width: parent.width
            spacing: 12

            ActionRow {
                label: settingsRoot.tr("perf_fullscreen")
                value: Performance.fullscreenAction
                onPicked: (a) => Performance.fullscreenAction = a
            }
            ActionRow {
                label: settingsRoot.tr("perf_maximized")
                value: Performance.maximizedAction
                onPicked: (a) => Performance.maximizedAction = a
            }
            ActionRow {
                label: settingsRoot.tr("perf_focused")
                value: Performance.focusedAction
                onPicked: (a) => Performance.focusedAction = a
            }
            CheckBox {
                id: displayOffCheck
                checked: Performance.pauseOnDisplayOff
                onToggled: Performance.pauseOnDisplayOff = checked
                text: settingsRoot.tr("perf_display_off")
                contentItem: Text {
                    leftPadding: displayOffCheck.indicator.width + 8
                    text: displayOffCheck.text
                    color: "#9db0c4"
                    font.pixelSize: 12
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Text {
                visible: !Performance.windowRulesAvailable
                text: settingsRoot.tr("perf_unavailable")
                color: "#e8a54b"
                font.pixelSize: 11
                width: parent.width
                wrapMode: Text.WordWrap
            }

            Column {
                width: parent.width
                spacing: 6
                Text { text: settingsRoot.tr("perf_fps") + ": " + Math.round(fpsSlider.value); color: "#9db0c4"; font.pixelSize: 12 }
                Slider {
                    id: fpsSlider
                    width: parent.width
                    from: 10; to: 180; stepSize: 5; snapMode: Slider.SnapAlways
                    value: Performance.fps
                    onMoved: Performance.fps = Math.round(value)
                }
                Text { text: settingsRoot.tr("perf_fps_hint"); color: "#62778c"; font.pixelSize: 10; width: parent.width; wrapMode: Text.WordWrap }
            }
        }
    }

    Button {
        anchors.bottom: parent.bottom
        anchors.margins: 20
        anchors.right: parent.right
        width: 120
        height: 38
        contentItem: Text {
            text: Tr.t("settings_close", WallpaperManager.appLanguage)
            color: "white"
            font.bold: true
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle { color: "#5b89b3"; radius: 6 }
        onClicked: settingsRoot.close()
    }
}
