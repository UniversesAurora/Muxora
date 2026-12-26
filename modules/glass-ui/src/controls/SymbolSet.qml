// SPDX-License-Identifier: MIT
pragma Singleton
import QtQuick

// What the names of symbols stand for: characters of the Phosphor icon fonts,
// which look much like the SF Symbols of Apple. Those may only be used on
// Apple's systems.
QtObject {
    readonly property string outline: outlineFont.name
    readonly property string filled: filledFont.name
    // Its characters are the areas that the lines of the outline enclose. The
    // lines themselves are the ones after each, and the same as in the outline.
    readonly property string areas: areasFont.name
    readonly property var characters: ({
        add: "\uE3D4", remove: "\uE32A", close: "\uE4F6", check: "\uE182", more: "\uE1FE",
        search: "\uE30C", settings: "\uE272", appearance: "\uE6C8", edit: "\uE3B4", trash: "\uE4A6", share: "\uEAF0",
        copy: "\uE1CA", move: "\uE026", paste: "\uE196", link: "\uE2E2", reload: "\uE036",
        download: "\uE20C", upload: "\uE4C0", open: "\uE5DE", clean: "\uEC54", compare: "\uE27C", cancel: "\uE4F8",
        play: "\uE3D0", stop: "\uE46C", pause: "\uE39E",
        back: "\uE138", forward: "\uE13A", up: "\uE13C", down: "\uE136",
        upward: "\uE08E", downward: "\uE03E", toLeft: "\uE058", toRight: "\uE06C",
        file: "\uE230", folder: "\uE24A", terminal: "\uEAE8", browser: "\uE288",
        server: "\uE2A0", network: "\uEDDE", key: "\uE2D6", keyboard: "\uE2D8", lock: "\uE308",
        sidebar: "\uEC24", bookmark: "\uE0EA", eye: "\uE220", tunnel: "\uE39C", connect: "\uEB5A", transfers: "\uE098",
        window: "\uE5DA", detach: "\uE64C", drive: "\uE29E", computer: "\uE560", tabs: "\uE778", splitRight: "\uE870", splitDown: "\uE874",
        pin: "\uE3E2", unpin: "\uE3E4", star: "\uE46A", bell: "\uE0CE",
        info: "\uE2CE", done: "\uE184", warning: "\uE4E0", error: "\uE4F8", question: "\uE3E8"
    })

    readonly property FontLoader outlineFont: FontLoader { source: "Phosphor.ttf" }
    readonly property FontLoader filledFont: FontLoader { source: "Phosphor-Fill.ttf" }
    readonly property FontLoader areasFont: FontLoader { source: "Phosphor-Duotone.ttf" }
}
