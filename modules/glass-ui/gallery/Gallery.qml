// SPDX-License-Identifier: MIT
import QtQuick

Window {
    id: root
    property string page: "materials"
    property bool dark: false

    visible: true
    width: 1100
    height: 760
    title: "Glass Gallery"

    MaterialsPage {
        anchors.fill: parent
        visible: root.page === "materials"
        dark: root.dark
    }
}
