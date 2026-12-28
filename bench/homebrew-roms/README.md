<!-- SPDX-License-Identifier: MIT -->
# Homebrew benchmark ROMs

`bench/homebrew.fbench` (the benchmark's quick check) runs 14 openly
licensed homebrew ROMs. They are not committed and are not on the Frog2000
card. `README-bench.txt` ("Where the games go") says where they go on the
card: `/rom/<system>/`.

| File | What |
|---|---|
| `SHA256SUMS` | The expected checksum of each ROM, as `<system>/<file>` paths (`gb/`, `gbc/`, `gba/`, `nes/`, `snes/`, `genesis/`). |
| `LICENSES.txt` | Author, licence and source URL of each ROM. |

`tools/fetch.sh --tests` gets all of them into `build/roms/<system>/`. It takes the address of each
from `tools/pr-roms.tsv`, by its checksum, so a new game needs a line there too
(`tools/fetch.sh --check` says if one is missing).

Check a ROM directory laid out by system:

    cd /path/to/roms && sha256sum -c bench/homebrew-roms/SHA256SUMS
