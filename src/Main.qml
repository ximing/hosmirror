import QtQuick
import HosMirror 1.0

Rectangle {
    id: root
    width: 412
    height: 800
    color: "#10161b"
    property string status: "正在连接"
    property bool live: status === "已连接" || status === "仅投屏"

    Display {
        id: phone
        objectName: "screen"
        anchors.fill: parent
        anchors.bottomMargin: 54
        visible: root.live
    }
    Column {
        visible: !root.live
        width: parent.width - 68
        anchors.centerIn: parent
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
            width: parent.width; wrapMode: Text.WrapAnywhere
            horizontalAlignment: Text.AlignHCenter
            color: "#adc0cd"; font.pixelSize: 15
            text: root.status; textFormat: Text.PlainText
        }
    }
    Rectangle {
        anchors.bottom: parent.bottom; width: parent.width; height: 54
        color: "#1a242e"
        Text {
            x: 18; anchors.verticalCenter: parent.verticalCenter
            text: root.live ? root.status : "HarmonyOS 7+"
            color: root.live ? "#62dfbb" : "#adbfcb"
        }
        Rectangle {
            anchors.right: parent.right; anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            width: 84; height: 32; radius: 7
            color: button.pressed ? "#39ab92" : "#62dfbb"
            Text { anchors.centerIn: parent; text: "重新连接"; color: "#10231f" }
            MouseArea { id: button; anchors.fill: parent; onClicked: phone.retry() }
        }
    }
}
