# Another Simple Editor

A lightweight wxWidgets text editor with open, save, and save-as support.

## Build

Requires xmake, wxWidgets 3.2 or newer (including the STC component), and
Oniguruma. On Linux, the GTK development packages are needed as well.

```sh
xmake f -y            # configure; add -m debug for a debug build
xmake                 # build the editor
xmake run another-simple-editor
```

The executable is named `another-simple-editor` and is written to
`build/<platform>/<arch>/<mode>/` by default.

```sh
xmake check           # build and run the test suite
```

On a headless machine, run the tests under Xvfb, for example
`xvfb-run -a xmake check`. The GTK tests use synthetic input and select the X11
backend explicitly.

## Localization

All user-facing strings use wxWidgets' gettext translation API. The app selects
the catalog for the system locale and falls back to the English source strings
when no translation is installed. Translation catalogs are optional; when
`msgfmt` is available, the build compiles `locale/*.po` next to the executable
and `xmake install` places them under `share/locale`.

See [locale/README.md](locale/README.md) for updating and adding translations.

## Platform notes

- Drag-to-reorder font fallback has only been tested on Linux with GTK. Windows and macOS behavior has not been tested.

## Known issues

- On Wayland, after entering text with an input method, opening the Settings menu can emit `Gdk-WARNING: Tried to map a popup with a non-top most parent`. The warning occurs while GTK maps the menu; the Wayland trace shows another small popup still active at that time. Its exact relationship to the input method has not been confirmed.
