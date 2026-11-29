# Fonts

Release files, checked in as they were published (neither project's repository holds the built
fonts). They are built into `fnv_physics.dll` as resources (`src/resources.rc`) and drawn by
the menu (DESIGN.md §7). Decision: `docs/decisions.md`, 2026-11-29.

| Folder | What | Version | Licence | Source archive | Archive SHA-256 |
| --- | --- | --- | --- | --- | --- |
| `inter/` | Inter Regular and SemiBold (static TTF, from `extras/ttf/`) | 4.1 | SIL Open Font License 1.1 (`inter/LICENSE.txt`) | https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip | `9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e` |
| `lucide/` | Lucide icon font and its codepoint table | 1.83.0 | ISC; icons derived from Feather under MIT (`lucide/LICENSE`, from the repository at tag `1.83.0`) | https://github.com/lucide-icons/lucide/releases/download/1.83.0/lucide-font-1.83.0.zip | `0140d598fd04bbfb1d3c0b06263c2c66694e699a075ac9a5b0f16d0064aed2f9` |

File SHA-256:

```
40d692fce188e4471e2b3cba937be967878f631ad3ebbbdcd587687c7ebe0c82  inter/Inter-Regular.ttf
78a843fade9d4612a5567302fb595b56976eb5fcebf4fea5a5912d638bafcde3  inter/Inter-SemiBold.ttf
c5eb650c80c50b5e41c2616b569a8e0b3fe60d6d0ec76dae000c21334b15ead0  lucide/lucide.ttf
```

The icon codepoints the menu uses are named in `src/icons.h`, copied from
`lucide/codepoints.json` of this version. Updating Lucide means checking those codepoints again.
Inter has private-use glyphs of its own over Lucide's range; the menu excludes that range from
Inter (`src/overlay.cpp`).
