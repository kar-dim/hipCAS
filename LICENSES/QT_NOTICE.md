# Qt notices and source information

hipCAS uses the unmodified Qt 6.12.0 MSVC 2022 x64 shared libraries provided by The Qt Company.
Qt is copyright The Qt Company Ltd. and its contributors. Qt is a trademark of The Qt Company Ltd.

The deployed Qt libraries are used under the GNU Lesser General Public License version 3.
The license texts are in `QT_LICENSE_LGPLv3.txt` and `QT_LICENSE_GPLv3.txt`.
The entry point helper is used under BSD-3-Clause. FreeType is used under the FreeType Project License.
Their terms and the other third-party attributions are in `QT_THIRD_PARTY_NOTICES.txt`.
That file includes optional platform code from the same Qt modules, some of which is absent from this build.

## Corresponding source

Qt source archives are not bundled with the application. The matching unmodified source modules are:

- qtbase, for Core, GUI, Widgets and their platform/style plugins
- qtimageformats, for additional image format plugins
- qtsvg, for SVG icon support

The archives contain the modules' build scripts and third-party source code. hipCAS makes no changes to Qt.

Each archive below is available from this exact upstream download directory:
https://download.qt.io/official_releases/qt/6.12/6.12.0/submodules/

| Archive | SHA256 |
|---|---|
| `qtbase-everywhere-src-6.12.0.tar.xz` | `a951bd163c7b80fc6b8c88d7668fb56abf91c152373e13c10666763238131307` |
| `qtimageformats-everywhere-src-6.12.0.tar.xz` | `0943132b5db8de6b6a7f1d162682173e8763c7ed94e80fd39113292845f67762` |
| `qtsvg-everywhere-src-6.12.0.tar.xz` | `e4ab39534ec97987b1b9b60ef7f4d3253d5912a69f8c713a01753174a4029331` |

Upstream build instructions:
https://doc.qt.io/qt-6.12/windows-building.html
https://doc.qt.io/qt-6.12/configure-options.html

## Replacing Qt

You may modify Qt and replace its shared libraries with compatible versions, and run hipCAS with those versions.
You may reverse engineer hipCAS to debug modifications to the Qt libraries, as permitted by LGPLv3.
No hipCAS license term overrides those permissions.

Close hipCAS before replacing libraries. The Qt DLLs are beside `hipCAS-GUI.exe` and the plugins are in the
adjacent `iconengines`, `imageformats`, `platforms` and `styles` directories. Replace the required DLLs and
plugins with an ABI-compatible MSVC x64 build of the same Qt module set.
