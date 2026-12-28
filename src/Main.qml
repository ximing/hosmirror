import QtQuick
import HosMirror 1.0

Rectangle {
    id: root
    width: 412
    height: 800
    color: live ? "#0c0f14" : "#ffffff"
    readonly property bool live: bridge.link === "已连接" || bridge.link === "仅投屏"
    readonly property bool configured: setup.available && setup.ready
    readonly property bool connecting: bridge.link === "正在连接" || bridge.link.startsWith("等待 ") || bridge.link.endsWith("正在重试")
    readonly property int toolbarHeight: 78
    readonly property int chrome: bar.height + (panel.visible ? panel.height : 0)

    component Label: Text {
        renderType: Text.NativeRendering
        textFormat: Text.PlainText
        color: "#1c2536"
        font.pixelSize: 13
    }

    component Tool: Rectangle {
        id: button
        required property string caption
        property bool primary: false
        property bool selected: false
        property bool light: false
        signal clicked()
        height: 34
        radius: 8
        opacity: enabled ? 1 : 0.45
        color: primary ? (area.pressed ? "#1947ba" : "#255ce0")
             : light ? (area.pressed ? "#dee5f3" : "#f1f4f9")
             : selected || area.pressed ? "#3354a4" : area.containsMouse ? "#3b475d" : "#293245"
        Accessible.role: Accessible.Button
        Accessible.name: caption
        Accessible.onPressAction: if (enabled) clicked()
        Label {
            anchors.centerIn: parent
            text: button.caption
            color: button.light ? "#24457c" : "white"
            font.weight: Font.Medium
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: button.clicked()
        }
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
        visible: !root.live && !panel.visible
        width: Math.min(parent.width - 56, 320)
        anchors.centerIn: parent
        anchors.verticalCenterOffset: -16
        spacing: 13
        Image {
            anchors.horizontalCenter: parent.horizontalCenter
            source: "qrc:/assets/HosMirror.png"
            width: 106; height: width
            mipmap: true
        }
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "HosMirror"
            font.pixelSize: 25
            font.weight: Font.DemiBold
        }
        Label {
            width: parent.width
            wrapMode: Text.Wrap
            lineHeight: 1.35
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: 15
            text: !setup.available ? "选择 HarmonyOS SDK 中的 hdc"
                : !setup.ready ? "准备投屏与控制组件" : bridge.link
        }
        Label {
            width: parent.width
            wrapMode: Text.Wrap
            lineHeight: 1.45
            color: "#526077"
            horizontalAlignment: Text.AlignHCenter
            text: setup.message || (!setup.available
                ? "安装 DevEco Studio 或 Command Line Tools 后，选择 toolchains 文件夹中的 hdc。"
                : !setup.ready ? "从华为云获取 xdevice-devicetest 26.0.0.500。校验后会将两个组件传到已授权手机的临时目录。"
                : "用 USB 连接 HarmonyOS 7 手机，解锁屏幕并允许 USB 调试。")
        }
        Item { width: 1; height: 2 }
        Tool {
            width: parent.width; height: 39
            primary: true
            enabled: !setup.busy && !(root.configured && root.connecting)
            caption: !setup.available ? "选择 hdc…" : !setup.ready ? (setup.busy ? "正在准备…" : "下载并连接")
                : root.connecting ? "正在连接…" : "重新连接"
            onClicked: {
                if (!setup.available) setup.chooseHdc()
                else if (!setup.ready) setup.download()
                else phone.retry()
            }
        }
        Tool {
            visible: !root.configured
            width: parent.width; height: 38
            enabled: !setup.busy
            light: true
            caption: setup.available ? "从本地导入 .whl…" : "打开华为开发者下载页"
            onClicked: setup.available ? setup.chooseWheel() : setup.toolsPage()
        }
    }
    Rectangle {
        id: panel
        visible: bridge.panel !== ""
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: bar.top
        height: bridge.panel === "keys" ? 268 : bridge.clipSyncable ? 252 : 220
        color: "#192131"
        Flickable {
            anchors.fill: parent
            anchors.margins: 12
            contentHeight: column.height
            clip: true
            Column {
                id: column
                width: parent.width
                spacing: 8
                Label {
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
                    Label {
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
                    Label { anchors.centerIn: parent; text: "输入到焦点"; color: "#10231f"; font.pixelSize: 13 }
                    MouseArea { id: send; anchors.fill: parent; onClicked: bridge.sendClipboard() }
                }
                Row {
                    visible: bridge.panel === "keys"
                    spacing: 8
                    Rectangle {
                        width: 88; height: 28; radius: 6; color: "#303e57"
                        Label { anchors.centerIn: parent; text: "恢复默认"; color: "white"; font.pixelSize: 12 }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: { bridge.resetKeys(); keys.forceActiveFocus() }
                        }
                    }
                    Label {
                        text: "点击修改后按下新组合键"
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
                        Label { width: 64; text: parts[1]; color: "white"; font.pixelSize: 13 }
                        Label {
                            width: parent.width - 148
                            text: parts[3] === "1" ? "请按键…" : parts[2]
                            color: parts[3] === "1" ? "#62dfbb" : "#adc0cd"
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                        Rectangle {
                            width: 64; height: 26; radius: 6; color: "#303e57"
                            Label { anchors.centerIn: parent; text: "修改"; color: "white"; font.pixelSize: 12 }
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
        height: root.live || panel.visible ? root.toolbarHeight : 0
        color: "#192131"
        visible: height > 0
        Row {
            x: 12; y: 9; spacing: 6
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 7; height: 7; radius: 4
                color: bridge.recording ? "#ff726c" : root.live ? "#55d9b0" : "#ffb858"
            }
            Label {
                id: status
                text: bridge.recording ? "录制中" : root.live ? bridge.link : "未连接"
                color: "#edf2fa"; font.pixelSize: 12
            }
            Label {
                width: bar.width - status.width - 49
                text: bridge.note || "点击画面操作设备"
                elide: Text.ElideMiddle
                horizontalAlignment: Text.AlignRight
                color: "#b2c1d7"; font.pixelSize: 12
            }
        }
        Row {
            id: tools
            x: 8; y: 34
            width: parent.width - 16
            spacing: 4
            property real cell: (width - spacing * 6 - 16) / 7
            Tool { width: tools.cell; caption: "返回"; onClicked: bridge.action("back") }
            Tool { width: tools.cell; caption: "主页"; onClicked: bridge.action("home") }
            Tool { width: tools.cell; caption: "截图"; onClicked: bridge.shoot() }
            Tool { width: tools.cell; caption: bridge.recording ? "停止" : "录像"; selected: bridge.recording; onClicked: bridge.toggleRecord() }
            Tool { width: tools.cell + 16; caption: "剪贴板"; selected: bridge.panel === "clip"; onClicked: bridge.togglePanel("clip") }
            Tool { width: tools.cell; caption: "按键"; selected: bridge.panel === "keys"; onClicked: bridge.togglePanel("keys") }
            Tool { width: tools.cell; caption: "重连"; enabled: root.configured && !root.connecting; onClicked: phone.retry() }
        }
    }
}
