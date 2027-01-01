# OpenGTD logo and icons

Original artwork made for OpenGTD (a transmission pylon with conductors over an AC sine wave),
licensed GPLv2 like the rest of the project. It is not an OpenTTD logo.

- `opengtd_icon.svg`: source of the application icon (64 px and larger).
- `opengtd_icon_small.svg`: simplified source for 16-48 px.
- `opengtd_icon_512.png`, `opengtd_logo.png`: rendered icon and wordmark.

The platform icon files keep their upstream file names so the build and packaging scripts need no
change: `media/openttd.*.png|xpm|svg`, `media/openttd.32.bmp` (SDL window icon),
`os/macosx/openttd.icns`, `os/windows/openttd.ico`, and the installer images
`os/windows/nsis-*.bmp` and `os/macosx/splash.png` (DMG background).
SVGs were rendered with macOS Quick Look (qlmanage) and converted with ImageMagick.
