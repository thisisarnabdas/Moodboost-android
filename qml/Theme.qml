pragma Singleton
import QtQuick

// Shared palette. Main.qml binds `dark` to the C++ darkMode setting.
QtObject {
    property bool dark: false

    readonly property color bg: dark ? "#101315" : "#F7F4EF"
    readonly property color card: dark ? "#1B2026" : "#FFFFFF"
    readonly property color text: dark ? "#EFEBE3" : "#1D2521"
    readonly property color subtext: dark ? "#9AA5B1" : "#6B756F"
    readonly property color border: dark ? "#2A323B" : "#E4DDD0"
    readonly property color primary: "#0F766E"
    readonly property color primarySoft: dark ? "#134E4A" : "#D7F2EC"
    readonly property color accent: "#D97706"
    readonly property color danger: "#DC2626"
    readonly property color chip: dark ? "#232B33" : "#EFE9DE"

    readonly property int radius: 16
    readonly property int pad: 16
}
