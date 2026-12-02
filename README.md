[![Twitter: @NorowaretaGemu](https://img.shields.io/badge/X-@NorowaretaGemu-blue.svg?style=flat)](https://x.com/NorowaretaGemu)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)

<br>
<div align="center">
  <a href="https://ko-fi.com/cursedentertainment">
    <img src="https://ko-fi.com/img/githubbutton_sm.svg" alt="ko-fi" style="width: 20%;"/>
  </a>
</div>
<br>
<div align="center">
  <img alt="C++" src="https://img.shields.io/badge/c++%20-%23323330.svg?&style=for-the-badge&logo=c%2B%2B&logoColor=white"/>
  <img alt="CMake" src="https://img.shields.io/badge/cmake%20-%23323330.svg?&style=for-the-badge&logo=cmake&logoColor=white"/>
  <img alt="OpenGL" src="https://img.shields.io/badge/opengl%20-%23323330.svg?&style=for-the-badge&logo=opengl&logoColor=white"/>
</div>
<div align="center">
  <img alt="PowerShell" src="https://img.shields.io/badge/PowerShell-%23323330.svg?&style=for-the-badge&logo=powershell&logoColor=white"/>
  <img alt="Shell" src="https://img.shields.io/badge/Shell-%23323330.svg?&style=for-the-badge&logo=gnu-bash&logoColor=white"/>
  <img alt="Batch" src="https://img.shields.io/badge/Batch-%23323330.svg?&style=for-the-badge&logo=windows&logoColor=white"/>
</div>
<br>

<div align="center">
  <img src="cpp/assets/logo.png" alt="Chimera" width="120"/>
</div>

# Chimera

**A layer-based image editor for Windows (and Linux), written in C++.** Layers, true layer masks, Photoshop's blend
modes, selections with Select Subject, tonal adjustments and filters, in a dark studio workspace.
**[Website](https://cursedprograms.github.io/Chimera/)**

![Chimera: a subject mask, a Multiply layer with a gradient mask and an ellipse selection](images/window.jpg)

## Features

### 1. Layer architecture and masking
- **Layer stack management:** unlimited raster layers; create, delete, duplicate, rename, reorder, show and hide;
  opacity from 0 to 100%. Each layer keeps its own size and position, so moving one never crops it.
- **Non-destructive layer masks:** a mask channel on any layer: black hides, white reveals, greys give partial
  transparency. Add one that reveals all, hides all, or follows the selection; paint it with the brush; fill, blur
  (feather), curve or level it like any picture; invert it, switch it off (Shift-click), view it on its own
  (Alt-click), turn it into a selection, apply it or delete it. While a mask is the target the colours turn black
  and white, and your own come back when you go back to the pixels.
- **Adjustment layers:** Photoshop's 16 adjustments as layers that change everything below them and stay editable:
  Brightness/Contrast, Levels, Curves, Exposure, Vibrance, Hue/Saturation, Color Balance, Black & White, Photo
  Filter, Channel Mixer, Invert, Posterize, Threshold, Gradient Map, Selective Color and **Color Lookup** (3D LUTs: .cube, .3dl or
  .look files, or eight built-in looks such as Teal & Orange and Bleach Bypass). Their settings are in the
  Properties panel above the layers; each has its own mask, opacity and blend mode, they're saved in `.chimera`
  projects, and Merge Down bakes one into the layer below (Layer > New Adjustment Layer, or **Adj** under the
  layers).
- **Blend modes:** all 27 of Photoshop's layer modes, with its exact maths: Normal, Dissolve, Darken, Multiply,
  Color Burn, Linear Burn, Darker Color, Lighten, Screen, Color Dodge, Linear Dodge (Add), Lighter Color, Overlay,
  Soft Light, Hard Light, Vivid Light, Linear Light, Pin Light, Hard Mix, Difference, Exclusion, Subtract, Divide,
  Hue, Saturation, Color and Luminosity.
- **Merge operations:** Merge Down, Merge Visible and Flatten Image, baking masks and blend modes into one raster.

### 2. Selection and segment detection
- **Manual selection tools:** Rectangular and Elliptical Marquee, freehand Lasso, Polygonal Lasso and Magic Wand
  (tolerance, contiguous, sample all layers), each in New, Add (Shift), Subtract (Alt) or Intersect mode, with
  anti-aliased edges, feathering and marching ants.
- **Select Subject:** automatic subject detection (U²-Net, run locally through ONNX Runtime) turned into a
  selection.
- **Remove Background:** the same detection as a layer mask in one click, so the edge can still be refined with
  the brush.
- **Select and Mask** (Alt+Ctrl+R): edges that follow the picture, for hair and fur. Radius and Smart Radius
  let the picture decide the edge, then Smooth, Feather, Contrast and Shift Edge; Decontaminate Colors takes the old
  background's colour out of the soft edge. View it Overlay, On Black, On White, Black & White or On Layers, and
  send it to the selection, the layer mask, or a new layer (cut out or masked). It starts from the selection or the
  layer's mask, so Select Subject then Select and Mask cuts out a person, hair and all.
- **Refine:** Inverse, Feather, Grow / Shrink, and Load Selection from a mask or the layer's transparency.

### 3. Canvas tools and painting
- **Brush and Eraser:** size, **hardness** (from a soft airbrush falloff to a crisp edge) and opacity; one stroke
  never builds up past its opacity. On a mask, the brush paints greys.
- **Paint Bucket / flood fill:** tolerance, contiguous or global, sample one layer or all, opacity; it respects the
  selection, so filling a new empty layer and setting its blend mode is quick.
- **Empty-layer workflow:** a new transparent layer in one click (Ctrl+Shift+N), ready for fills, overlays and
  strokes.
- **Transform:** move with the Move tool (arrow keys nudge), Free Transform (Ctrl+T) to scale and rotate a layer and
  its mask round its centre, and flip horizontally or vertically.
- **Eyedropper and Hand:** pick colours from the canvas; pan with the Hand, Space or the middle button; zoom with
  the wheel.

### 4. Tonal, colour and adjustment engine
- **Curves:** a multi-point tone curve for RGB or each channel, over the target's histogram, with smooth monotone
  interpolation (no overshoot).
- **Levels:** input black and white points, gamma, output range.
- **Colour and tone controls:** Brightness/Contrast and Hue/Saturation with Lightness, **Vibrance** and Colorize.
- **Black & White:** Photoshop's converter with six colour sliders (reds, yellows, greens, cyans, blues, magentas)
  and an optional tint.
- **Also:** Invert, Desaturate and Threshold. Every adjustment previews live and works inside the selection.

### 5. Filters and processing effects
- **The whole Filter menu**, every parameter a slider with live preview, and Last Filter (Ctrl+F):
  - **Blur:** Blur, Blur More, Surface, Smart, Shape and Lens Blur; **Blur Gallery:** Field, Iris, Tilt-Shift, Path, Spin.
  - **Distort:** Displace, Shear, ZigZag; **Noise:** Despeckle, Dust & Scratches, Reduce Noise; **Pixelate:** Color
    Halftone, Facet, Fragment, Mezzotint.
  - **Render:** Flame, Picture Frame, Tree, Fibers, Lens Flare, Lighting Effects; **Sharpen:** Sharpen, Sharpen More,
    Sharpen Edges, Smart Sharpen; **Stylize:** Diffuse, Extrude, Oil Paint, Tiles, Trace Contour, Wind.
  - **Video:** De-Interlace, NTSC Colors; **Other:** Custom, HSB/HSL, Maximum, Minimum, Offset.
  - **Filter Gallery** (47 effects, stacked), **Liquify** (15 tools, Freeze Mask), **Lens Correction**, **Adaptive Wide
    Angle**, **Vanishing Point** and the **RAW Develop Filter** (Shift+Ctrl+A).
  - **Smart Filters:** Convert for Smart Filters keeps filters live on a layer, re-editable, reorderable, with a mask.
- **Gaussian Blur:** a precise radius blur for smooth gradients and depth of field (computed in premultiplied
  alpha, so transparent edges don't pick up dark fringes).
- **Average:** the whole selection becomes its average colour, as in Photoshop; plus **Box Blur** for quick
  uniform smoothing.
- **Add Noise:** Photoshop-style Gaussian or Uniform noise, monochromatic or per channel.

### 6. Changeling filters (Filter > Changeling)
The Changelings work on a photo inside Chimera: **Imago** (another face), **Tiresias** (the other gender),
**Chronos** (younger or older), **Natio** (born somewhere else), **Cosmeta** (makeup and hair colour) and
**Tonsor** (a hairstyle from a photo).
- **Non-destructive:** the result comes in as a new layer above the picture, in the same place, so masks, opacity
  and blend modes work on it. With a selection, the new layer is masked to it.
- **On the whole picture or one layer:** transparency is kept.
- **In the background:** the log shows progress, and **Stop** ends the run.
- **Needs [Changeling Studio](https://github.com/CursedPrograms/Changeling-Studio)** on the same PC, with the
  Changelings you want set up. Chimera finds it next to itself, in the usual places or through
  `CHANGELING_STUDIO`; otherwise use **Filter > Changeling > Find Changeling Studio...** The steps and their
  options come from Studio's `chain.py --steps --json`, so new Changelings show up without updating Chimera.

### Depth maps (Filter > Bathos)
**Filter > Bathos > Depth Map** puts the depth of the picture (or a layer) in as a new layer: near is bright, far is
dark, and faces get a real 3D shape. Detail, edge refine, face relief, colour ramp, far-is-bright and contrast are
in the dialog; with a selection the new layer is masked to it. It runs
**[Bathos](https://github.com/CursedPrograms/Bathos)** (Atelier's depth app) in the background: Chimera finds
`bathos-cli` next to itself, in its `plugins\Bathos` folder, where Bathos is installed, or in a Bathos folder nearby;
otherwise use **Filter > Bathos > Find Bathos...**

### Style transfer (Filter > Style Transfer)
**Filter > Style Transfer...** repaints the picture (or a layer) in a painting's style and puts it in as a new layer,
masked to the selection when there is one. Four ready styles, **Candy**, **Mosaic**, **Rain Princess** and **Udnie**,
or **From a picture**: the style of any picture you pick. Sliders: **Detail** (the size it paints at: smaller makes
bigger brush strokes), **Strength**, **Keep colours** (only the brushwork changes) and, for a picture's style,
**Style scale**. It runs inside Chimera through ONNX Runtime, in under a second; the style (6.5 MB, or 27 MB for From
a picture) downloads once, into `F:\AIModels\style` when there's one. The ready styles are PyTorch's
[fast-neural-style](https://github.com/pytorch/examples/tree/main/fast_neural_style) (BSD-3); From a picture is
[AdaIN](https://github.com/naoto0804/pytorch-AdaIN) (MIT). `tools/style/export_style.py` makes the ONNX files.

### Face swap (Filter > Mimic)
**Filter > Mimic** swaps a face from a photo onto the picture (or a layer) and puts the result in as a new layer,
masked to the selection when there is one. It runs **[Mimic](https://github.com/CursedPrograms/Mimic)** (Atelier's
face swapper) in the background: Chimera finds `mimic-cli` next to itself, in its `plugins\Mimic` folder, where
Mimic is installed, or in a Mimic folder nearby; otherwise use **Filter > Mimic > Find Mimic...**

### Layer groups
- **Nested groups** (Ctrl+G), folded in the Layers panel, with their own opacity, blend mode and mask.
- **Pass-through or isolated** blending, clipping onto groups and knockout, as in Photoshop.
- **Group locks:** a locked group locks everything inside it.
- **Clipping masks** (Alt+Ctrl+G) and **fill layers** (Solid Color, and Gradient: linear, radial, angle, reflected,
  diamond).

### Type
- **Point text and paragraph text:** click to type, or drag a box; text wraps in the box, and resizing it from its
  eight handles rewraps it. Move, rotate and scale the text while editing (Ctrl-drag scales point text).
- **Area type:** click inside a closed shape or path and the text wraps inside it, row by row, even round holes in compound
  paths (Combine, Subtract, Intersect, Exclude); Type > Release from Path turns it back into a text box. The cursor
  shows a dotted ring inside a shape and a wave on its outline, so you know which you'll get.
- **Every language:** right-to-left text (Arabic, Hebrew) per paragraph with Auto/LTR/RTL, and Japanese, Chinese
  and Korean typing through the input method, with fallback fonts for missing characters.
- **Fonts and panels:** pick any style of a font family, OpenType features (ligatures, number styles) and the full
  Character, Paragraph and Type Options panels with size and tracking presets.
- **Text on a path:** click a Work Path to set text along it; drag the start and end markers or the text itself along
  the path, flip it to the other side, on open or closed paths.
- **Rich text:** character and paragraph styles in runs, so one layer can mix fonts, sizes and colours; the fonts on
  this PC, with recent fonts first; smart quotes; points, pixels or millimetres; layers named from their first line.
- **Paragraph styles:** alignment (left, centre, right, and the four justify modes), indents, space before and
  after, auto-leading and vertical alignment, per paragraph, from Text Properties or the options bar; Faux Bold,
  Faux Italic, Underline and Strikethrough per character; the next text's defaults when nothing is selected.
- **Warp Text** (Type > Warp Text, or the options bar's button after the colour): Photoshop's fifteen styles (Arc,
  Arc Lower, Arc Upper, Arch, Bulge, Shell Lower and Upper, Flag, Wave, Fish, Rise, Fisheye, Inflate, Squeeze,
  Twist), horizontal or vertical, with bend and horizontal and vertical distortion, previewed live; the text stays
  editable and the warp is saved with it. The options bar's last button shows or hides the Character and Paragraph
  sections.
- The **Move tool** moves text layers exactly, without a jump when grabbed.

### Crop, as Photoshop
- A frame round the whole picture as soon as the tool is picked: drag inside to move it, the edges and corners to
  resize it, outside it to rotate (Shift: 15 degree steps).
- **Both modes:** the default, where the picture turns behind an upright box, and **Classic Mode** (P), where the
  frame turns over a fixed picture.
- **Overlays:** rule of thirds, grid, diagonal, triangle, golden ratio and golden spiral.
- **The shield** outside the crop: opacity, Match Canvas or a custom colour, Auto Adjust Opacity, Show Cropped Area.
- **Presets:** ratios and W x H x Resolution (for example 4 x 5 in at 300 ppi, in px, in, cm, mm, pt or pc), Front
  Image (I) to take another picture's size, and your own saved presets.
- **Auto Center Preview** keeps the crop in the middle of the window, and a small task bar under the frame has the
  ratio, Straighten, Cancel and Done (View > Contextual Task Bar).
- **Straighten:** draw a line along something that should be level; the frame turns to match.
- **Delete Cropped Pixels** on or off, and **content-aware** filling of the corners a turned crop leaves.
- **Perspective Crop:** four corners and a warp, keeping the document's layers.

### Pen, shapes and more tools
- **Pen, Freeform Pen and Curvature Pen** (PhotoCraft's paths); Make Selection, Fill Path and Stroke Path.
- **Shape layers:** Rectangle (rounded), Ellipse, Triangle, Polygon, Star, Line and the **Custom Shape** library with
  smooth presets and thumbnails.
- **Healing:** Spot Healing, Remove, Healing Brush, Patch, Content-Aware Move and **Edit > Content-Aware Fill**
  (PatchMatch, after PhotoCraft).
- **Selections:** Quick Selection (min-cut, as Photoshop's brush) and **Magnetic Lasso** (the live wire).
- **Layer styles** (Layer > Layer Style, or double-click a layer's thumbnail): Drop Shadow, Inner Shadow, Outer and
  Inner Glow, Bevel & Emboss (inner, outer, emboss, pillow, stroke emboss; smooth or chiselled; gloss contour, Contour
  and Texture), Satin, Color, Gradient and Pattern Overlay and Stroke (colour, gradient or pattern), with Photoshop's
  contour presets, the global light, Fill opacity, Blend Interior Effects as Group, several strokes / shadows /
  overlays per layer, **Blend If** (This Layer / Underlying Layer by Gray, Red, Green or Blue, Alt splits a point), Copy / Paste / Clear Layer Style and Rasterize Layer Style. The fx badge on a layer switches its
  effects on and off. Ported from PhotoCraft's renderer, checked against Photoshop's own readings.
- **Paths and the pen tools:** a Paths panel (the Work Path and saved paths, Fill Path, Stroke Path, Load Path as a
  Selection, Make Work Path from Selection with a tolerance, Define Custom Shape) and Photoshop's pen tools: Pen with
  Rubber Band, Auto Add/Delete and Alt to break handles, Freeform Pen with Curve Fit, Curvature Pen, Add / Delete
  Anchor, Convert Point, Path and Direct Selection (marquee-select anchors, Alt-drag copies, scale and rotate).
  Path operations combine, subtract, intersect and exclude shapes; components arrange, align and distribute.
- **Several pictures into one:** Edit > Auto-Align Layers (Auto, Perspective, Collage, Cylindrical, Spherical,
  Reposition) and Auto-Blend Layers (Panorama, Stack Images for focus stacking, Seamless Tones and Colors);
  File > Automate > **Photomerge** for panoramas and **Merge to HDR Pro** (ghost removal and tone mapping); and
  **Stack Mode** (Median, Mean, Maximum, Range... 12 modes), so a median of several shots removes people walking
  through the scene. File > Scripts > Statistics does it from files.
- **Groups take styles too:** effects, Fill and Blend If on a group apply to the merged group (double-click it, or
  Layer > Layer Style with the group picked); saved in projects and PSDs.
- **Gradient editor:** gradients in layer styles get Photoshop's stop bar: click to add colour or opacity stops, drag to
  move, drag away or Delete to remove; each stop's colour, opacity and location as sliders.
- **Contour Editor:** click a contour thumbnail in Layer Style to shape the curve (add, drag, delete points, Input /
  Output, Corner); New saves it to your contours, Load / Save / Replace use Photoshop .shc files. **Scale Effects**
  (Layer > Layer Style) resizes every effect, and Image Size scales styles with the pixels.
- **Styles** (View > Styles): layer style presets as swatches in groups (Basics, Text Effects, Buttons); click to
  apply to the selected layers, Shift-click to add, Clear Style; New Style saves a layer's effects and blending (also
  from the Layer Style dialog); rename, move, delete, groups, restore or append the defaults.
- **Layer comps** (View > Layer Comps): remember the layers' visibility, position and layer style as named comps,
  step through them with the arrows, update one property at a time, get back the Last Document State, and export
  every comp as a PNG (File > Export > Layer Comps to Files). A warning marks comps whose layers were deleted.
- **Artboards:** draw boards, drag one to move it with everything on it, drag its handles to resize it (Shift keeps
  the proportions), and click a "+" beside it for a new board of the same size (Alt: a copy with its contents). The
  canvas grows in any direction to hold every board. Size presets (iPhone, iPad, web, Instagram, Letter, A4), Make
  Portrait / Landscape, white, black, blue or transparent backgrounds, Add New Artboard, and export each board as PNG.
- **Slices** (export each as PNG), **Frames** for placed pictures, **Rotate View**, the marking tools
  (Color Sampler, Ruler, Note, Count), Pattern Stamp, History and Art History Brush, Gradient (5 styles), Magic
  Eraser, Pencil, Zoom and the single row/column marquees.
- **Document tabs:** every open picture in its own tab with its own undo; **File > Export ICO**.

### 7. Export and canvas utilities
- **PNG:** 32-bit PNG with full transparency; JPG export (onto white).
- **Projects:** `.chimera` files keep every layer, mask, blend mode and opacity.
- **Image Size:** bicubic resampling of every layer and mask, with locked proportions.
- **Canvas Size:** grow or crop the canvas round any of nine anchors.
- **Open:** PNG, JPG, BMP, TGA, GIF, PSD/PSB, layered TIFF, OpenEXR, Radiance HDR, Netpbm/PFM, PCX, DDS and QOI;
  drop files on the window to place them as layers.
- **Photoshop files both ways:** PSD and PSB with layers, groups, masks, clipping, layer styles, Blend If,
  adjustment and fill layers, text, shapes, paths and vector masks, artboards, layer comps and the global light
  (RGB, Grayscale, CMYK, Lab and more at 8/16/32-bit; RLE and ZIP). File > Save As Photoshop writes it all back.
- **Save as:** PSD/PSB, layered TIFF, OpenEXR, HDR, Netpbm, TGA, BMP, DDS (BC1-BC3) and QOI as well.
- **Undo / redo:** the last 20 steps.
- **File menu:** Save for Web (PNG-8/GIF dither, matte, HTML slice table), Export Layers to Files, Contact Sheet,
  Find Photos, raster PDF, Paths to Illustrator, File Info, Print, Scripts.

### Menus and panels
Every PhotoCraft menu, end to end:
- **Edit:** Fill, Stroke, Fade, Content-Aware Scale, Puppet Warp, Perspective Warp, Find and Replace Text.
- **Image:** Shadows/Highlights, HDR Toning, Match Color, Replace Color, Equalize, Trim, Reveal All, Apply Image,
  Calculations, Variables, Trap, Analysis.
- **Layer:** Copy CSS, Create Layers from a style, Vector Mask commands, Smart Object commands, Rasterize, Arrange,
  Combine Shapes, Align and Distribute, Lock, Link, Matting.
- **Type:** Create Work Path, Convert to Shape, Point/Paragraph text, Anti-Alias, Paste Lorem Ipsum, missing fonts.
- **Select:** Reselect, Color Range (all presets, live mask), Focus Area, Sky, Grow, Similar, Transform Selection,
  Quick Mask (Q), Load/Save Selection.
- **View:** Proof Setup (plates, colour-blind proofs), Proof Colors, Gamut Warning, rulers (Ctrl+R), Snap, guides and
  guide layouts, Pattern Preview, Pixel Art Preview. Filter > Render > Relight and Filter > Other > Color to Alpha.
- **Window:** workspaces and themes, Navigator, Histogram, History (snapshots), Actions (record and play), Channels,
  Color, Swatches, Gradients, Patterns, Brushes, Glyphs, Info, Properties, Timeline and more.
- **Help:** live menu search, the keyboard shortcuts reference, System Info.
- **Artboards:** an Artboards panel, presets and custom backgrounds, align/distribute/shrinkwrap, auto-nesting,
  artboards from layers or a group, and File > Export > Artboards to Files or to PDF.
- **Tool options as PhotoCraft:** eyedropper sample sizes and layer modes, fixed-ratio marquees, Move auto-select and
  transform controls, brush flow and 7 symmetry modes, eraser modes, mixer brush combinations, scrubby zoom, and
  right-click Reset Tool.
- **Colour management:** Edit > Assign Profile and Convert to Profile (sRGB, Display P3, Adobe RGB, ProPhoto,
  Linear sRGB, ACEScg, Rec. 2020 or any .icc/.icm, with intents, black point compensation and dither). Color Lookup
  also loads ICC Abstract and DeviceLink profiles.
- **Brush engine (PhotoCraft's):** 36 presets in a searchable Brushes panel, Photoshop .abr import, and a Brush
  Settings panel (F5) with shape dynamics, scattering, texture, dual brush, colour dynamics, transfer, noise, wet
  edges and build-up, with a live stroke preview.
- **Pattern Fill layers** (angle, scale, offset, link with layer), kept in projects and PSD files.
- **Edit > Check Spelling** with a 72,000-word dictionary; **File > Open EXR Parts** for multi-part and stereo EXRs,
  Cryptomatte and Arnold AOVs. Photoshop paragraph text with damaged text data falls back to its frame.

### 8. Workspace
The usual layout: menus, a contextual tool options bar, the tools down the left, the canvas in the middle, the
Layers panel on the right and a status bar, in the Cursed dark theme (solid greys with the Atelier blue). The usual
shortcuts: V M L W B E G I H, [ and ] for brush size (Shift for hardness), X swaps colours, D resets them, Ctrl+Z,
Ctrl+J, Ctrl+E, Ctrl+T, Ctrl+M, Ctrl+L, Ctrl+U, Ctrl+I, Ctrl+A, Ctrl+D, Ctrl+Shift+I, Ctrl+0, Ctrl+1.

## Minimum requirements

| | |
| --- | --- |
| **System** | Windows 10 or 11, 64-bit (Linux builds from source) |
| **Processor** | any 64-bit processor |
| **Memory** | 4 GB RAM (8 GB for big pictures with many layers) |
| **Graphics** | any graphics card with OpenGL 3.3 (2010 or newer) |
| **Disk** | 50 MB |

## Download and run

Windows: build it once (below), then run `cpp/build/Release/Chimera.exe`, or unzip `cpp/dist/Chimera-win64.zip`
anywhere and run `Chimera.exe`. Open a picture with File > Open, by dropping it on the window, or with
`Chimera.exe picture.png`.

Select Subject downloads its model once (U²-Net-p, about 5 MB) the first time you use it: into
`F:\AIModels\segment` when that drive exists, otherwise into Chimera's settings folder.

## Build

Windows: Visual Studio 2022 (C++) and CMake, then `cpp/build.bat` (or `build.ps1`). It fetches SDL2 and ONNX
Runtime into `cpp/external/` once, builds `cpp/build/Release/Chimera.exe` and packs `cpp/dist/Chimera-win64.zip`.
The zip carries Microsoft's Visual C++ runtime, so Chimera starts on PCs without it installed. If Chimera is
installed in `%LOCALAPPDATA%\Programs\Chimera`, the build updates that copy too (close Chimera first).

Linux: `cpp/build.sh` (needs cmake, a C++17 compiler and libsdl2-dev; for Select Subject, libonnxruntime.so where
the loader finds it, and zenity for file dialogs).

The code, in `cpp/src/`:
- `doc.cpp`: the document: layers, masks, compositing, files (PNG, JPG, `.chimera`), undo
- `blend.cpp`: the blend modes
- `ops.cpp`: adjustments, filters, fills, selections, resizing, transform and the brush
- `segment.cpp`: Select Subject through ONNX Runtime's C API (loaded at run time)
- `changeling.cpp`: Filter > Changeling: finds Changeling Studio and runs its `chain.py` in the background
- `adjust.cpp`: adjustment layers: the 15 adjustments' maths
- `refine.cpp`: Select and Mask: guided-filter edges, smooth, feather, contrast, shift edge, decontaminate
- `mimicplug.cpp`: Filter > Mimic: finds [Mimic](https://github.com/CursedPrograms/Mimic) (`mimic-cli`) and runs it for a face-swap layer
- `atelier.cpp`: finds the other Atelier apps Chimera uses as plugins
- `bathos.cpp`: Filter > Bathos: finds [Bathos](https://github.com/CursedPrograms/Bathos) (`bathos-cli`) and runs it for a depth-map layer
- `app.cpp`: the window: menus, tools, canvas, Layers panel and dialogs
- `splash.cpp`: the splash shown while Chimera loads, and in Help > About
- `main.cpp`: SDL2, OpenGL and Dear ImGui

## Credits

The blend modes, the adjustment layers and Select and Mask are ported from
[PhotoCraft](https://github.com/storytold/photocraft) (MIT OR Apache-2.0); Select and Mask's soft edges are He, Sun
and Tang's guided filter.
Built with [Dear ImGui](https://github.com/ocornut/imgui), [SDL2](https://www.libsdl.org),
[stb](https://github.com/nothings/stb) and [ONNX Runtime](https://github.com/microsoft/onnxruntime); Select Subject
uses [U²-Net](https://github.com/xuebinqin/U-2-Net). See [NOTICE](NOTICE).

<br>
<div align="center">
© Cursed Entertainment 2026
</div>
<br>
<div align="center">
<a href="https://cursed-entertainment.itch.io/" target="_blank">
    <img src="https://github.com/CursedPrograms/cursedentertainment/raw/main/images/logos/logo-wide-grey.png"
        alt="CursedEntertainment Logo" style="width:250px;">
</a>
</div>
