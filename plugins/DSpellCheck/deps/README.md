# Libraries that DSpellCheck is built with

`Catch`, `json`, `lsignal`, `aspell` (only its header) and `npp_extra` are those of the original.

| Folder | What | When it is used |
|---|---|---|
| `hunspell/` | [Hunspell](https://github.com/hunspell/hunspell) 1.7.6, the files of `src/hunspell` in the release's `hunspell-1.7.6.tar.gz` (SHA-256 `9c650ace31d4d8cc1da925a9507c3de1d50f1a54857af2f72429f517d5d53467`), GPL 2+, LGPL 2.1+ or MPL 1.1 | When the system has no Hunspell, as usual on Windows, or with `-DNPP_BUNDLED_HUNSPELL=ON` |
| `win-iconv/` | [win-iconv](https://github.com/win-iconv/win-iconv) 0.0.11 at `70a279dcfe6318bbe63e019e33b3230b55c19762`, public domain | Always on Windows, which has no iconv. Elsewhere it is the system's |

Both are unchanged. To update them, copy the same files from a new release.
