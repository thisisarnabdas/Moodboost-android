import MoodboostAndroid
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    property string title: ""
    property bool showBack: false
    signal back

    implicitHeight: 54

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 16
        spacing: 4

        ToolButton {
            visible: root.showBack
            text: "‹"
            font.pixelSize: 32
            font.bold: true
            onClicked: root.back()
            Layout.preferredWidth: 44
            Layout.preferredHeight: 44
        }

        Label {
            text: root.title
            color: Theme.text
            font.pixelSize: 21
            font.bold: true
            elide: Text.ElideRight
            Layout.fillWidth: true
            verticalAlignment: Text.AlignVCenter
        }
    }
}
