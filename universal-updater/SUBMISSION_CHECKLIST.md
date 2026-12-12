# Universal-Updater (Universal-DB) Submission Checklist

Follow these steps to publish **Old "New" HzMod** to Universal-Updater (`Universal-Team/db`):

## 1. Build the Verified Release Bundle Locally
```bash
./tools/build_release_bundle.sh
```
This builds and verifies:
- `build/release/v2.7.6/HzMod2026.cia`
- `build/release/v2.7.6/HzLoad2026.cia`
- `build/release/v2.7.6/HzLoad2026_HIMEM.cia`
- `build/release/v2.7.6/HorizonMac-Live-macOS-arm64.zip`
- `build/release/v2.7.6/icon_48x48.png`
- `build/release/v2.7.6/SHA256SUMS.txt`

## 2. Publish to GitHub (`VinceGuyMan/old-new-hzmod`)
1. Push this repository (with `LICENSE`, `CREDITS.md`, `README.md`, and `universal-updater/icon_48x48.png`) to [https://github.com/VinceGuyMan/old-new-hzmod](https://github.com/VinceGuyMan/old-new-hzmod).
2. Keep private console dumps, NAND files, or personal logs out of the repository (already excluded via `.gitignore`).
3. Create a GitHub Release tagged **`v2.7.6`** and upload all files from `build/release/v2.7.6/` as release assets.
   - Make sure the exact CIA filenames attached to the release are:
     - `HzMod2026.cia`
     - `HzLoad2026.cia`
     - `HzLoad2026_HIMEM.cia`

## 3. Verify `universal-updater/appinfo.json`
`universal-updater/appinfo.json` is pre-filled with `"github": "VinceGuyMan/old-new-hzmod"`, the raw icon URL, and `"llm_generation": "yes"`.

> [!IMPORTANT]
> Per `Universal-Team/db/CONTRIBUTING.md`: LLM-assisted homebrew apps are allowed when LLM usage is declared (`"llm_generation": "yes"`), **and the human author must write and submit the Universal-DB request or Pull Request description themselves** (AI-generated PR/issue descriptions are not permitted).

## 4. Submit to Universal-DB
Choose either option (written in your own words):
- **Option A (Recommended — Web Form):** Visit [https://db.universal-team.net/](https://db.universal-team.net/), click **Submit app request**, enter `https://github.com/VinceGuyMan/old-new-hzmod`, declare LLM assistance, and verify the generated entry lists all three `.cia` downloads (`HzMod2026.cia`, `HzLoad2026.cia`, `HzLoad2026_HIMEM.cia`).
- **Option B (Direct Pull Request):** Fork [https://github.com/Universal-Team/db](https://github.com/Universal-Team/db), add your finalized entry under `source/apps/` (following Universal-DB's current directory structure), and open a Pull Request written in your own words.

Once merged, Universal-DB automatically scrapes future tagged GitHub Releases so Universal-Updater users receive updates automatically.
