import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 520; height: 430
    minimumWidth: 520; maximumWidth: 520; minimumHeight: 430; maximumHeight: 430
    visible: true; title: "Velocity"; color: "transparent"
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.Window

    property var styleApi: (typeof appearance !== "undefined" && appearance) ? appearance : null
    property int localSurface: 0
    property int localAccent: 0
    readonly property var accentPalette: ["#adc0ff", "#bea4ff", "#7ae0b5", "#ffab70", "#d2d6e0"]
    readonly property int surfaceStyle: styleApi ? styleApi.surfaceStyle : localSurface
    readonly property int accentTheme: styleApi ? styleApi.accentTheme : localAccent
    readonly property color accent: styleApi ? styleApi.accent : accentPalette[localAccent]
    readonly property color fg: styleApi ? styleApi.foreground : "#f3f5fc"
    readonly property color dim: styleApi ? styleApi.dim : "#c1c9dc"
    readonly property color faint: styleApi ? styleApi.faint : "#7a8298"
    readonly property color cardColor: styleApi ? styleApi.card : (surfaceStyle === 1 ? "#14151a" : surfaceStyle === 2 ? Qt.rgba(52/255,60/255,88/255,0.44) : Qt.rgba(24/255,27/255,37/255,0.89))
    readonly property color elevatedColor: styleApi ? styleApi.elevated : (surfaceStyle === 1 ? "#1e2028" : surfaceStyle === 2 ? Qt.rgba(86/255,98/255,136/255,0.54) : Qt.rgba(42/255,47/255,63/255,0.95))
    readonly property color frame: styleApi ? styleApi.border : (surfaceStyle === 2 ? Qt.rgba(accent.r, accent.g, accent.b, 0.44) : "#28ffffff")
    readonly property color windowColor: styleApi ? styleApi.background : (surfaceStyle === 1 ? "#0b0c10" : "#d20b0c10")
    readonly property bool canLaunch: backend.libraryAvailable && !backend.busy && !backend.gameRunning
    readonly property color stateColor: backend.state === "error" ? "#e8746c" : accent
    onActiveChanged: backend.setActive(active)

    function statusText() {
        if (backend.state === "error") return backend.detail.length ? backend.detail : qsTr("Could not launch Counter-Strike 2.")
        if (backend.state === "starting-steam") return qsTr("Starting Steam…")
        if (backend.state === "launching") return qsTr("Launching Counter-Strike 2…")
        if (backend.state === "running") return qsTr("Counter-Strike 2 is running")
        return qsTr("Ready to launch")
    }
    function applySurface(index) {
        if (styleApi) styleApi.surfaceStyle = index; else localSurface = index
    }
    function applyAccent(index) {
        if (styleApi) styleApi.accentTheme = index; else localAccent = index
    }
    Shortcut { sequence: "Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; onActivated: if (win.canLaunch) backend.launch() }
    Shortcut { sequence: "?"; onActivated: help.opened ? help.close() : help.open() }

    Rectangle { anchors.fill: parent; radius: 5; color: win.windowColor; border.width: 1; border.color: win.frame
        MouseArea { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 90; onPressed: win.startSystemMove() }
        ColumnLayout { anchors.fill: parent; spacing: 0
            RowLayout { Layout.fillWidth: true; Layout.preferredHeight: 90; Layout.leftMargin: 28; Layout.rightMargin: 28
                Image { source: "qrc:/velocity-minimal.png"; Layout.preferredWidth: 38; Layout.preferredHeight: 42; fillMode: Image.PreserveAspectFit }
                Label { text: "velocity"; color: win.accent; font.pixelSize: 27; font.weight: Font.Medium; Layout.leftMargin: 10 }
                Item { Layout.fillWidth: true }
                Row { spacing: 5; Layout.alignment: Qt.AlignVCenter
                    Repeater { model: 5
                        Rectangle { width: 7; height: 7; radius: 4; color: win.accentPalette[index]
                            border.width: win.accentTheme === index ? 1 : 0; border.color: win.fg
                            MouseArea { anchors.fill: parent; anchors.margins: -3; onClicked: win.applyAccent(index) }
                        }
                    }
                }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: win.frame }
            RowLayout { Layout.fillWidth: true; Layout.preferredHeight: 42; Layout.leftMargin: 29; Layout.rightMargin: 28
                Label { text: "Loader"; color: win.accent; font.pixelSize: 13 }
                Item { Layout.fillWidth: true }
                Row { spacing: 8; Layout.alignment: Qt.AlignVCenter
                    Repeater { model: ["Glass", "Obsidian", "Liquid Glass"]
                        Label { text: index === 0 ? qsTr("Glass") : index === 1 ? qsTr("Obsidian") : qsTr("Liquid Glass")
                            color: win.surfaceStyle === index ? win.accent : win.faint; font.pixelSize: 10
                            MouseArea { anchors.fill: parent; anchors.margins: -3; onClicked: win.applySurface(index) }
                        }
                    }
                }
            }
            Rectangle { Layout.fillWidth: true; Layout.leftMargin: 28; Layout.rightMargin: 28; height: 1; color: win.frame }
            Rectangle { Layout.fillWidth: true; Layout.leftMargin: 28; Layout.rightMargin: 28; Layout.topMargin: 18; Layout.preferredHeight: 174; color: win.surfaceStyle === 1 ? "#000000" : win.cardColor; border.width: 1; border.color: win.frame; radius: 4
                ColumnLayout { anchors.fill: parent; anchors.leftMargin: 16; anchors.rightMargin: 16; anchors.topMargin: 17; anchors.bottomMargin: 16; spacing: 0
                    RowLayout { Layout.fillWidth: true
                        Rectangle { Layout.preferredWidth: 5; Layout.preferredHeight: 5; color: win.accent }
                        Label { Layout.fillWidth: true; Layout.leftMargin: 9; text: "Counter-Strike 2"; color: win.fg; font.pixelSize: 14 }
                        Label { text: Math.round(backend.progress * 100) + "%"; color: win.dim; font.pixelSize: 11 }
                    }
                    Label { objectName: "statusText"; Layout.topMargin: 14; Layout.leftMargin: 1; text: win.statusText(); color: win.dim; font.pixelSize: 12 }
                    RowLayout { Layout.topMargin: 14; Layout.leftMargin: 1; spacing: 8
                        Repeater { model: 3
                            Rectangle { Layout.preferredWidth: 132; Layout.preferredHeight: 24; radius: 4; color: win.surfaceStyle === 1 ? win.elevatedColor : "transparent"; border.width: 1; border.color: win.frame
                                readonly property bool ok: index === 0 ? backend.cs2Found : index === 1 ? backend.patched : backend.gameRunning
                                Label { anchors.centerIn: parent; font.pixelSize: 10
                                    text: index === 0 ? (parent.ok ? qsTr("Counter-Strike 2 found") : qsTr("Counter-Strike 2 not found"))
                                        : index === 1 ? (parent.ok ? qsTr("Patched") : qsTr("Not patched"))
                                        : (parent.ok ? qsTr("Running") : qsTr("Not running"))
                                    color: parent.ok ? win.accent : win.faint
                                }
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                    Rectangle { Layout.fillWidth: true; height: 4; radius: 2; color: win.surfaceStyle === 1 ? "#22242c" : Qt.rgba(11/255,12/255,16/255,0.75)
                        Rectangle { width: parent.width * Math.max(0, Math.min(1, backend.progress)); height: parent.height; radius: 2; color: win.accent }
                    }
                }
            }
            Item { Layout.fillHeight: true }
            RowLayout { Layout.fillWidth: true; Layout.preferredHeight: 40; Layout.minimumHeight: 40; Layout.leftMargin: 29; Layout.rightMargin: 29; Layout.bottomMargin: 24; spacing: 12
                ColumnLayout { Layout.preferredWidth: 298; Layout.minimumWidth: 298; Layout.maximumWidth: 298; spacing: 3
                    Label { text: "00:00"; color: win.dim; font.family: "monospace"; font.pixelSize: 12 }
                    Label { text: "make it yours"; color: win.faint; font.pixelSize: 10 }
                }
                Button { id: launchButton; objectName: "launchButton"; Layout.preferredWidth: 152; Layout.preferredHeight: 40; Layout.minimumHeight: 40; Layout.alignment: Qt.AlignRight | Qt.AlignVCenter; enabled: win.canLaunch; text: backend.busy ? qsTr("Launching…") : qsTr("Launch")
                    onClicked: backend.launch()
                    contentItem: Label { text: launchButton.text; color: launchButton.enabled ? win.accent : win.dim; font.pixelSize: 12; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    background: Rectangle { color: win.surfaceStyle === 1 ? win.elevatedColor : win.cardColor; border.width: 1; border.color: launchButton.enabled ? win.frame : "#1affffff"; radius: 4 }
                }
            }
        }
    }
    Popup { id: help; objectName: "help"; anchors.centerIn: Overlay.overlay; modal: true; focus: true; closePolicy: Popup.CloseOnEscape; padding: 16; background: Rectangle { color: win.elevatedColor; border.width: 1; border.color: win.frame; radius: 3 }
        ColumnLayout { spacing: 7
            Label { text: "Space    " + qsTr("Launch"); color: win.fg }
            Label { text: "Q            " + qsTr("Quit"); color: win.fg }
            Label { text: "?            " + qsTr("Show or hide the shortcuts"); color: win.fg }
        }
    }
}
