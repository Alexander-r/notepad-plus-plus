# Libraries that XML Tools is built with

These are used when the system has no libxml2 or no libxslt, as usual on Windows, or with `-DNPP_BUNDLED_LIBXML2=ON`. It is
always both or neither, as libxslt uses libxml2. They become part of the plugin, so there is nothing more to install.

| Folder | What | License |
|---|---|---|
| `libxml2/` | [libxml2](https://gitlab.gnome.org/GNOME/libxml2) 2.15.4, from `libxml2-2.15.4.tar.xz` (SHA-256 `98087fd181d9070724f3fbc65c7377db03038eb92bd882374daff44940138821`) | MIT, in `Copyright` |
| `libxslt/` | [libxslt](https://gitlab.gnome.org/GNOME/libxslt) 1.1.45 with libexslt, from `libxslt-1.1.45.tar.xz` (SHA-256 `9acfe68419c4d06a45c550321b3212762d92f41465062ca4ea19e632ee5d216e`) | MIT, in `Copyright` |

The files are unchanged, and are those that the libraries' own CMake files need. The programs, tests, documentation and
bindings are left out. On Windows libxml2 gets the win-iconv of DSpellCheck, for documents in other encodings than Unicode
and Western European.

`CMakeLists.txt` sets the libraries' options, `system/` looks for those of the system, and `cmake/` has win-iconv for
libxml2.

## Updating

libxml2 parses files from anywhere and gets security fixes several times a year. A distribution takes care of its own copy,
but this one has to be updated here. The releases are at <https://download.gnome.org/sources/libxml2/> and
<https://download.gnome.org/sources/libxslt/>, with a `.sha256sum` file for each.

1. Replace the files here with the same ones of the new release. CMake names any new file that is missing.
2. Change the versions and checksums above.
3. Configure with `-DNPP_BUNDLED_LIBXML2=ON` and run `ctest -R "xmlToolsUnit|textPlugins"`.
