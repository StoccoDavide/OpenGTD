# Installing OpenGTD

OpenGTD is a power grid tycoon game built on OpenTTD 16.0. It is not an official
OpenTTD project, and it installs next to OpenTTD without touching it: it has its own
program name (`opengtd`), install folder, settings folder and save folder.

Every package contains everything needed to play:

- the game itself;
- the OpenGFX 8.0 base graphics (GPLv2; its license and readme are in `docs/opengfx/`);
- the OpenSFX 1.0.3 base sounds (sounds under CC BY-SA 3.0, other files GPLv2 or later /
  CDDL 1.1; license, readme and sound credits in `docs/opensfx/`);
- the OpenMSX 0.4.2 base music (GPLv2; license, readme and music credits in `docs/openmsx/`);
- the scenarios `opengtd_tutorial` (first grid), `opengtd_tutorial_stability`,
  `opengtd_tutorial_economy` and `opengtd_weak_region`, which you open from the
  main menu with **Play Scenario**;
- the documentation (`README.md`, `INSTALL.md`, `docs/opengtd/` (manual, project report and decisions)).

The game uses OpenSFX and OpenMSX automatically, so it has sound effects and music
out of the box. You can switch sets (or turn them off with *NoSound* / *NoMusic*) in
**Game Options > Sound > Base sounds set / Base music set**.

**Upgrading from an older OpenGTD without sound:** an older version that found no sound
set saved *NoSound* as your choice in `openttd.cfg` (`soundsset = NoSound`). The game
then stays silent after the upgrade until you pick **OpenSFX** under **Game Options > Sound >
Base sounds set**, or delete that `soundsset` line from the configuration file.

## Download

Packages are built by the `OpenGTD Release` GitHub Actions workflow
(`.github/workflows/opengtd-release.yml`). Download them from the run's
**Artifacts** section:

| Artifact                   | Contents                                                     |
|----------------------------|--------------------------------------------------------------|
| `opengtd-macos-universal`  | `opengtd-<version>-macos-universal.dmg` (Apple Silicon + Intel) |
| `opengtd-windows-x64`      | `opengtd-<version>-windows-win64.exe` installer and `.zip`      |
| `opengtd-windows-x86`      | 32-bit installer and `.zip`                                     |
| `opengtd-windows-arm64`    | Windows on ARM installer and `.zip`                             |
| `opengtd-linux-deb`        | `.deb` for Ubuntu 24.04 and its derivatives                     |
| `opengtd-linux-rpm`        | `.rpm` for Fedora                                               |
| `opengtd-linux-generic`    | `.tar.xz` with bundled libraries, for any distribution          |

