# Translations

User-facing strings in `src/*.cpp` are English source messages wrapped in
wxWidgets' `_()` translation macro. Translation catalogs use GNU gettext PO
files named by locale, such as `zh_CN.po` or `fr_FR.po`.

To refresh the message template and a locale catalog (requires gettext tools):

```sh
xgettext --language=C++ --keyword=_ --from-code=UTF-8 \
  --output=locale/another-simple-editor.pot src/*.cpp
msgmerge --update locale/zh_CN.po locale/another-simple-editor.pot
```

Add another `<locale>.po` file beside `zh_CN.po`. The build compiles each catalog
with `msgfmt` when it is installed, or with `tools/po_to_mo.py` (Python 3)
otherwise. The resulting catalog name is `another-simple-editor.mo`; the
application loads it for the system locale. If a catalog is missing, the English
source message is shown.
