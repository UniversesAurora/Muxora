// SPDX-License-Identifier: MIT
pragma Singleton
import QtQuick

// What the names of symbols stand for: characters of the Phosphor icon fonts
// (which look much like the SF Symbols of Apple; those may only be used on
// Apple's systems), operating system logos from font-logos (with Windows,
// macOS and Android from Phosphor), or local/provider image URLs.
QtObject {
    readonly property string outline: outlineFont.name
    readonly property string filled: filledFont.name
    // Its characters are the areas that the lines of the outline enclose. The
    // lines themselves are the ones after each, and the same as in the outline.
    readonly property string areas: areasFont.name
    readonly property string logoFont: logosFont.name
    readonly property var characters: ({
        add: "\uE3D4", remove: "\uE32A", close: "\uE4F6", check: "\uE182", more: "\uE1FE", overflow: "\uE12A",
        search: "\uE30C", settings: "\uE272", appearance: "\uE6C8", edit: "\uE3B4", trash: "\uE4A6", share: "\uEAF0",
        copy: "\uE1CA", move: "\uE026", paste: "\uE196", link: "\uE2E2", reload: "\uE036",
        download: "\uE20C", upload: "\uE4C0", open: "\uE5DE", clean: "\uEC54", compare: "\uE27C", cancel: "\uE4F8",
        play: "\uE3D0", stop: "\uE46C", pause: "\uE39E",
        back: "\uE138", forward: "\uE13A", up: "\uE13C", down: "\uE136",
        upward: "\uE08E", downward: "\uE03E", toLeft: "\uE058", toRight: "\uE06C",
        largeIcons: "\uE464", smallIcons: "\uEC8C", list: "\uE546", details: "\uE2F2", picture: "\uE2CA",
        file: "\uE230", folder: "\uE25A", terminal: "\uEAE8", browser: "\uE288",
        server: "\uE2A0", network: "\uEDDE", key: "\uE2D6", keyboard: "\uE2D8", lock: "\uE308",
        sidebar: "\uEC24", bookmark: "\uE0EA", eye: "\uE220", tunnel: "\uE39C", connect: "\uEB5A", transfers: "\uE098",
        window: "\uE5DA", detach: "\uE64C", drive: "\uE29E", computer: "\uE560", tabs: "\uE778", splitRight: "\uE870", splitDown: "\uE874",
        pin: "\uE3E2", unpin: "\uE3E4", star: "\uE46A", bell: "\uE0CE",
        cloud: "\uE1AA", database: "\uE1DE", code: "\uE1BC", shield: "\uE40A", rocket: "\uE3FC", wrench: "\uE5D4", cpu: "\uE610", cube: "\uE1DA", git: "\uE278", sparkle: "\uE6A2",
        info: "\uE2CE", done: "\uE184", warning: "\uE4E0", error: "\uE4F8", question: "\uE3E8"
    })
    // Operating system logos addressed as "os/<id>". Codepoints come from
    // font-logos 1.4.0's assets/font-logos.css, except windows, macos and
    // android which come from Phosphor-Fill.ttf. Brand colors that blend into
    // light or dark backgrounds (black, dark blue, white) are omitted so
    // Symbol draws them in the text color.
    readonly property var logos: ({
        linux: { character: "\uF31A" },
        ubuntu: { character: "\uF31B", color: "#E95420" },
        debian: { character: "\uF306", color: "#D70A53" },
        fedora: { character: "\uF30A", color: "#51A2DA" },
        arch: { character: "\uF303", color: "#1793D1" },
        alpine: { character: "\uF300" },
        centos: { character: "\uF304", color: "#A14F8C" },
        rocky: { character: "\uF32B", color: "#10B981" },
        almalinux: { character: "\uF31D", color: "#0069DA" },
        rhel: { character: "\uF316", color: "#EE0000" },
        opensuse: { character: "\uF314", color: "#73BA25" },
        kali: { character: "\uF327", color: "#367BF0" },
        manjaro: { character: "\uF312", color: "#35BF5C" },
        linuxmint: { character: "\uF30E", color: "#69B53F" },
        nixos: { character: "\uF313", color: "#5277C3" },
        gentoo: { character: "\uF30D" },
        pop: { character: "\uF32A", color: "#48B9C7" },
        elementary: { character: "\uF309", color: "#3892E0" },
        endeavouros: { character: "\uF322", color: "#7F3FBF" },
        cachyos: { character: "\uF385", color: "#00AA88" },
        void: { character: "\uF32E", color: "#478061" },
        slackware: { character: "\uF318" },
        openwrt: { character: "\uF382", color: "#00B5E2" },
        raspberrypi: { character: "\uF315", color: "#C51A4A" },
        deepin: { character: "\uF321", color: "#007CFF" },
        zorin: { character: "\uF32F", color: "#15A6F0" },
        devuan: { character: "\uF307" },
        artix: { character: "\uF31F", color: "#10A0CC" },
        garuda: { character: "\uF337", color: "#E66100" },
        parrot: { character: "\uF329", color: "#00A8B5" },
        nobara: { character: "\uF380" },
        mxlinux: { character: "\uF33F" },
        mageia: { character: "\uF310", color: "#2397D4" },
        solus: { character: "\uF32D", color: "#5294E2" },
        kubuntu: { character: "\uF333", color: "#0079C1" },
        coreos: { character: "\uF305", color: "#2E9CE6" },
        aosc: { character: "\uF301", color: "#C52A2A" },
        guix: { character: "\uF325", color: "#D49B00" },
        postmarketos: { character: "\uF374", color: "#009900" },
        qubesos: { character: "\uF342", color: "#3874D8" },
        tails: { character: "\uF343" },
        freebsd: { character: "\uF30C", color: "#D62828" },
        openbsd: { character: "\uF328", color: "#C99700" },
        illumos: { character: "\uF326", color: "#FF430F" },
        docker: { character: "\uF308", color: "#2496ED" },
        windows: { character: "\uE692", color: "#0078D4", phosphor: true },
        macos: { character: "\uE516", phosphor: true },
        android: { character: "\uE008", color: "#30B36B", phosphor: true }
    })

    // Only QML image providers and local files (triple slash excludes UNC hosts).
    function isImage(name: string): bool {
        return name.startsWith("image://") || name.startsWith("file:///")
    }
    function isLogo(name: string): bool {
        return name.startsWith("os/") && name.slice(3) in logos
    }
    function has(name: string): bool {
        return name in characters || isLogo(name) || isImage(name)
    }
    function logoColor(name: string): color {
        if (!isLogo(name)) return Qt.rgba(0, 0, 0, 0)
        const hex = logos[name.slice(3)].color
        return hex ? Qt.color(hex) : Qt.rgba(0, 0, 0, 0)
    }

    readonly property FontLoader outlineFont: FontLoader { source: "Phosphor.ttf" }
    readonly property FontLoader filledFont: FontLoader { source: "Phosphor-Fill.ttf" }
    readonly property FontLoader areasFont: FontLoader { source: "Phosphor-Duotone.ttf" }
    readonly property FontLoader logosFont: FontLoader { source: "font-logos.ttf" }
}
