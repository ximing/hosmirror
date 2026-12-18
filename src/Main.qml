import QtQuick
import HosMirror 1.0

Rectangle {
    id: root
    width: 412
    height: 800
    color: "#10161b"
    property bool live: bridge.link === "已连接" || bridge.link === "仅投屏"
    property int chrome: bar.height + (panel.visible ? panel.height : 0)

    component Tool: Rectangle {
        property string caption
        property real itemWidth
        signal clicked()
        width: itemWidth
        height: 34
        radius: 7
        color: area.pressed ? "#39ab92" : "#243844"
        border.color: "#3d5a6e"
        Text { anchors.centerIn: parent; text: caption; color: "white"; font.pixelSize: 13 }
        MouseArea { id: area; anchors.fill: parent; onClicked: parent.clicked() }
    }

    Item {
        id: keys
        objectName: "keys"
        anchors.fill: parent
        focus: true
        Keys.onPressed: function(event) {
            event.accepted = bridge.takeKey(event.key, event.modifiers, event.isAutoRepeat)
        }
    }
    Display {
        id: phone
        objectName: "screen"
        anchors.fill: parent
        anchors.bottomMargin: root.chrome
        visible: root.live
    }
    Column {
        visible: !root.live
        width: parent.width - 68
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: -70
        spacing: 16
        Rectangle {
            width: 58; height: 100; radius: 12
            anchors.horizontalCenter: parent.horizontalCenter
            color: "transparent"; border.color: "#62dfbb"; border.width: 3
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 89; width: 22; height: 3; radius: 1.5; color: "#62dfbb"
            }
        }
        Text {
            text: "HosMirror"; font.pixelSize: 25; font.bold: true; color: "white"
            anchors.horizontalCenter: parent.horizontalCenter
        }
        Text {
            width: parent.width; wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            color: "#adc0cd"; font.pixelSize: 15
            text: bridge.link; textFormat: Text.PlainText
        }
    }
    Rectangle {
        id: panel
        visible: bridge.panel !== ""
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: bar.top
        height: bridge.panel === "keys" ? 268 : bridge.clipSyncable ? 252 : 220
        color: "#162028"
        Flickable {
            anchors.fill: parent
            anchors.margins: 12
            contentHeight: column.height
            clip: true
            Column {
                id: column
                width: parent.width
                spacing: 8
                Text {
                    visible: bridge.panel === "clip"
                    width: parent.width
                    wrapMode: Text.Wrap
                    color: "#d5e4ee"
                    font.pixelSize: 13
                    text: bridge.clipNote
                    textFormat: Text.PlainText
                }
                Row {
                    objectName: "clipSwitch"
                    visible: bridge.panel === "clip" && bridge.clipSyncable
                    spacing: 8
                    Rectangle {
                        width: 46; height: 26; radius: 13
                        color: bridge.clipEnabled ? "#62dfbb" : "#2a3944"
                        Rectangle {
                            width: 20; height: 20; radius: 10; y: 3
                            x: bridge.clipEnabled ? 23 : 3; color: "white"
                        }
                        MouseArea { anchors.fill: parent; onClicked: bridge.setClipEnabled(!bridge.clipEnabled) }
                    }
                    Text {
                        text: bridge.clipEnabled ? "双向同步开" : "双向同步关"
                        color: "white"; font.pixelSize: 13
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
                Rectangle {
                    objectName: "clipSend"
                    visible: bridge.panel === "clip"
                    width: 132; height: 30; radius: 7
                    color: send.pressed ? "#39ab92" : "#62dfbb"
                    Text { anchors.centerIn: parent; text: "输入到焦点"; color: "#10231f"; font.pixelSize: 13 }
                    MouseArea { id: send; anchors.fill: parent; onClicked: bridge.sendClipboard() }
                }
                Row {
                    visible: bridge.panel === "keys"
                    spacing: 8
                    Rectangle {
                        width: 88; height: 28; radius: 6; color: "#243844"
                        Text { anchors.centerIn: parent; text: "恢复默认"; color: "white"; font.pixelSize: 12 }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: { bridge.resetKeys(); keys.forceActiveFocus() }
                        }
                    }
                    Text {
                        text: "画面有焦点时生效。Mac 的 Ctrl 是 Control。"
                        color: "#93a8b6"; font.pixelSize: 12
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
                Repeater {
                    model: bridge.panel === "keys" ? bridge.shortcutLines : []
                    delegate: Row {
                        required property string modelData
                        width: column.width
                        spacing: 8
                        readonly property var parts: modelData.split("\t")
                        Text { width: 64; text: parts[1]; color: "white"; font.pixelSize: 13 }
                        Text {
                            width: parent.width - 148
                            text: parts[3] === "1" ? "请按键…" : parts[2]
                            color: parts[3] === "1" ? "#62dfbb" : "#adc0cd"
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                        Rectangle {
                            width: 64; height: 26; radius: 6; color: "#243844"
                            Text { anchors.centerIn: parent; text: "修改"; color: "white"; font.pixelSize: 12 }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: { bridge.beginCapture(parts[0]); keys.forceActiveFocus() }
                            }
                        }
                    }
                }
            }
        }
    }
    Rectangle {
        id: bar
        anchors.bottom: parent.bottom
        width: parent.width
        height: 148
        color: "#1a242e"
        Text {
            x: 12; y: 8
            text: root.live ? bridge.link : "HarmonyOS 7+"
            color: root.live ? "#62dfbb" : "#adbfcb"
            font.pixelSize: 13
        }
        Text {
            x: 12; y: 30
            width: parent.width - 24
            text: bridge.note
            color: "#adc0cd"
            font.pixelSize: 12
            elide: Text.ElideMiddle
            textFormat: Text.PlainText
        }
        Rectangle {
            x: 12; y: 52
            width: parent.width - 24
            height: 30
            radius: 6
            color: "#10161b"
            border.color: path.activeFocus ? "#62dfbb" : "#2c3d49"
            TextInput {
                id: path
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                verticalAlignment: Text.AlignVCenter
                color: "white"
                font.pixelSize: 13
                clip: true
                selectByMouse: true
                text: bridge.saveDir
                onActiveFocusChanged: if (activeFocus) bridge.cancelCapture()
                onEditingFinished: bridge.setSaveDir(text)
                Text {
                    visible: !path.text && !path.activeFocus
                    anchors.verticalCenter: parent.verticalCenter
                    text: "保存目录"
                    color: "#6d8190"
                    font.pixelSize: 13
                }
            }
        }
        Row {
            id: tools
            x: 8; y: 96
            width: parent.width - 16
            spacing: 6
            property real cell: (width - spacing * 4) / 5
            Tool { itemWidth: tools.cell; caption: "截图"; onClicked: { bridge.setSaveDir(path.text); bridge.shoot() } }
            Tool { itemWidth: tools.cell; caption: bridge.recording ? "停止" : "录像"; onClicked: { bridge.setSaveDir(path.text); bridge.toggleRecord() } }
            Tool { itemWidth: tools.cell; caption: "剪贴板"; onClicked: bridge.togglePanel("clip") }
            Tool { itemWidth: tools.cell; caption: "按键"; onClicked: bridge.togglePanel("keys") }
            Tool { itemWidth: tools.cell; caption: "重连"; onClicked: phone.retry() }
        }
    }
}
