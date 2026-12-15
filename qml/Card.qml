import MoodboostAndroid
import QtQuick
import QtQuick.Layouts

Rectangle {
    id: root
    default property alias content: inner.data
    property int spacing: 10

    radius: Theme.radius
    color: Theme.card
    border.color: Theme.border
    border.width: 1
    // childrenRect (post-polish arranged height) is reliable here;
    // inner.implicitHeight was observed to stay 0 for anchored layouts.
    implicitHeight: inner.childrenRect.height + Theme.pad * 2

    ColumnLayout {
        id: inner
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.pad
        spacing: root.spacing
    }
}
