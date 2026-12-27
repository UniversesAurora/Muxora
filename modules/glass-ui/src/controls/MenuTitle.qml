// SPDX-License-Identifier: MIT
import QtQuick

// The title of a menu or of an item in one. An ampersand in it stands before
// the key that chooses the item. It is underlined only on demand, as Windows
// does it; macOS has none.
Text {
    id: control
    required property string title
    property bool showsAccessKey: false

    // Translations add the key in brackets where their script has no such
    // letter: 打开(&O).
    text: {
        if (!title.includes("&")) return title
        if (!showsAccessKey) return title.replace(/\(&[^&]\)/, "").replace(/&(.)/g, "$1")
        return title.replace(/</g, "&lt;").replace(/&(?!lt;)(.)/g, (match, key) => key === "&" ? "&amp;" : `<u>${key}</u>`)
    }
    textFormat: showsAccessKey && title.includes("&") ? Text.StyledText : Text.PlainText
    verticalAlignment: Text.AlignVCenter
    elide: Text.ElideRight
}
