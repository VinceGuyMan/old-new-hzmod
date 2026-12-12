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

## 2. Publish to a Public GitHub Repository (`VinceGuyMan`)
1. Push this repository (with `LICENSE`, `CREDITS.md`, `README.md`, and `universal-updater/icon_48x48.png`) to GitHub under `VinceGuyMan/<GITHUB_REPO>`.
2. Keep private console dumps, NAND files, or personal logs out of the repository (already excluded via `.gitignore`).
3. Create a GitHub Release tagged **`v2.7.6`** and upload all files from `build/release/v2.7.6/` as release assets.
   - Make sure the exact CIA filenames attached to the release are:
     - `HzMod2026.cia`
     - `HzLoad2026.cia`
     - `HzLoad2026_HIMEM.cia`

## 3. Update `universal-updater/appinfo.json`
Replace `VinceGuyMan/<GITHUB_REPO>` in `universal-updater/appinfo.json` with your actual GitHub `owner/repo` slug.

## 4. Submit to Universal-DB
Choose either option:
- **Option A (Recommended — Web Form):** Visit [https://db.universal-team.net/](https://db.universal-team.net/), click **Submit app request**, enter your GitHub repo URL, and verify the generated entry lists all three `.cia` downloads (`HzMod2026.cia`, `HzLoad2026.cia`, `HzLoad2026_HIMEM.cia`).
- **Option B (Direct Pull Request):** Fork [https://github.com/Universal-Team/db](https://github.com/Universal-Team/db), add your finalized `appinfo.json` entry under `source/apps/` (following Universal-DB's current directory structure), and open a Pull Request.

Once merged, Universal-DB automatically scrapes future tagged GitHub Releases so Universal-Updater users receive updates automatically.
