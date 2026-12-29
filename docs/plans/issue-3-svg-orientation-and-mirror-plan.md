# Implementation Plan: Cross-Library Coordinate Normalization (Issue #3) & Mirror Pattern Export Option

- **Issue:** [FireWolf-Log/parafashion#3](https://github.com/FireWolf-Log/parafashion/issues/3) — `bug(export): Exported _patch.svg and _patch.png are vertically inverted and mirrored (SVG Y-down vs OpenGL Y-up)`
- **Branch:** `fix/issue-3-svg-orientation-and-mirror` (branched from `feat/textured-patterns`)
- **Status:** Draft / Pending Review

---

## Goal Description

修復 Issue #3 並系統性統一程式碼中跨函式庫的座標系與繞序轉換：

1. **第一階段（Phase 1）— 修正跨函式庫座標系轉換與繞序一致性（修復 Issue #3）**
   - 在 **不修改任何第三方外部函式庫**（遵守 `AGENTS.md`：不動 `lib/vcglib`、`lib/Clipper`、`lib/libigl`、`lib/AntTweakBar`、`lib/Directional`、`lib/glew-cmake`、`lib/json` 等）的前提下，建立單一且顯式的座標轉換層 `include/pattern_coords.h`（`PatternToSvgTransform`），統一 `parafashion` 內部的 2D 展開座標（`WT`、`+Y` 向上）到 SVG / `QImage`（`+Y` 向下）的映射。
   - 在呼叫 `ClipperLib::ClipperOffset` 前顯式正規化每個閉合輪廓的繞序（外框 `Orientation == true`、孔洞 `Orientation == false`），確保無論是否做 Y 軸翻轉、鏡像或輸入網格含異常繞序，縫份（seam allowance）永遠嚴格向外擴展。
   - 同步修正可編輯子專案 `lib/garment-flattening/include/param/export_pattern.h` 中 `savePattern()` 以 `-V_2d` 寫入 SVG 導致的隱性水平鏡像問題。
   - 確保匯出的 `_patch.svg`、`_patch.png` 與軟體右下角 OpenGL 預覽（`GLDrawSVGLayout`）三者皆與 3D 外表面及 OpenGL 2D UV 視圖方向、手性完全一致，並維持 `1:1 mm` 實體尺寸精度。

2. **第二階段（Phase 2）— 新增「輸出鏡像版型（模型裡側 / 布料背面）」UI 勾選框**
   - 在左側 AntTweakBar 匯出區塊新增一個獨立勾選框 `Mirror Pattern (Inside)`，讓使用者明確決定是否將最終匯出的版型做**水平鏡像翻轉**（頭仍朝上、腳仍朝下，左右鏡像以對應從 3D 模型裡側／布料背面看到的形狀）。
   - 縫合對位標籤（`X`、`0`、`1`…）的位置同步鏡像對齊縫線，但字元本身維持正向可讀；若有內嵌紋理，光柵貼圖透過同一個 `PatternToSvgTransform` 與向量輪廓保持像素級對齊。

---

## Cross-Library Coordinate System Audit

下方整理目前整個系統涉及的所有函式庫座標約定與轉換邊界：

```mermaid
flowchart LR
    A["3D Mesh OBJ/PLY<br/>Right-handed +Y up<br/>OBJ vt: V=0 bottom"] --> B["ClothParam / Parametrizer<br/>WT 2D Pattern Space<br/>Right-handed +X right, +Y up<br/>Signed Area > 0 (Outer side)"]
    A --> T1["QImage sourceTexture<br/>Top-down +Y down"]
    T1 -->|"prepareTextureForGL()<br/>mirrored(false, true)"| GL1["OpenGL Texture<br/>Bottom-up t=0 bottom"]
    T1 -->|"sampleTexture()<br/>y = (1 - frac(v))*H - 0.5"| BAKE["bakePattern()<br/>QImage Top-down +Y down"]
    B -->|"Direct +Y up"| GL2["OpenGL 2D UV Preview<br/>drawTexturedPattern / GLDrawUV"]
    B -->|"scaleToMm (1 / 10 / 1000)"| PMM["Pattern MM Space<br/>+X right, +Y up, 1 unit = 1 mm"]
    PMM -->|"Normalize Clipper Orientation<br/>outer: Area>=0, hole: Area<0"| CLIP["lib/Clipper ClipperOffset<br/>Outward offset delta > 0"]
    CLIP -->|"Outlines + Seam Allowance + Labels"| XFORM["PatternToSvgTransform<br/>Phase 1: y_svg = margin + (maxY - y)<br/>Phase 2 mirror: x_svg = margin + (maxX - x)"]
    B -->|"Same PatternToSvgTransform"| BAKE
    XFORM --> SVG["lib/vcglib Outline2Dumper<br/>QSvgGenerator +Y down<br/>viewBox 0 0 W H (1 unit = 1 mm)"]
    BAKE -->|"Embed base64 PNG at (0,0,W,H)"| SVG
    SVG -->|"QSvgRenderer -> QImage"| PNG["SVGTxt / _patch.png<br/>Top-down +Y down"]
    PNG -->|"uploadQImageTexture2D()<br/>mirrored(false, true)"| GL3["GLDrawSVGLayout<br/>Bottom-up quad t=0..1 -> y=0..DimY"]
```

| 模組 / 函式庫 | 能否修改 | 座標系 / 繞序約定 | 現況問題與修正策略 |
| :--- | :---: | :--- | :--- |
| **VCGlib Mesh / OBJ `vt`** (`lib/vcglib`) | 禁止 | 3D 右手系 `+Y` 向上；`vt` 原點在左下（`V=0` 底部） | 已正確（不需修改） |
| **OpenGL 2D/3D 顯示** (`src/myglwidget.cpp`, `include/texture_gl_utils.h`, `lib/xfield_tracer/tracing/GL_mesh_drawing.h`) | 可改 | `+X` 右、`+Y` 上；`glTexImage2D` 掃描線由下往上（`t=0` 底部） | `prepareTextureForGL()` 已將 `QImage` 做垂直鏡像；SVG 修正為正向後，`GLDrawSVGLayout` 會自動恢復正向且數字不倒置 |
| **ClothParam 展開** (`lib/garment-flattening/src/param/cloth_param.cpp`) | 可改 | 產出 `V_2d` 為右手系 `+Y` 向上（強制 `unflip` 且以 `rotationVote` 對齊 `(0,1,0)`） | 產出本身正確，維持為 Canonical Pattern Space |
| **Clipper 縫份偏移** (`lib/Clipper/clipper.cpp`) | 禁止 | `Area(poly) = +0.5 * sum(x_i y_{i+1} - x_{i+1} y_i)`；`delta > 0` 向外擴展要求外框 `Orientation == true`、孔洞 `Orientation == false`；內建 `FixOrientations()` 僅看 `m_lowest` 單一輪廓 | **風險點**：若輪廓繞序不一致會往內縮；直接轉 `IntPoint(float)` 有截斷誤差。**修正**：在 `CreateOffsetBoundary()` 依巢狀深度顯式正規化每條路徑方向，並使用固定倍率（`100x` + `std::llround`）避免整數截斷造成鏡像不對稱 |
| **VCGlib SVG 輸出** (`lib/vcglib/wrap/qt/Outline2ToQImage.cpp`) | 禁止 | 直接將輸入點寫入 `QSvgGenerator` / `QPainter`（`+X` 右、**`+Y` 向下**，`viewBox="0 0 W H"`）；文字一律在 `+Y` 向下空間正向繪製 | **Bug 根源**：呼叫端直接傳入 `+Y` 向上座標未翻轉。**修正**：在 `SvgExporter` 進入 `Outline2Dumper` 前統一套用 `PatternToSvgTransform` |
| **紋理烘培** (`src/pattern_texture.cpp`) | 可改 | `QImage` 頂部為 `y=0`（`+Y` 向下）；`sampleTexture()` 已正確轉置 `V=0` 到底部 | **Bug 根源**：`patternPoint()` 直接寫 `shift + (uv.X()*s, uv.Y()*s)` 未翻轉 Y。**修正**：改為接收同一個 `PatternToSvgTransform`，保證與向量輪廓零誤差對齊 |
| **獨立 SVG 匯出** (`lib/garment-flattening/include/param/export_pattern.h`) | 可改 | `savePattern()` 直接把 `-V_2d` 寫進 `+Y` 向下 SVG | **Bug**：`-V_2d` 同時反轉 X 與 Y，造成 Y 正向但 X 水平鏡像。**修正**：在 `V_2d` 空間先算偏移（正規化 Clipper 方向），寫入 SVG 時僅翻轉 Y（並提供可選 `mirror_horizontal` 參數） |

### 為什麼原本在軟體預覽裡看起來「好像是正的」？

原始程式碼中存在**兩次 Y 軸未轉換／未翻轉**相互抵消（負負得正）：
1. 匯出端：`SvgExporter::GetOutLines()` 將 OpenGL `+Y` 向上的 `WT` 直接寫進 `+Y` 向下的 SVG（**第 1 次垂直翻轉**）。
2. 預覽端：舊版 `MyGLWidget::paintGL()` 直接將 top-down `QImage SVGTxt` 裸傳給 `glTexImage2D(..., SVGTxt.constBits())` 未翻轉（**第 2 次垂直翻轉**）。

修復 `uploadQImageTexture2D()` / `prepareTextureForGL()` 並加上 3D 紋理烘培後，第 1 次翻轉的 Bug 便完全顯現。

---

## User Review Required

> [!IMPORTANT]
> 實作前請確認以下設計決策：
>
> 1. **Phase 2 鏡像勾選框的作用範圍**：建議比照現有的 **`Model Unit`**，設為**僅影響最終版型輸出（`_patch.svg`、`_patch.png` 與右下角 `GLDrawSVGLayout` 預覽）**，不改動記憶體內的 `WT` 座標、OpenGL 2D UV 視圖、`_patch.obj` 或 `_UV.txt`；切換勾選框後下次按 **`Generate SVG`** / **`Save Data`** 立即生效，無需重跑 `Batch Process`。
> 2. **Phase 2 UI 標籤名稱與預設值**：預設為**未勾選 `[-]`**（輸出與 3D 外表面一致的正向版型）；AntTweakBar 標籤擬命名為 `Mirror Pattern (Inside)`，放在 `Model Unit` 與 `Generate SVG` 之間。
> 3. **是否同步更新 `FireWolf-Log/garment-flattening` 倉庫中的 `export_pattern.h`**：該檔屬於 `AGENTS.md` 允許編輯的子專案，建議在 Phase 1 一併修正其 `-V_2d` 錯誤並保持與 `parafashion` 一致的座標約定（注意這會涉及兩個獨立 git repo：`parafashion` 與 `garment-flattening`）。

## Open Questions

> [!NOTE]
> 以下為選填確認事項（若未特別指定，將採用括號內的預設方案）：
>
> 1. **同時勾選 `Textured` 與 `Mirror Pattern (Inside)` 時的行為**（預設：**同步水平鏡像內嵌貼圖**，使紋理與鏡像輪廓維持像素級對齊，忠實呈現「從模型內側透視到的紋理」；若做傳統素布反面劃粉裁剪，則只要取消勾選 `Textured` 即可，並可與 PR #7 完美配合）。
> 2. **與 PR #7（`fix/issue-6-svg-texture-toggle`）的合併順序**：本計畫在 `ExportUVPolyline()` 採用末尾預設參數與便利重載，盡可能保持 API 向後相容，降低與 PR #7 的合併衝突。

---

## Proposed Changes

### Phase 1: Cross-Library Coordinate Normalization & Issue #3 Fix

#### [NEW] `include/pattern_coords.h`
建立純標頭（無 OpenGL/Qt 依賴、便於單元測試）的座標系統轉換模組，明確定義與實作所有跨函式庫邊界換算：

```cpp
#ifndef PARAFASHION_PATTERN_COORDS_H
#define PARAFASHION_PATTERN_COORDS_H

#include <cmath>

namespace parafashion {

struct PatternExportOptions {
    bool mirrorHorizontal = false;
};

// Maps canonical 2D pattern coordinates (right-handed: +X right, +Y up)
// into SVG / QImage canvas coordinates (left-handed: +X right, +Y down, 1 unit = 1 mm).
struct PatternToSvgTransform {
    double minXMm = 0.0;
    double maxXMm = 0.0;
    double minYMm = 0.0;
    double maxYMm = 0.0;
    double scaleToMm = 1.0;
    double marginMm = 0.0;
    int canvasWidthMm = 0;
    int canvasHeightMm = 0;
    bool mirrorHorizontal = false;

    static PatternToSvgTransform fromPatternMmBounds(double minXMm, double minYMm,
                                                     double maxXMm, double maxYMm,
                                                     double scaleToMm, double marginMm,
                                                     bool mirrorHorizontal = false)
    {
        PatternToSvgTransform t;
        t.minXMm = minXMm;
        t.maxXMm = maxXMm;
        t.minYMm = minYMm;
        t.maxYMm = maxYMm;
        t.scaleToMm = scaleToMm;
        t.marginMm = marginMm;
        t.mirrorHorizontal = mirrorHorizontal;
        t.canvasWidthMm = static_cast<int>(std::ceil((maxXMm - minXMm) + 2.0 * marginMm));
        t.canvasHeightMm = static_cast<int>(std::ceil((maxYMm - minYMm) + 2.0 * marginMm));
        return t;
    }

    void mapMmToSvg(double xMm, double yMm, double &svgX, double &svgY) const
    {
        svgX = mirrorHorizontal ? ((maxXMm - xMm) + marginMm)
                                : ((xMm - minXMm) + marginMm);
        svgY = (maxYMm - yMm) + marginMm;
    }

    void mapWtToSvg(double wtU, double wtV, double &svgX, double &svgY) const
    {
        mapMmToSvg(wtU * scaleToMm, wtV * scaleToMm, svgX, svgY);
    }
};

} // namespace parafashion

#endif // PARAFASHION_PATTERN_COORDS_H
```

---

#### [MODIFY] `include/svg_exporter.h`
1. **保持內部幾何與偏移計算在 Pattern MM Space（`+X` 右、`+Y` 上，`mm`）執行**：
   - `GetOutLines()` 保持輸出 `WT * scaleVal`（Pattern MM Space），加註明確的座標空間契約註解。
2. **強化 `CreateOffsetBoundary()` 與 `ClipperLib` 繞序對接**：
   - 導入 `kClipperScale = 100.0`（0.01 mm 子毫米精度，遠小於 `ClipperLib::loRange = 0x3FFFFFFF`，以 `std::llround` 消除正負座標截斷偏差）。
   - 加入巢狀深度判斷（透過 `ClipperLib::PointInPolygon` 檢查每條輪廓被多少條其他輪廓包含）：
     - 偶數深度（外框）強制 `ClipperLib::Orientation(path) == true`（否則 `ReversePath`）；
     - 奇數深度（內孔）強制 `ClipperLib::Orientation(path) == false`（否則 `ReversePath`）。
   - 確保 `co.Execute(solution, boundSize * kClipperScale)` 永遠嚴格向外擴展縫份，不受 Y 翻轉、鏡像或單片 UV 翻轉影響。
3. **在輸出邊界統一套用 `PatternToSvgTransform`**：
   - 計算涵蓋所有 `outline2Vec`（原裁片＋縫份）與 `trText`（含 `±rad`）的 `TotalBBox`（於 Pattern MM Space）。
   - 建立 `PatternToSvgTransform::fromPatternMmBounds(...)`。
   - 將所有 `outline2Vec[i][j]` 與 `trText[i][j].tra` 透過 `xform.mapMmToSvg(...)` 轉入 SVG Canvas Space（`+Y` 向下、`mm`），再傳入 `Outline2Dumper::dumpOutline2VecSVG(...)`。
   - 設定 `pp.width = xform.canvasWidthMm; pp.height = xform.canvasHeightMm;`。
   - 將 `xform` 直接傳給 `parafashion_tex::embedPatternTexture(pathSVG, mesh, sourceUVs, sourceTexture, xform)`。
4. **保持 API 向後相容（與 PR #7 低衝突）**：
   - 主簽章於末尾新增預設參數 `const parafashion::PatternExportOptions &options = {}`：
     ```cpp
     static void ExportUVPolyline(TriMeshType &mesh,
                                  const char *pathSVG,
                                  const char *pathPNG,
                                  QImage &SVGTxt,
                                  float scaleVal,
                                  const parafashion_tex::SourceUVs &sourceUVs,
                                  const QImage &sourceTexture,
                                  float penwidth = 2,
                                  float boundSize = 15,
                                  float fontsize = 7,
                                  const parafashion::PatternExportOptions &options = {});
     ```
   - 另提供便利重載 `ExportUVPolyline(..., sourceUVs, sourceTexture, options)` 轉呼叫預設筆寬／縫份／字高。

---

#### [MODIFY] `include/pattern_texture.h` & `src/pattern_texture.cpp`
1. 將 `embedPatternTexture()` 與內部 `bakePattern()` / `patternPoint()` 改為接收 `const parafashion::PatternToSvgTransform &xform`（取代原本容易漂移的分散參數 `double scale, QPointF shift, QSize canvas`）：
   ```cpp
   QPointF patternPoint(const TraceMesh::FaceType &face, int corner,
                        const parafashion::PatternToSvgTransform &xform)
   {
       const auto &uv = face.cWT(corner).P();
       double svgX = 0.0;
       double svgY = 0.0;
       xform.mapWtToSvg(uv.X(), uv.Y(), svgX, svgY);
       return QPointF(svgX, svgY);
   }
   ```
2. `bakePattern()` 重心座標插值對正／負三角形面積皆不變（`wb = cross(local, c-a)/area`、`wc = cross(b-a, local)/area`），補充註解明確記錄此性質。
3. `sampleTexture()` 與 `drawTexturedPattern()` 維持不變（已分別正確對應 `QImage` top-down 與 OpenGL `+Y` up）。

---

#### [MODIFY] `lib/garment-flattening/include/param/export_pattern.h` *(Editable submodule)*
1. 在 `createPatternLine()` 中改用 `std::llround` 並於 `co.AddPath` 前正規化 `ClipperLib::Orientation(clipOutline) == true`。
2. 在 `savePattern(const Eigen::MatrixXd &V_2d, const Eigen::VectorXi &bnd, double allowance_size, bool mirror_horizontal = false)` 中：
   - 改在原本 `+Y` 向上的 `V_2d` 空間計算 `outline` 與 `allowance`（移除原本錯誤的 `-V_2d`）；
   - 寫出 SVG 座標與計算 `viewBox` 時，顯式套用 `+Y`-up → `+Y`-down 轉換：`(mirror_horizontal ? -x : x, -y)`。

---

#### [MODIFY] `Parafashion.pro` & `CMakeLists.txt`
- 將 `include/pattern_coords.h` 加入 `Parafashion.pro` 的 `HEADERS` 清單（與 CMake 保持同步）。
- 在 `CMakeLists.txt` 新增兩個測試目標：`test_pattern_coords`（純數學／轉換測試）與 `test_svg_orientation`（端對端 SVG/PNG/Clipper/OpenGL 方向與鏡像驗證）。

---

### Phase 2: "Mirror Pattern (Inside)" UI Checkbox & Documentation

#### [MODIFY] `src/myglwidget.cpp`
1. 在全域匯出狀態區（緊鄰 `modelUnit`）新增狀態變數：
   ```cpp
   bool mirrorPatternExport = false;
   ```
2. 在 `InitBar()` 區塊四（`Model Unit` 下方、`Generate SVG` 上方）新增 AntTweakBar 勾選框：
   ```cpp
   TwAddVarRW(barFashion, "MirrorPattern", TW_TYPE_BOOLCPP, &mirrorPatternExport,
              " label='Mirror Pattern (Inside)' help='Horizontally mirror exported SVG/PNG patterns to show the garment inner (wrong) side for tracing onto fabric.' ");
   ```
3. 在 `DoGenerateSVG()` 中組裝 `parafashion::PatternExportOptions` 並記錄清楚的 log：
   ```cpp
   parafashion::PatternExportOptions exportOptions;
   exportOptions.mirrorHorizontal = mirrorPatternExport;
   {
       std::ostringstream oss;
       oss << "Exporting SVG with model unit: "
           << parafashion::modelUnitLabel(modelUnit)
           << " (scale to mm: " << scale << "), orientation: "
           << (exportOptions.mirrorHorizontal ? "mirrored/inside (wrong-side)"
                                              : "outer (right-side)");
       parafashion_log::logInfo(oss.str());
   }
   SvgExporter<TraceMesh>::ExportUVPolyline(deformed_mesh,
                                            pathPatch.c_str(),
                                            pathPatchPNG.c_str(),
                                            SVGTxt,
                                            scale, sourceUVs, txt_image,
                                            exportOptions);
   ```
   - `SaveData()` 會呼叫 `DoGenerateSVG(ProjM)`，因此自動沿用勾選狀態，且不改動 `_patch.obj`、`_UV.txt` 與 `patch_UV_#.obj`。
   - 右下角 `GLDrawSVGLayout` 透過既有 `uploadQImageTexture2D(layoutTxtIdx, SVGTxt)` 顯示最新匯出的 `SVGTxt`。

---

#### [MODIFY] `README.md` & `docs/left-panel-parameters.md`
- 補充 **`Mirror Pattern (Inside)`** 勾選框的用途、預設值、適用情境（正面數碼印花 vs. 傳統布料反面劃粉裁剪）與作用範圍說明。

---

## Verification Plan

### Automated Tests

#### [NEW] `tests/test_pattern_coords.cpp`
純 C++ 單元測試（無需 X11/Qt）：
- 驗證 `PatternToSvgTransform::fromPatternMmBounds` 在 `m` / `cm` / `mm` 三種單位下的畫布尺寸、留白邊界與零裁切。
- **Phase 1（`mirrorHorizontal = false`）**：
  - `WT.Y` 較大（上方）→ `svgY` 較小（畫布頂部）；
  - `WT.X` 較大（右側）→ `svgX` 較大（畫布右側）；
  - 非對稱 L 形多邊形邊長、面積與相對角度完全守恆（1:1 mm）。
- **Phase 2（`mirrorHorizontal = true`）**：
  - `WT.Y` 較大 → `svgY` 仍較小（保持頭朝上、腳朝下）；
  - `WT.X` 較大 → `svgX` 變小（嚴格水平鏡像）；
  - 精確對稱等式：`x_mirrored + x_normal == 2 * margin + (maxXMm - minXMm)` 且 `y_mirrored == y_normal`；
  - 畫布寬高在鏡像前後完全一致。

#### [NEW] `tests/test_svg_orientation.cpp`
端對端 `SvgExporter<TraceMesh>::ExportUVPolyline` 測試（使用 `QT_QPA_PLATFORM=offscreen` 或 `xvfb-run`）：
- 建立帶非對稱 4 象限色塊紋理（左上紅、右上綠、左下藍、右下黃）與正手性 `WT` 的測試網格，以及包含「反向繞序多邊形」與「內孔」的多片測試案例：
  1. **Phase 1（`mirrorHorizontal = false`）**：
     - 解析輸出 `.svg` `<path>` 頂點，驗證上方頂點位於較小 `y`、右側頂點位於較大 `x`；
     - 驗證縫份外框（`boundSize = 15`）面積嚴格大於裁片面積，且原裁片所有頂點皆嚴格落在縫份外框內部（包含反向繞序輸入測試）；
     - 驗證 `<text>` 縫合標籤全部位於 `[0, W] × [0, H]` 內且位置與轉換後座標一致；
     - 讀取輸出 `_patch.png`，取樣 4 象限像素顏色，確認為**左上紅、右上綠、左下藍、右下黃**；
     - 驗證 `prepareTextureForGL(SVGTxt)` 掃描線第 0 列（OpenGL `t=0` 底部）為左下藍／右下黃、頂列（`t=1` 頂部）為左上紅／右上綠，證實 `GLDrawSVGLayout` 預覽同步正向。
  2. **Phase 2（`mirrorHorizontal = true`）**：
     - 解析輸出 `.svg` `<path>` 頂點，確認頭仍朝上、左右精確鏡像；
     - 驗證縫份外框依然嚴格向外擴展且面積與未鏡像模式一致；
     - 讀取輸出 `_patch.png`，取樣 4 象限像素顏色，確認為**左上綠、右上紅、左下黃、右下藍**（正向垂直 + 水平鏡像）；
     - 確認 `<text>` 標籤不含 `scale(-1, 1)` 等倒字變換（字元正向可讀），且中心座標已同步鏡像。
  3. **1:1 mm 實體尺度回歸**：
     - 檢查 `<svg width="<W>mm" height="<H>mm" viewBox="0 0 <W> <H>">` 在兩種模式下皆維持 `1.0 ± 0.005 mm/unit` 與正確面積比。

#### 執行命令
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target parafashion test_unit_scale test_stage_logger test_texture_loading test_pattern_coords test_svg_orientation test_svg_scale_match
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

### Manual / Visual Verification
1. 使用 Issue #3 復現資料集 `data/texture_diagnostic_test/wet_3d_painted.obj` 執行 `Batch Process` + `Generate SVG`：
   - **未勾選 `Mirror Pattern (Inside)`**：確認 `FRONT`、`BELLY`、`UP ^` 箭頭與所有 12 個標籤皆正向可讀、肩胸在上方、腿踝在下方，與 3D 外表面及 OpenGL 2D UV 視圖一致；右下角 `GLDrawSVGLayout` 亦正向顯示。
   - **勾選 `Mirror Pattern (Inside)`**：再按一次 `Generate SVG`（不需重跑 `Batch Process`），確認裁片維持肩胸在上、腿踝在下，但整體左右鏡像（對應模型裡側／布料背面），縫合數字標記仍正向可讀。
   - 針對兩種模式產出的 `.svg` 執行 `./build/test_svg_scale_match data/texture_diagnostic_test/wet_3d_painted.obj <output.svg> m`，確認皆通過 `1:1 mm` 面積與邊界檢核。
