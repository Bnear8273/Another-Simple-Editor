# Another Simple Editor

A lightweight wxWidgets text editor with open, save, and save-as support.

## Build

Requires xmake, wxWidgets 3.2 or newer (including the STC component), and
Oniguruma. On Linux, the GTK development packages are needed as well.

On Windows, use wxWidgets **3.3 or newer** with MSVC: following the system dark
appearance needs the dark mode support added in wxWidgets 3.3. The build links
the MSVC runtime statically, so the executable does not require the VC++
redistributable.

```sh
xmake f -y            # configure; add -m debug for a debug build
xmake                 # build the editor
xmake run another-simple-editor
```

On Windows, wxWidgets is located through `--wx_sdk` or the `WXWIN` environment
variable and must be a static build with the STC component; Oniguruma is built
from `vendor/oniguruma`.

```sh
xmake f -y --toolchain=msvc -a x64 --wx_sdk=C:/wxWidgets-3.3.4
xmake
```

The executable is named `another-simple-editor` and is written to
`build/<platform>/<arch>/<mode>/` by default.

```sh
xmake check           # build and run the test suite
```

On a headless machine, run the tests under Xvfb, for example
`xvfb-run -a xmake check`. The GTK tests use synthetic input and select the X11
backend explicitly.

### Runtime notes

- Unexpected failures are appended to `another-simple-editor.log` next to the
  executable instead of opening a modal dialog.
- When the system temporary directory is not writable, completion and build
  artifacts fall back to a `tmp` directory next to the executable.
- Settings are stored through `wxConfig`, which uses the registry on Windows. In a
  restricted environment where the registry is not writable, changes are not saved
  and the log contains a single warning.

### Windowless self-test

`another-simple-editor --self-test [--report FILE]` builds the main window without
showing it, writes a short pass/fail report, and exits with status 0 on success.
It is useful to check that the application starts on a machine where no window may
be opened.

## Localization

All user-facing strings use wxWidgets' gettext translation API. The app selects
the catalog for the system locale and falls back to the English source strings
when no translation is installed. Translation catalogs are optional: the build
compiles `locale/*.po` next to the executable with `msgfmt`, or with the bundled
`tools/po_to_mo.py` (Python 3) when `msgfmt` is unavailable. `xmake install`
places the catalogs under `share/locale`.

See [locale/README.md](locale/README.md) for updating and adding translations.

## Platform notes

- Ordered font fallback is implemented only for GTK; the Windows and macOS builds use the single configured face.

## Known issues

- On Wayland, after entering text with an input method, opening the Settings menu can emit `Gdk-WARNING: Tried to map a popup with a non-top most parent`. The warning occurs while GTK maps the menu; the Wayland trace shows another small popup still active at that time. Its exact relationship to the input method has not been confirmed.