You can also build them yourself; see [Building the installers](#building-the-installers).

## macOS

1. Open the `.dmg` file and drag **OpenGTD** to **Applications**.
2. The app is signed ad-hoc only, not with an Apple Developer ID, and it is not
   notarized. The first time, Gatekeeper refuses to open it ("OpenGTD cannot be opened
   because Apple cannot check it for malicious software"). Do one of these:
   - In Finder, right-click (or Control-click) **OpenGTD** in Applications, choose
     **Open**, then **Open** again in the dialog. On macOS 15 and newer, if no Open
     button appears, go to **System Settings > Privacy & Security** and click
     **Open Anyway** next to the OpenGTD message.
   - Or remove the quarantine flag in Terminal:

         xattr -dr com.apple.quarantine /Applications/OpenGTD.app

   You only have to do this once.

Saves, screenshots, settings (`openttd.cfg`) and downloaded content are stored in
`~/Documents/OpenGTD`. Extra content for all users can go in
`/Library/Application Support/OpenGTD`.

To uninstall, delete `/Applications/OpenGTD.app` (and `~/Documents/OpenGTD` if you
want to remove your saves too).

## Windows

**Installer:** run `opengtd-<version>-windows-win64.exe`. It installs to
`C:\Program Files\OpenGTD` and adds an **OpenGTD** Start menu shortcut and an uninstall
entry called "OpenGTD" in **Settings > Apps**. An existing OpenTTD installation is not
affected.

**ZIP:** unpack the `.zip` anywhere and run `opengtd.exe`. No installation is needed.

The files are not code-signed, so Microsoft Defender SmartScreen may show
"Windows protected your PC". Click **More info**, then **Run anyway**. If your browser
blocks the download, choose **Keep** in its download list.

Saves, screenshots, settings (`openttd.cfg`) and downloaded content are stored in
`Documents\OpenGTD`.

To uninstall, use **Settings > Apps > OpenGTD > Uninstall** (installer), or delete the
folder (ZIP).

## Linux

**Debian / Ubuntu:**

    sudo apt install ./opengtd_<version>_amd64.deb

**Fedora:**

    sudo dnf install ./opengtd-<version>.x86_64.rpm

Both put the game in `/usr/bin/opengtd`, its data in `/usr/share/opengtd`, the
documentation in `/usr/share/doc/opengtd`, and add an **OpenGTD** menu entry
(`opengtd.desktop`). They can be installed next to a distribution `openttd` package.

**Any distribution (generic .tar.xz):**

    tar xf opengtd-<version>-linux-generic-amd64.tar.xz
    cd opengtd-<version>-linux-generic-amd64
    ./opengtd

The generic archive includes its libraries in `lib/` and needs glibc 2.28 or newer.

Saves and downloaded content are stored in `~/.local/share/opengtd`, settings in
`~/.config/opengtd/openttd.cfg` (or in the `XDG_DATA_HOME` / `XDG_CONFIG_HOME`
folders when those are set). If `~/.opengtd` exists, it is used instead.

## Starting a scenario from the command line

Every platform also accepts the usual OpenTTD command line options. For example, to
start the tutorial directly on macOS:

    /Applications/OpenGTD.app/Contents/MacOS/opengtd -g /Applications/OpenGTD.app/Contents/Resources/scenario/opengtd_tutorial.scn

On Linux the scenarios are in `/usr/share/opengtd/scenario/`, on Windows in
`C:\Program Files\OpenGTD\scenario\`.

## Building the installers

You need the dependencies listed in [COMPILING.md](./COMPILING.md), plus CMake and
Ninja. Then, from the source folder, run:

    tools/package.sh

This configures a Release build in `build-release/`, puts the OpenGFX, OpenSFX and
OpenMSX base sets in `build-release/baseset/` (copied from `build/baseset/` when
present, otherwise downloaded with `tools/fetch_basesets.sh`, also available under its
old name `tools/fetch_opengfx.sh`), builds the game and runs CPack for the
current platform. It prints the files it made, which are in `build-release/bundles/`:

- **macOS:** `opengtd-<version>-macos-<arch>.dmg`. Libraries from MacPorts or Homebrew are
  copied into the app bundle, and the bundle is signed ad-hoc. The bundled libraries
  keep the minimum macOS version they were built for, so a DMG built against MacPorts
  or Homebrew usually runs only on the macOS version of the build machine (and newer);
  the release workflow builds them with vcpkg for macOS 10.15 and newer. To sign with a
  Developer ID, add `-DCPACK_BUNDLE_APPLE_CERT_APP="Developer ID Application: ..."`.
- **Linux:** a `.deb` on Debian/Ubuntu, an `.rpm` on Fedora/RHEL, and a `.tar.xz` on other
  distributions. `rpmbuild` or `dpkg-dev` must be installed. For the portable archive
  with bundled libraries, run
  `tools/package.sh build-generic -DOPTION_PACKAGE_DEPENDENCIES=ON`.
- **Windows:** a `.zip` and an NSIS `.exe` installer. Run the script from Git Bash inside a
  Visual Studio developer prompt, with NSIS installed and vcpkg:
  `tools/package.sh build-release -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static`.

Extra arguments after the build folder are passed to CMake.

Packaging fails with "the base set ... is missing" if `baseset/opengfx-8.0.tar`,
`baseset/opensfx-1.0.3.tar` or the folder `baseset/openmsx-0.4.2/` is not in the build
folder (OpenMSX is unpacked, because the game does not look for music inside tar files): a package without OpenGFX would not start, and one without
OpenSFX/OpenMSX would be silent. Run `tools/fetch_basesets.sh <build folder>` to get them
(the downloads are checked against pinned SHA-256 sums).

The same steps run on GitHub Actions in `.github/workflows/opengtd-release.yml`. You
can start that workflow by hand (**Actions > OpenGTD Release > Run workflow**), or by
pushing a tag. It runs the tests and stores the packages as workflow artifacts only;
it does not publish anything.
