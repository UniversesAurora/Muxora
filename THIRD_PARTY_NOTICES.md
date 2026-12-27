# Third-party components

Muxora's own source is licensed under MIT. The Windows preview dynamically links
Qt Core and Gui. Its bundled TUIO touch plugin also loads Qt Network.
The deployment includes the Microsoft Visual C++ runtime, Mesa's software OpenGL
renderer and Microsoft's HLSL compiler. Lua is compiled into the application.
Each component keeps its own license.

The `WindowSystemQuick` rendering target used by the preview also links Qt Quick,
Qt Qml, Qt Quick Shapes and Qt Quick Controls under LGPLv3. It uses public
C++ and QML interfaces; Qt ShaderTools' `qsb` prepares its GPU masks at build
time. It does not link Qt Canvas Painter. See the [Qt Quick licensing documentation](https://doc.qt.io/qt-6/qtquick-index.html),
the [matching qtdeclarative source](https://download.qt.io/official_releases/qt/6.12/6.12.0/submodules/qtdeclarative-everywhere-src-6.12.0.zip)
and its [license collection](https://code.qt.io/cgit/qt/qtdeclarative.git/tree/LICENSES?h=v6.12.0).
Actual deployment of that target must retain these runtime notices and licenses.

| Component | Version used | Source and license information |
| --- | --- | --- |
| SSH.NET test keys | PuTTY v2 and v3 | The six PPK fixtures in [the SSH tests](src/ssh/tests/data/ppk/) come from [SSH.NET](https://github.com/sshnet/SSH.NET), under its [MIT license](https://github.com/sshnet/SSH.NET/blob/develop/LICENSE). Used only in tests. |
| Qt | 6.12.0 | Core, Gui, Network and the deployed Qt plugins are used under LGPLv3. [Matching qtbase source ZIP](https://download.qt.io/official_releases/qt/6.12/6.12.0/submodules/qtbase-everywhere-src-6.12.0.zip), [official v6.12.0 tag](https://code.qt.io/cgit/qt/qtbase.git/tag/?h=v6.12.0), [Qt licensing](https://doc.qt.io/qt-6/licensing.html). |
| Qt Serial Port (`Qt6SerialPort.dll`) | 6.12.0 | Unmodified, used under LGPLv3 for terminals on serial ports. [Matching qtserialport source ZIP](https://download.qt.io/official_releases/qt/6.12/6.12.0/submodules/qtserialport-everywhere-src-6.12.0.zip), [official v6.12.0 tag](https://code.qt.io/cgit/qt/qtserialport.git/tag/?h=v6.12.0). |
| Qt translations (`qtbase_zh_CN.qm`) | 6.12.0 | The unmodified official Simplified Chinese catalog is embedded for standard Qt controls and dialogs under BSD-3-Clause, as identified by the installed Qt translations component manifest. Copyright (C) The Qt Company Ltd. and other contributors. [Matching qttranslations source ZIP](https://download.qt.io/official_releases/qt/6.12/6.12.0/submodules/qttranslations-everywhere-src-6.12.0.zip), [official v6.12.0 tag](https://code.qt.io/cgit/qt/qttranslations.git/tag/?h=v6.12.0). The attribution and original license text are retained in `licenses/open-source/qt-translations.txt`. |
| Lua | 5.5.1 | Official [source archive](https://www.lua.org/ftp/lua-5.5.1.tar.gz), under the [MIT license](https://www.lua.org/license.html). Copyright (C) 1994–2026 Lua.org, PUC-Rio. The original notice is retained in [`third_party/licenses/lua.txt`](third_party/licenses/lua.txt). The embedded build adaptation is described below. |
| libghostty-vt (`ghostty-vt.dll`) | 1.1.0 | Unmodified official [Windows x64 package](https://release.files.ghostty.org/libghostty-vt/1.1.0/ghostty-vt-1.1.0-x86_64-windows-gnu.zip), dynamically linked, under the [MIT license](https://github.com/ghostty-org/ghostty/blob/main/LICENSE). Copyright (c) 2024 Mitchell Hashimoto, Ghostty contributors. The original notice is retained in [`third_party/licenses/ghostty.txt`](third_party/licenses/ghostty.txt). |
| node-sixel | 0.16.0 (`9d85f2b`) | The C++ Sixel band decoder from [`wasm/decoder.cpp`](https://github.com/jerch/node-sixel/blob/9d85f2b7a1217e6aadee3e50115836bd4de1247f/wasm/decoder.cpp), statically linked, under the [MIT license](https://github.com/jerch/node-sixel/blob/master/LICENSE). Copyright (c) 2019–2021 Joerg Breitbart. The notice is retained in [`third_party/licenses/node-sixel.txt`](third_party/licenses/node-sixel.txt); see [`third_party/node-sixel/README.md`](third_party/node-sixel/README.md) for the class wrapper used here. |
| Color schemes of Windows Terminal | `98c8c79` | [`src/terminal/color_schemes.json`](src/terminal/color_schemes.json) has the schemes of its [default settings](https://github.com/microsoft/terminal/blob/main/src/cascadia/TerminalSettingsModel/defaults.json), without the selection and cursor colors that are the same for most. [MIT license](https://github.com/microsoft/terminal/blob/main/LICENSE), copyright (c) Microsoft Corporation; the notice is the one of the console host below. |
| Command specs of Fig Autocomplete | 2.692.3 (`aef52ac`) | [`src/completion/specs`](src/completion/specs) holds the subcommands, options and argument templates converted by [`tools/convert-command-specs.mjs`](tools/convert-command-specs.mjs) from [`@withfig/autocomplete`](https://github.com/withfig/autocomplete), under the [MIT license](https://github.com/withfig/autocomplete/blob/master/LICENSE). Copyright (c) 2021 Hercules Labs Inc. (Fig). The notice is retained in [`third_party/licenses/fig-autocomplete.txt`](third_party/licenses/fig-autocomplete.txt). |
| UiUi and IPR | `02fb420`, `76ece46` | The optics, recipes and motion of the glass in [`modules/glass-ui`](modules/glass-ui/README.md) follow [UiUi](https://github.com/ktiays/uiui) and [IPR](https://github.com/ktiays/ipr), under the MIT license. Copyright (c) 2025-2026 ktiays. The notice is retained in [`third_party/licenses/uiui.txt`](third_party/licenses/uiui.txt). |
| Phosphor Icons | 2.1.2 | Unmodified [`Phosphor.ttf`, `Phosphor-Fill.ttf` and `Phosphor-Duotone.ttf`](modules/glass-ui/fonts) of the official [`@phosphor-icons/web` package](https://www.npmjs.com/package/@phosphor-icons/web/v/2.1.2), built into the program, under the [MIT license](https://github.com/phosphor-icons/web/blob/master/LICENSE). Copyright (c) 2020-2021 Phosphor Icons. The notice is retained in [`third_party/licenses/phosphor.txt`](third_party/licenses/phosphor.txt). |
| font-logos | 1.4.0 | Unmodified [`font-logos.ttf`](modules/glass-ui/fonts/font-logos.ttf) from the official [v1.4.0 release](https://github.com/Lukas-W/font-logos/releases/tag/v1.4.0), built into the program, under [The Unlicense](https://github.com/Lukas-W/font-logos/blob/v1.4.0/LICENSE) (public domain). The notice is retained in [`third_party/licenses/font-logos.txt`](third_party/licenses/font-logos.txt). Operating system and distribution marks shown by `font-logos` and Phosphor Icons remain the trademarks of their respective owners and are used only to identify those systems. |
| Windows console host (`conpty.dll`, `OpenConsole.exe`) | 1.25.261218001 | Unmodified files of Microsoft's [`Microsoft.Windows.Console.ConPTY` package](https://www.nuget.org/packages/Microsoft.Windows.Console.ConPTY/1.25.261218001), dynamically linked, under the [MIT license](https://github.com/microsoft/terminal/blob/main/LICENSE). Copyright (c) Microsoft Corporation. The original notice is retained in [`third_party/licenses/microsoft-terminal.txt`](third_party/licenses/microsoft-terminal.txt). |
| libssh (`ssh.dll`) | 0.12.2 | Dynamically linked and replaceable, under the [LGPL 2.1](https://www.libssh.org/features/). Copyright (C) 2003–2026 Aris Adamantiadis, Andreas Schneider and the libssh contributors. Built from the [official source archive](https://www.libssh.org/files/0.12/libssh-0.12.2.tar.xz) with the patches in [`third_party/vcpkg-ports/libssh`](third_party/vcpkg-ports/libssh). The license is retained in [`third_party/licenses/libssh.txt`](third_party/licenses/libssh.txt). |
| X/Y/ZMODEM engines of Synchronet | `9cad7ff` | [`xmodem.c`, `xmodem.h`, `zmodem.c` and `zmodem.h`](https://github.com/SynchronetBBS/sbbs/tree/9cad7fff8aa477381636cf0401626e2e4139d251/src/sbbs3), statically linked, under the 2-clause BSD license in these files. Copyright (c) 2003–2026 Rob Swindell, 2005–2026 Stephen Hurd. The notice is retained in [`third_party/licenses/synchronet.txt`](third_party/licenses/synchronet.txt). The build applies small fixes to its own generated copies, see the [build definition](third_party/synchronet/CMakeLists.txt). No other source of Synchronet is used. |
| OpenSSL (`libcrypto-4-x64.dll`) | 4.1.1 | Used by libssh, dynamically linked, built by [our port](third_party/vcpkg-ports/openssl) from the [official source](https://github.com/openssl/openssl/releases/tag/openssl-4.1.1), under the [Apache License 2.0](https://www.openssl.org/source/license.html). The license is retained in [`third_party/licenses/openssl.txt`](third_party/licenses/openssl.txt). |
| Microsoft Visual C++ runtime (`msvcp140*.dll`, `vcruntime140*.dll`, `concrt140.dll`, `vccorlib140.dll`) | 14.44 (Visual Studio 2022) | Unmodified files from Visual Studio's `VC\Redist\MSVC\<version>\x64\Microsoft.VC143.CRT` directory, deployed beside the application. Distributable under the Visual Studio license terms for Distributable Code ([Visual Studio 2022 redistribution list](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution)). Microsoft terms apply separately. |
| Mesa llvmpipe (`opengl32sw.dll`) | 11.2.2 | Unmodified renderer supplied with the Qt Windows kit (`opengl32sw-64-mesa_11_2_2-signed_sha256`). [Qt's Mesa attribution](https://doc.qt.io/qt-6/qt-attribution-llvmpipe.html) lists MIT and Boost Software License 1.0 terms; their notices are retained in `licenses/open-source/mesa-llvmpipe.txt`. |
| Microsoft Direct3D HLSL Compiler (`D3Dcompiler_47.dll`) | 6.3.9600.16384 | Unmodified Microsoft redistributable supplied with the Qt Windows kit. Copyright Microsoft Corporation. [Microsoft's DirectX SDK redistribution guidance](https://learn.microsoft.com/en-us/windows/win32/directx-sdk--august-2009-) describes distributing this DLL beside an application. Microsoft terms apply separately. |

The deployed Qt kit's `qtbase-sbom.spdx.json` identifies commit
`025bdad181de241e81bf853c8a2d7bf3d19261a9`, which is the official `v6.12.0` tag.
The matching source ZIP has SHA-256
`0529901575c413e34ded504eeda177c4a6dfd0dff1e39ed52c811dc5204b43c7`, as listed
on [Qt's download details page](https://download.qt.io/official_releases/qt/6.12/6.12.0/submodules/qtbase-everywhere-src-6.12.0.zip.mirrorlist).

The deployment retains the source archive's top-level `LICENSES/*.txt` collection
unchanged in `licenses/open-source/qtbase-6.12.0/`. Qt's supplied
`licenses/qtbase-sbom.spdx.json` records component copyright notices and license
identifiers to read with those texts. Qt runtime DLLs remain separate and
replaceable. Muxora does not change the Qt source. The SDK and compiler tools
themselves are not distributed with the preview.

Lua is built from the fixed upstream archive as C++ and statically linked. The
embedded build keeps the instruction hook enabled during `__gc` finalizers so
a stop request also reaches code running during cleanup. CMake generates a build-local copy of
`lgc.c` for this change and checks the expected source location; the downloaded
archive is unchanged. See the [build definition](third_party/lua/CMakeLists.txt)
and [adaptation notes](third_party/lua/README.md). No separate Lua installation or runtime DLL is
required. These notices describe the current source; previously published
preview packages retain the dependency list of their own release.
