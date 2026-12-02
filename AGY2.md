# Chimera Deep Parity Inventory (`agy/parity2`)

Branch: `agy/parity2` from `main` (`1163aa9`, 363/363 selftests).
Source of truth: PhotoCraft (`D:\cc\_src\photocraft\crates\*`), compared module-by-module against Chimera (`cpp\src\*`).

**Scope:** Features still missing in Chimera **beyond** menu wiring: Brush Engine & Brush Settings panel, interactive Liquify workspace, Camera Raw workspace & RAW decoding, file formats & save options, interactive filter/adjustment dialogs, Timeline & Video layers, Actions/Batch/Droplets, Preferences pages, and entire PhotoCraft crates without a Chimera counterpart.

**Owned by Claude (explicitly skipped here):**
- Layer effects / layer styles, group styles (`GFX1`), Blend If, the gradient editor, Smart Filters, bevels, Contour Editor, Scale Effects, and the Styles panel.

**Project format note:** Any new `.chimera` project sections must be placed **after `ICC1`**, each optional (Claude's `GFX1` sits between `FIN1` and `ABX1`).

---

## 1. Brush Engine & Brush Settings Panel (Priority 1 — Biggest User-Facing Gap)

**Current state in Chimera:**
- `ops.cpp` `strokeTo()` only uses `size`, `hardness`, `opacity`, `rgb`, `erase` with a fixed round tip and fixed spacing.
- `app.cpp` (`gCurBrushSettings` in the Brush Settings window) exposes sliders for `spacing`, `angle`, `roundness`, `sizeJitter`, `scatter`, `opacityJitter`, and `smoothing`, **none of which are wired into `strokeTo()`**.
- Only 8 hardcoded minimal brush presets exist in `panels_window.cpp`.

**Missing from PhotoCraft (`crates/paint/src/*`, `crates/ui-egui/src/panels/brush_*.rs`, `crates/psd/src/abr.rs`):**
1. **Brush Tip Shape** (`brush.rs`, `render.rs`, `tile.rs`, `mip_cache.rs`):
   - Size (0.5..5000 px), Hardness, Spacing (with Spacing on/off speed-spacing mode), Angle (-180..180°), Roundness (1..100%), Flip X / Flip Y, Aliased (Pencil), Square tip (Eraser Block mode).
   - Sampled grayscale bitmap tips (`TipShape::Sampled`) with mip-mapped resampling (`mip_cache.rs`) and `Edit > Define Brush Preset` wired to real bitmap tips.
   - Photoshop `.abr` brush file import (`crates/psd/src/abr.rs`, `crates/io/src/abr_map.rs`).
2. **Core Stroke Pipeline & Blending** (`dynamics.rs`, `render.rs`, `curve.rs`, `rng.rs`):
   - Flow (per-dab coverage) vs Opacity (stroke coverage ceiling).
   - Brush Blend Mode (`Normal`, `Multiply`, `Screen`, `Overlay`, `Behind`, `Clear`, etc.).
   - Deterministic stroke RNG (`rng.rs`) for repeatable jitter & replay.
   - `Control` sources: `Off`, `Fade` (over N steps), `PenPressure`, `PenTilt`, `StylusWheel`, `Rotation`, `InitialDirection`, `Direction` + per-dynamic `ResponseCurve` (`curve.rs`).
3. **All 12 Photoshop Brush Dynamics & Modifier Sections** (`brush.rs`, `dynamics.rs`, `procedural.rs`, `pattern_cache.rs`):
   - **Shape Dynamics:** Size Jitter/Control/Min Diameter/Tilt Scale, Angle Jitter/Control, Roundness Jitter/Control/Min Roundness, Flip X/Y Jitter, Brush Projection.
   - **Scattering:** Scatter amount (0..1000%), Both Axes, Count (1..16), Count Jitter/Control.
   - **Texture:** Procedural patterns (`Noise`, `Canvas`, `Paper`, `Dots`) or bitmap tiles, Invert, Scale, Brightness, Contrast, Texture Each Tip, Mode (10 `MaskMode`s: Multiply, Subtract, Darken, Overlay, Color Dodge, Color Burn, Linear Burn, Hard Mix, Linear Height, Height), Depth & Depth Jitter/Control.
   - **Dual Brush:** Secondary tip (Round or Sampled), Size (scales proportionally with primary via `resize_with_dual_brush`), Hardness, Roundness, Angle, Spacing, Scatter, Both Axes, Count, Flip, combined via `MaskMode`.
   - **Color Dynamics:** Apply Per Tip toggle, Foreground/Background Jitter/Control, Hue/Saturation/Brightness Jitter, Purity (-100..100%).
   - **Transfer:** Opacity Jitter/Control, Flow Jitter/Control, Mixer Wetness/Mix Jitter.
   - **Brush Pose:** Override Tilt X/Y, Rotation, Pressure fixed values.
   - **Toggle sections:** Noise (soft-edge grain), Wet Edges (watercolour rim darkening), Build-up / Airbrush (time-based dabs at `build_up_rate` dabs/sec), Smoothing (Exponential / Pulled String Mode / Stroke Catch-Up / Catch-Up On Stroke End / Adjust for Zoom), Protect Texture.
   - **Section Locks (`SectionLocks`)** & **`PresetCaptures`** (Capture Brush Size, Include Tool Settings, Include Color).
4. **Painting Symmetry** (`crates/paint/src/symmetry.rs`):
   - Vertical, Horizontal, Dual Axis, Diagonal axes with draggable center, rotation, and canvas axis overlay.
5. **Brush Settings Panel (F5) & Brushes Panel** (`panels/brush_panel.rs`, `brush_sections.rs`, `brush_preview.rs`, `brushes_tab.rs`, `tools/brush_picker.rs`, `tools/brush_resize.rs`, `tools/brush_cursor.rs`):
   - Photoshop-layout 2-column Brush Settings panel: 13 sections with enable checkboxes + lock icons on the left, section controls on the right, and a **live stroke preview strip** rendered by the real brush engine at the bottom.
   - Collapsible brush preset folders, search bar, List/Grid views, tip thumbnail + stroke preview, scale slider, New Brush Preset dialog.
   - On-canvas **Alt+Right-Drag HUD brush resize/hardness**, real tip-contour cursor outline, and Shift-click straight-line / Shift-drag axis-locked strokes.
   - Built-in brush library (`crates/paint/src/presets.rs`).
6. **Retouching Brush Fidelity** (`crates/paint/src/mixer.rs`, `bg_erase.rs`, `replace.rs`, `retouch.rs`):
   - Mixer Brush wet reservoir pick-up/load/mix/clean-after-stroke & sample-all-layers (`mixer.rs`).
   - Background Eraser colour decontamination, Find Edges, graded alpha, protect foreground (`bg_erase.rs`).
   - Color Replacement Lab/anti-aliased sampling (`replace.rs`).

---

## 2. Liquify Interactive Workspace (Priority 2)

**Current state in Chimera:**
- `filter_liquify.cpp` already ports the core displacement grid math (`FxLiquifyField`, Catmull-Rom upsampling, premultiplied bicubic resampling, all 15 tool IDs).
- **However, the UI (`drawLiquifyDialogUI`) is a tiny 260×220 blank dark-grey scratch pad inside the generic filter popup** — no image is drawn on it, making interactive warping unusable.

**Missing from PhotoCraft (`crates/ui-egui/src/dialogs/liquify_ui.rs`, `crates/algo/src/liquify.rs`):**
1. **Full-Window Modal Liquify Workspace:**
   - Left vertical tool strip with all 10 interactive tools + keyboard shortcuts: Forward Warp (`W`), Reconstruct (`R`), Smooth (`E`), Twirl Clockwise (`C`, Alt = Counterclockwise), Pucker (`S`), Bloat (`B`), Push Left (`O`), Freeze Mask (`F`), Thaw Mask (`D`), Freeze Lasso (`L`), plus Hand (`H` / Space) & Zoom (`Z`).
   - Large central interactive canvas displaying the live-warped image with pan/zoom, live brush-size circle cursor, `[`/`]` brush size hotkeys, and **fast partial-dirty proxy rendering (`ProxyImage`)** so strokes update at 60 fps.
   - Live provisional dab feedback during Forward Warp / Push Left drags and time-driven stationary tool ticks while holding the mouse still (`MAX_LIVE_MS`).
2. **Overlays & View Options (Right Properties Panel):**
   - **Freeze Mask Overlay:** Red tinted overlay (`show_mask`) painted live by Freeze/Thaw/Lasso tools, plus Mask Options (Mask All, Mask None, Invert All).
   - **Warp Mesh Overlay:** Deformed grid lines (`show_mesh`) in Small / Medium / Large density (`mesh_size`).
   - **Show Backdrop:** Composite other layers or All Layers with `In Front`, `Behind`, or `Blend` mode and Opacity slider (`BackdropMode`).
3. **Workspace History & Persistence:**
   - Dedicated Undo (`Ctrl+Z`) and Redo (`Ctrl+Shift+Z`, up to 100 steps) stack inside Liquify without closing the dialog, plus Restore All and Reconstruct slider/button.
   - Remembered brush settings across sessions.

---

## 3. File Formats & Save/Export Options (Priority 3)

**Current state in Chimera:**
- Read+Write: PNG (`stb`), JPEG (`stb`), BMP (`stb`), TGA, TIFF (+ PSD layers), PSD/PSB, OpenEXR (+ multi-part EXR), Radiance HDR, Netpbm PNM/PAM/PFM, DDS (None/BC1-3/mipmaps), QOI, `.chimera`.
- Read-only: PCX, GIF (single-frame via `stb`).
- Write-only: ICO, raster PDF (artboards only), `.ai` paths.
- `Export As` only exposes JPG quality and scale; PNG/JPG/TIFF/EXR/DDS format-specific options and metadata (ICC/EXIF/XMP/DPI) are missing.

**Missing from PhotoCraft (`crates/codecs/src/*`, `crates/io/src/*`, `crates/affinity/src/*`, `crates/ui-egui/src/dialogs/*_options_ui.rs`):**
1. **Modern Web & Vector Formats (High User Value):**
   - **WebP (`.webp`)** (`codecs/webp.rs`, `codecs/vp8.rs` + submodules): decode (VP8 lossy, VP8L lossless, alpha, animated frames) and encode (lossless VP8L + lossy VP8 with quality 0..100, alpha, ICC/EXIF/XMP).
   - **GIF encode & animated GIF (`.gif`)** (`codecs/gif_frames.rs`, `codecs/gif_palette.rs`): LZW GIF encoder (still & multi-frame animated GIF with per-frame delay, disposal, transparency, palette quantization + Floyd-Steinberg dither) + multi-frame GIF import into Timeline/layers.
   - **SVG (`.svg`)** (`crates/io/src/svg.rs`, `svg/limits.rs`): SVG vector import (paths, shapes, transforms, fills/strokes, text) and SVG export (vector shape layers, text layers, embedded rasters).
   - **AVIF (`.avif`)** (`codecs/via_image.rs`): AVIF encode/decode with quality & speed options.
   - **JPEG XL (`.jxl`)** (`codecs/jxl.rs`): lossless JXL encode (and decode if library/pure implementation provided).
   - **HEIF / HEIC (`.heic`/`.heif`)** (`codecs/heif.rs`): iPhone/macOS HEIC photo decode.
   - **ICO read** (decode multi-size `.ico` BMP/PNG entries; currently write-only).
   - **PDF import & editable PDF export** (`io/pdf_import.rs`, `pdf_editable.rs`, `pdf/{selection,shapes,text}.rs`).
2. **Format-Specific Save Options Dialogs & Metadata** (`codecs/options.rs`, `cicp.rs`, `exif_color.rs`, `orientation.rs`, `resolution.rs`, `dialogs/{jpeg,tiff,dds,targa}_options_ui.rs`, `export_dialog.rs`):
   - **JPEG Options:** Quality (1..100), Format (`Baseline`, `Baseline Optimized`, `Progressive`), Chroma Subsampling (`4:2:0` vs `4:4:4`), Embed ICC Profile, Embed EXIF/XMP/DPI.
   - **PNG Options:** Compression effort (`None`/`Fast`/`Default`/`Best`), Interlace (`None`/`Adam7`), Embed ICC (`iCCP`), EXIF (`eXIf`), XMP (`iTXt`), DPI (`pHYs`), Stereo (`sTER`).
   - **TIFF Options UI:** Compression (`None`/`LZW`/`Deflate`/`PackBits`), Byte Order (`IBM PC`/`Macintosh`), Save Image Pyramid (`tiff_pyramid`), BigTIFF (`tiff_bigtiff`), Save Layers vs Flattened, Embed ICC/EXIF/XMP/DPI.
   - **EXR Options UI:** Compression (`None`/`RLE`/`ZIPS`/`ZIP16`/`PIZ`), Bit Depth (`16-bit Half`/`32-bit Float`).
   - **DDS Options UI:** Compression (`None`/`BC1`/`BC2`/`BC3`), Generate Mipmaps.
   - **EXIF Orientation auto-rotation on open** (`orientation.rs`) & **CICP color-space reading** (`cicp.rs`).
   - **Save for Web (Legacy) parity:** GIF output, 2-Up / 4-Up side-by-side preview, interactive color table editor, live byte size & download speed readout.
3. **Layered Third-Party & Specialty Formats:**
   - **Layered import/export:** GIMP **XCF** (`io/xcf.rs`), OpenRaster **ORA** (`io/ora.rs`), Krita **KRA** (`io/kra.rs`), Paint.NET **PDN** (`io/pdn.rs`), Affinity **`.afphoto`/`.afdesign`/`.afpub`** (`crates/affinity/*`), PhotoCraft **`.pcraft`** (`crates/format/*`).
   - **Specialty raster codecs:** **DPX** & **Cineon** (8/10/12/16-bit film, `codecs/dpx.rs`), **FITS** (astronomy, `codecs/fits.rs`), **XPM** (read, `codecs/xpm.rs`), **DICOM** (medical read, `codecs/dicom.rs`), **Amiga IFF/ILBM** (`codecs/iff.rs`), **Deep EXR** (`codecs/deep_exr.rs`) & **EXR Cryptomatte ID mattes** (`codecs/exr_cryptomatte.rs`).
4. **Adobe Preset File Formats** (`crates/psd/src/`):
   - `.abr` (Brushes), `.aco` (Swatches), `.ase` (Adobe Swatch Exchange), `.act` (Color Tables), `.atn` (Actions), `.csh` (Custom Shapes), `.grd` (Gradients), `.pat` (Patterns).

---

## 4. Camera Raw Workspace, XMP Sidecars & Camera RAW Decoding (Priority 4)

**Current state in Chimera:**
- `filter_camera_raw.cpp` already ports the 9-stage float develop pipeline (Basic, Tone Curve, Color Mixer HSL, Color Grading, Detail, Effects, Calibration, Auto Tone).
- **However**, it runs inside a small generic filter popup without a dedicated workspace, histogram, split preview, interactive color wheels, detail loupe, `.xmp` settings I/O, or actual RAW file decoding.

**Missing from PhotoCraft (`crates/ui-egui/src/dialogs/camera_raw_*.rs`, `crates/io/src/camera_raw_xmp.rs`, `crates/raw/src/*`):**
1. **Full-Window Camera Raw Workspace** (`camera_raw_ui.rs`, `camera_raw_preview_ui.rs`, `camera_raw_detail_ui.rs`, `camera_raw_scope_ui.rs`):
   - Large zoomable/pannable preview canvas on the left with Before/After toggle (`\`) & split-screen comparison, shadow/highlight clipping warning overlay (`U`/`O`), and live Color Samplers (RGB/Lab readouts).
   - Live before/after **RGB Histogram** at top of right panel with hoverable tonal zones (Blacks/Shadows/Exposure/Highlights/Whites) and clipping indicators.
   - **Interactive 2D Color Grading Wheels** (Shadows, Midtones, Highlights, Global) instead of raw numeric Hue/Sat/Lum sliders.
   - **1:1 Detail Loupe** for Sharpening & Noise Reduction inspection (`camera_raw_detail_ui.rs`).
   - **Internal Undo/Redo** (`Ctrl+Z` / `Ctrl+Shift+Z`) inside the dialog and Reset per section.
   - **Camera Raw `.xmp` Save Settings / Load Settings & sidecar support** (`crates/io/src/camera_raw_xmp.rs`, `camera_raw_ui/sidecar.rs`).
   - Built-in develop presets & user presets.
2. **Camera RAW Decoder (`crates/raw` — 25+ modules, zero Chimera counterpart):**
   - Decoding camera RAW formats: **DNG** (uncompressed, LJ92 Lossless JPEG, linear, opcodes), **Canon CR2 / CR3 / sRAW**, **Nikon NEF / compressed NEF**, **Sony ARW**, **Fujifilm RAF / compressed RAF**, **Olympus ORF**, **Panasonic RW2**, **Hasselblad 3FR/FFF**, **TIFF/EP**.
   - CFA **Demosaicing** (AHD / Malvar-He-Cutler / Bilinear, Bayer & X-Trans), camera color matrices (`cameras.rs`), white balance & camera tone curves/looks (`tone.rs`, `look.rs`), open-time Camera Raw dialog (`Target::OpenRaw`) + Filmstrip for batch RAW opening.

---

## 5. Interactive Dialog Options Inside Existing Filters & Adjustments (Priority 5)

**Current state in Chimera:**
- Most filters and adjustments have their core pixel algorithms implemented, but their dialogs are plain slider lists inside a small popup rather than PhotoCraft's interactive on-canvas workspaces and rich adjustment widgets.

**Missing from PhotoCraft (`crates/ui-egui/src/dialogs/*`):**
1. **Interactive Filter Workspaces:**
   - **Blur Gallery on-canvas pins** (`blur_pins.rs`): Field Blur draggable pins + rotary blur rings, Iris Blur superellipse handles + feather dots + corner roundness handle, Spin Blur ellipse + angle ring, Tilt-Shift draggable sharp/transition lines + rotation handles.
   - **Filter Gallery full-window workspace** (`gallery_ui.rs`): large zoomable preview, category folders with visual thumbnails, and **stackable multi-effect layer list** (add, delete, reorder, toggle visibility).
   - **Content-Aware Fill full-window workspace** (`caf_ui.rs`): Sampling Brush (green 50% overlay, Auto/Rectangular/Custom modes, Alt reverses), Fill Area Lasso (New/Add/Sub/Intersect, Expand/Contract), side-by-side Preview pane, Apply + OK + internal Undo.
   - **Vanishing Point on-canvas workspace** (`vp_ui.rs`): Create Plane (`C`, 4-point grid with blue/yellow/red perspective validity feedback), Edit Plane (`V`, corner/edge drag + Ctrl-drag perpendicular plane tear-off), Stamp (`S`, perspective-correct clone), Paste-in-Perspective.
   - **Adaptive Wide Angle workspace** (`wide_angle_ui.rs`): draw Straight Line / Polygon / Horizontal / Vertical / Arbitrary constraint lines directly over the image to straighten fisheye/wide lenses.
   - **Select and Mask full-window workspace** (`select_mask_ui.rs`): left tool strip (Quick Selection `W`, Refine Edge Brush `R`, Brush `B`, Object Selection `W`, Lasso `L`, Hand `H`, Zoom `Z`), view modes (`O M V A T K Y`, `F` cycles, `X` original), Show Edge (`J`), Show Original (`P`), Real-Time Refinement, Output Settings.
   - **Color Range dialog parity** (`color_range_ui.rs`): Sampled Colors + 6 hue families + Highlights/Midtones/Shadows (with tonal Range sliders) + Out of Gamut, Localized Color Clusters + Range, 3 eyedroppers (Sample/Add/Subtract) clickable on preview or canvas, Selection vs Image preview toggle.
   - **Shared Filter Dialog UX** (`filter_dialog.rs`, `filter_preview_ui.rs`, `dialog_alt_reset.rs`): zoomable preview pane inside dialogs, background worker preview for heavy filters, Alt-to-Reset Cancel button, double-click slider to reset to default.
2. **Adjustment Dialog Controls** (`dialogs/adjust_editors/*`, `color_picker_ui.rs`):
   - **Levels:** Black/Gray/White eyedroppers, Auto Options, live per-channel histogram, Alt-drag clipping preview.
   - **Curves:** Presets dropdown, Pencil freehand curve mode, on-image Targeted Adjustment Tool (TAT), Black/Gray/White eyedroppers, live histogram backdrop, Auto Options.
   - **Hue/Saturation:** Interactive dual-rainbow hue-range zone bar with 4 draggable feather/range handles for each of the 6 color bands, eyedroppers (`+`/`-`), on-image TAT, Dynamic Color Sliders tracks.
   - **Color Picker (`color_picker_ui.rs`):** Full Photoshop Color Picker with H/S/B/R/G/B radio modes switching the 2D field & 1D bar, Lab & CMYK numeric inputs, Out-of-Gamut warning triangle + nearest-gamut snap, Only Web Colors checkbox, Old vs New comparison swatch.
   - **New Document Dialog (`new_doc_ui.rs`):** Categorized presets (Photo, Print, Art & Illustration, Web, Mobile, Film & Video), Color Mode, Bit Depth, Color Profile, Background Contents, Artboards checkbox.

---

## 6. Timeline / Animation & Video Layers (Priority 6)

**Current state in Chimera:**
- `panels_window.h` only stores `TimelineFrame { name, delaySec, layerVisible }` — a simple layer-visibility snapshot list not persisted in `.chimera` or PSD.

**Missing from PhotoCraft (`crates/doc/src/video.rs`, `crates/engine/src/cmd/{timeline_cmds,video_cmds}.rs`, `crates/ui-egui/src/panels/timeline_ui.rs`, `crates/psd/src/animation.rs`):**
1. **Document Timeline (`Timeline`):** `fps`, `duration`, `current` playhead, `work_start`/`work_end` work area, real-time playback/scrubbing, project persistence.
2. **Video Layers (`VideoData` / `VideoSource`):**
   - Multi-frame raster layer stack with separate immutable `original_frames` and painted frames (`show_altered`).
   - All 15 `Layer > Video Layers` & `File` commands: New Blank Video Layer, New Video Layer from File / Image Sequence, Insert Blank Frame, Duplicate Frame, Delete Frame, Restore Frame, Restore All Frames, Show Altered Video, Rasterize Video, Replace Footage, Interpret Footage, Reload Frame, Video Frames to Layers, Render Video (image sequence / animated GIF / animated WebP).
3. **Timeline UI & Animation Formats:**
   - Scrubbable frame ruler, layer duration bars, onion skinning, animated GIF/WebP export, and PSD animation block (`MLst`/`AnFX`) round-trip (`crates/psd/src/animation.rs`).

---

## 7. Actions, Batch & Droplets (Priority 7)

**Current state in Chimera:**
- `panels_window.cpp` has `ActionItem` with 10 hardcoded zero-argument commands (`executeActionStep`) and no recording, no parameters, no `.atn`, no Batch, no Droplets.

**Missing from PhotoCraft (`crates/engine/src/actions_record.rs`, `cmd/{actions_cmds,actions_edit_cmds,atn_cmds}.rs`, `cmd/file_cmds/{batch_run,batch_naming}.rs`, `crates/psd/src/atn.rs`, `panels/actions.rs`):**
1. **Real Action Recorder & Player:**
   - Record arbitrary commands/filters/adjustments with full serialized parameters.
   - Single-history playback, Play from Selected Step, Step modal-dialog toggle, Insert Menu Item / Insert Stop, Record Again, Duplicate/Reorder steps, Button Mode.
2. **Photoshop `.atn` v12/v16 Binary Format** (`crates/psd/src/atn.rs`, `crates/engine/src/cmd/atn_cmds.rs`):
   - Import and export real Photoshop `.atn` action sets and map Photoshop Action Descriptors to Chimera commands.
3. **File > Automate > Batch... & Create Droplet...** (`batch_run.rs`, `batch_naming.rs`, `steps_droplet.rs`):
   - Batch source (Folder / Opened Files), Include Subfolders, Destination (None / Save & Close / Folder), Photoshop-style multi-token File Naming (Document Name, 1–4 digit serial, letters, dates, extension case, starting serial), Error handling (Stop vs Log to File), format-specific save options.
   - Create Droplet (generate standalone batch launcher script for an Action + Batch settings).

---

## 8. Preferences Pages & Workspace Customization (Priority 8)

**Current state in Chimera:**
- Only `Edit > Preferences > Type...` and `File > Export > Export Preferences...` exist (stored in ad-hoc `.txt` files).

**Missing from PhotoCraft (`crates/engine/src/prefs.rs`, `crates/ui-egui/src/prefs/*`):**
1. **Unified JSON Preferences Store & Tabbed 16-Page Preferences Dialog:**
   - `General`, `Interface` (Appearance Mode, Dark/Light themes, UI scale, Dynamic Color Sliders, Canvas border/color, Language), `Workspace`, `Tools` (Zoom with scroll wheel, Scrubby zoom, Overscroll, Shift for tool switch, Right-click paint mode, Spring-loaded shortcuts), `History Log`, `File Handling` (Autosave & Crash Recovery interval, Recent files cap, Maximize PSD compatibility), `Export`, `Performance` (History states cap, memory limit, cache levels), `Scratch Disks`, `Cursors` (Standard/Precise/Normal Tip/Full Size Tip + Crosshair), `Transparency & Gamut` (Checkerboard size/colors, Gamut warning color/opacity), `Units & Rulers` (px/in/cm/mm/pt/picas/%, default print/screen DPI), `Guides, Grid & Slices` (colors, styles, grid spacing/subdivisions), `Plug-Ins`, `Type`, `Camera Raw Defaults` (demosaic algorithm, color space, bit depth, open policy).
2. **Customization Dialogs:**
   - `Edit > Keyboard Shortcuts...` (interactive key capture, conflict detection, custom sets).
   - `Edit > Menus...` (hide/highlight menu items) & `Edit > Toolbar...` (customize tool strip grouping).
   - `History Options...` (Allow Non-Linear History) & **History Snapshots** (`snapshot_dialog.rs`).

---

## 9. Other PhotoCraft Crates & Systems Without a Chimera Counterpart

| PhotoCraft Crate / Module | What It Does | Chimera Status |
|---|---|---|
| `crates/tablet` (`windows.rs`, `wintab.rs`) | Native Windows Ink (`GetPointerPenInfo`) & WinTab pen pressure, tilt X/Y, barrel rotation, wheel, eraser tip | Missing (mouse-only, fixed `pressure = 1.0`) |
| `crates/raw` | Full RAW camera decoder (DNG, CR2/CR3, NEF, ARW, RAF, ORF, RW2, 3FR, demosaicing, opcodes, camera profiles) | Missing |
| `crates/affinity` | Affinity `.afphoto`/`.afdesign`/`.afpub` container & layer importer | Missing |
| `crates/algo/src/color_to_alpha.rs` | `Filter > Other > Color to Alpha` exact color-decontamination transparency | Missing |
| `crates/algo/src/nonlocal.rs` | Remove Tool texture-gradient-aware non-local PatchMatch inpainting | Missing (Chimera uses basic patch inpaint only) |
| `crates/algo/src/relight.rs` | Photographic Retinex Lambertian relighting filter | Missing |
| `crates/algo/src/faces.rs` | Offline YuNet CNN face & 5-landmark detector | Missing |
| `crates/algo/src/vectorscope.rs` | Vectorscope / Waveform / RGB Parade color scopes | Missing |
| `crates/algo/src/exif.rs` | EXIF 2.32 TIFF tag reader (camera/lens/ISO/aperture/shutter/focal length) | Missing |
| `crates/cms` (`clut.rs`, `gamut.rs`, `pipeline.rs`, `write.rs`) | Full ICC v2/v4 CLUT/CMYK/Lab pipelines, ICC writing, `View > Proof Colors` & `View > Gamut Warning` | Partial (matrix-shaper RGB only; no CLUT, no soft-proof/gamut overlay) |
| `crates/color` & `crates/raster` | Native 16-bit integer & 32-bit float HDR layers, CMYK/Lab/Grayscale/Indexed/Duotone/Multichannel pixel models, COW tile storage + scratch disk spilling | Missing (Chimera layers are 8-bit sRGB RGBA) |
| `crates/engine/src/snap.rs` & `snap_ui.rs` | Smart Guides & magnetic snapping (layers, artboards, guides, grid, canvas edges/centers + magenta alignment lines) | Missing |
| `crates/ipp` & `print_cmds.rs` | Network/local printing & Print Settings dialog (scale, position, margins, color management) | Missing |
| `crates/plugins` | Sandboxed WebAssembly plug-in host (`manifest.rs`, `runtime.rs`, `registry.rs`) | Missing |
| `crates/automation` | Headless MCP server & TCP JSON control protocol | Missing (Chimera has `--script` CLI hooks only) |
| `crates/format` (`autosave.rs`, `atomic.rs`) | `.pcraft` native format + periodic atomic autosave & crash recovery on relaunch | Missing |
| `crates/gpu` | GPU-accelerated wgpu compositing & Camera Raw compute shaders | Missing (Chimera composites on CPU + OpenGL textured quad) |
| `crates/text` (Parley/Skrifa) | OpenType GSUB/GPOS shaping, true `smcp`, variable font axes, BiDi/RTL & complex scripts | Partial (Chimera uses `stb_truetype`) |

---

## Implementation Order on `agy/parity2` (One Feature per Commit)

1. **Commit 1 (this file):** `AGY2.md` deep parity inventory.
2. **Commit 2 — PhotoCraft Brush Engine & Brush Settings Panel (`F5`):**
   - Port `crates/paint/src/{brush,curve,rng,procedural,dynamics,render,presets,symmetry}.rs` into `cpp/src/brush_engine.{h,cpp}` + Brush Settings panel (`F5`), Brushes panel with built-in presets & live stroke preview strip, Symmetry painting, sampled brush tips (`Define Brush Preset`), and `.abr` import (`crates/psd/src/abr.rs`).
   - Port PhotoCraft's brush/dynamics/symmetry/procedural/ABR unit tests into `--selftest` + `--script brush-engine` capture on `images/window.jpg`.
3. **Commit 3 — Full-Window Interactive Liquify Workspace:**
   - Port `crates/ui-egui/src/dialogs/liquify_ui.rs` (`ProxyImage`, 10-tool strip, Freeze Mask overlay, Mesh overlay Small/Medium/Large, Backdrop In Front/Behind/Blend, Zoom/Pan, live cursor, Undo/Redo stack, stationary tick & provisional dab) + tests + `--script liquify-workspace` capture on `images/window.jpg`.
4. **Commit 4 — WebP, Animated GIF, SVG & Format Save Options:**
   - Port WebP decode/encode (VP8L lossless + PhotoCraft's pure VP8 lossy `crates/codecs/src/codecs/vp8.rs`), GIF LZW multi-frame encode/decode (`gif_frames.rs`, `gif_palette.rs`), SVG import/export (`crates/io/src/svg.rs`), ICO read, EXIF orientation, plus JPEG/PNG/TIFF/EXR/DDS save options & metadata (`pHYs`/`iCCP`/EXIF/XMP) in `Export As` & `Save for Web`.
   - Port codec tests into `--selftest` + `--script formats-ext` capture.
5. **Commit 5 — Full-Window Camera Raw Workspace, Color Wheels, Histogram, Loupe & `.xmp`:**
   - Port `camera_raw_ui.rs` full-window workspace (live RGB histogram + clipping warnings, Before/After split & toggle, 2D Color Grading wheels, 1:1 detail loupe, color samplers, internal Undo/Redo) + `crates/io/src/camera_raw_xmp.rs` Save/Load `.xmp` settings + tests + `--script camera-raw-ui` capture on `images/window.jpg`.
6. **Next commits (continuing down priority list):**
   - Pen Tablet input (Windows Ink `GetPointerPenInfo`, `crates/tablet/src/windows.rs`)
   - Interactive Filter Workspaces (Blur Gallery pins, Filter Gallery 3-pane stack, Content-Aware Fill workspace, Select & Mask workspace, Color Range)
   - Camera RAW decoder (DNG / Bayer demosaic AHD/MHC/Bilinear, `crates/raw`)
   - Unified Preferences Dialog (all pages) + Smart Guides & Snapping
   - Timeline & Video Layers (`crates/doc/src/video.rs`, `timeline_cmds.rs`, `video_cmds.rs`)
   - Actions Recorder, `.atn` Import/Export, Batch & Droplets
   - Color to Alpha, Photographic Relight, Non-Local Remove Inpainting, Vectorscope & EXIF reader
