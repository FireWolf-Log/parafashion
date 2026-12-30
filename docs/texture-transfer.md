# Parafashion 貼圖轉移架構：即時預覽與 SVG/PNG 匯出說明

本文件說明 **Parafashion** 如何將輸入 3D 服裝網格的原始貼圖（UV 與漫反射影像）正確轉移至對稱化、切版與攤平後的 2D 版型上，並詳細解釋**為何「即時畫面預覽」與「SVG / PNG 最終匯出」採用不同策略**，以及使用者實際操作時可能觀察到的細微差異。

- **相關文件**：
  - 演算法原理與實作架構：[algorithm-principles.md](algorithm-principles.md)
  - 左側控制面板參數說明：[left-panel-parameters.md](left-panel-parameters.md)
  - 輸入網格規範與建議：[input-mesh-guide.md](input-mesh-guide.md)
  - Issue #2 實作計畫：[plans/issue-2-cross-island-uv-plan.md](plans/issue-2-cross-island-uv-plan.md)

> **主要參考原始碼**：`include/pattern_texture.h`、`src/pattern_texture.cpp`、`include/svg_exporter.h`、`src/myglwidget.cpp`、`include/symmetrizer.h`、`tests/test_texture_projection.cpp`。

---

## 1. 問題背景：為什麼原本會出現洋紅撕裂與背面透色？

把 3D 衣服的貼圖展開成平面圖檔時，為了減少變形，3D 模型上的貼圖通常會被剪成好幾塊不相連的「布片（**UV 島 / UV Chart**）」，平鋪在同一張貼圖圖集（**Texture Atlas**）中，各塊之間留有空白或底色縫隙（**Gutter**，例如診斷資料集 `wet_3d_painted_atlas.png` 的螢光洋紅棋盤格）。

當 Parafashion 執行以下任一處理時，重劃後的三角面頂點往往會落在原始 UV 縫線的兩側：
- **對稱模式（`Symmetric Model` 開啟）**：`Symmetrizer::SymmetrizeDeformedMesh()` 沿 `X = 0` 切半並鏡射重建網格，使鏡射側與中線附近出現橫跨原始 UV 縫線的三角面。
- **非對稱模式（`Symmetric Model` 關閉）**：`Parafashion::TracePatch()` 的奇異點分割與路徑平滑（`SmoothBeforeRemove`）會微調原本正好在 UV 縫線上的頂點位置，使其滑過縫線。

舊版 `parafashion_tex::projectSourceUVs()` 存在兩個根本問題：

1. **跨 UV 島三角面線性內插撕裂**：
   原本是把一個三角面的三個角點各自獨立找最近的原始面、再各自取 UV。若同一個三角面的兩個角點落在「A 島」，另一個角點落在「B 島」（或同一個 UV 島內像袖筒／褲管／省道這類**同島自縫**的兩端），繪圖時對三個角點做直線漸層內插，就會把整條跨過圖集縫隙與無關區域的像素全部掃進來，在畫面上拉出明顯的洋紅或錯色條紋。
2. **忽略面朝向導致背面誤吸（Backface Snapping）**：
   舊版只看 3D 歐氏距離最小，沒有確認原始面與目標面的法向量是否朝向同一側（`sourceFace.N · targetFace.N > 0`）。在腋下、衣摺或雙層貼近區域，角點可能誤吸到距離稍近但其實背對著的內側／對側三角面，造成背面透色。

---

## 2. 設計取捨：為何不直接切網格？為何採「雙路徑架構」？

### 2.1 不能直接沿貼圖縫線切割 `deformed_mesh`

若直接把 `deformed_mesh` 沿著原始貼圖縫線再切細，會破壞下游求解器與匯出資料的拓撲不變量：
- `Symmetrizer`（`include/symmetrizer.h`）對半邊／完整網格的頂點數、面數與鏡射偏移有嚴格斷言。
- 縫線對齊映射（`VertToVert`）依賴各裁片子網格的頂點索引。
- 匯出的 `_patch.txt` 與 `_UV.txt` 必須與 `deformed_mesh.face` 維持 1:1 對應。

### 2.2 雙路徑設計（即時預覽優先速度、最終匯出優先正確性）

為了在不改動 `deformed_mesh` 拓撲、不增生額外幾何的前提下，同時兼顧**互動操作流暢度**與**打版輸出的製作精度**，Parafashion 採用雙路徑架構（方案 C）：

```mermaid
flowchart TD
    S["textureSource (對齊後的原始 3D 網格 + 原始 UV)"] --> IDX["SourceSurfaceIndex<br/>(有效源面、單位法向量、UV 連續圖、<br/>Chart ID、同島自縫標記、GridStaticPtr)"]
    T["deformed_mesh (處理後 3D + 攤平 2D WT)"] --> PREV["即時預覽路徑<br/>projectSourceUVs(source, target)"]
    T --> EXP["SVG / PNG 匯出路徑<br/>ExportUVPolyline(..., &textureSource)"]
    IDX --> PREV
    IDX --> EXP

    PREV --> P1{"3 個角點是否屬於<br/>同一局部 UV 連續區？"}
    P1 -- "是" --> P2["保留法向量感知的精確角點 UV"]
    P1 -- "否 (跨島 / 跨自縫)" --> P3["以重心所屬面為種子做局部 UV 連續 BFS<br/>將跨縫角點收斂至種子所屬島的縫線邊界"]
    P2 --> GL["3D 視窗與 2D drawTexturedPattern<br/>(零額外三角面、零洋紅撕裂、零背面透色)"]
    P3 --> GL

    EXP --> E1{"textureSource != nullptr?"}
    E1 -- "否 (相容舊呼叫)" --> E2["沿用 sourceUVs 線性內插"]
    E1 -- "是" --> E3{"3 角點與重心皆落在<br/>同一平坦源面？"}
    E3 -- "是 (精確快速路徑)" --> E4["對該單一源面做線性 UV 內插"]
    E3 -- "否 (跨縫 / 重劃 / 曲面)" --> E5["逐像素還原 3D 座標 P = wa*P0 + wb*P1 + wc*P2<br/>局部 AABB 剪枝的法向量感知查詢<br/>(超界則回退完整網格精確查詢)"]
    E2 --> PNG["逐像素精確 _patch.svg & _patch.png"]
    E4 --> PNG
    E5 --> PNG
```

---

## 3. 即時預覽 vs. SVG/PNG 匯出對照

| 項目 | 即時預覽（3D 視窗 & 2D UV 預覽） | 最終匯出（`Generate SVG` / `Save Data`） |
| :--- | :--- | :--- |
| **核心函式** | `parafashion_tex::projectSourceUVs()` + OpenGL / `drawTexturedPattern()` | `SvgExporter::ExportUVPolyline()` → `embedPatternTexture()` → `bakePattern(..., &textureSource)` |
| **設計目標** | 互動即時性、維持原始三角面數（`0` 額外三角面） | 製作級正確性、跨縫處逐像素精確 |
| **背面防護** | 兩階段法向量感知查詢（優先 `sf.N · tf.N > 0`，局部限距搜尋失敗才安全回退） | 相同法向量感知準則 |
| **跨島／跨自縫處理** | 以三角面重心為基準鎖定單一局部 UV 連續區域，將落到別的 UV 島或自縫對側的角點收斂到該區邊界 | 不依賴角點 UV 線性內插；每個像素先用重心座標還原 3D 表面位置，再直接重投影回原始 `textureSource` 取色 |
| **跨島洋紅撕裂** | **零撕裂**（絕不掃過圖集縫隙） | **零撕裂**（絕不掃過圖集縫隙） |
| **背面透色** | **零背面誤吸** | **零背面誤吸** |
| **跨縫邊緣視覺特性** | 少數跨縫三角面的「對側半邊」會輕微壓縮／貼齊在該島的縫線邊緣 | **逐像素精確**，縫線兩側圖案完整銜接、無壓縮或拉扯 |
| **實測耗時**（`wet_3d_painted.obj`） | **`~16–19 ms`**（每次拓撲更新只算一次） | 整套 SVG+PNG 匯出約 **`8.5–9.3 s`**（含 16MP `4000×3962` 烘焙、Base64 PNG 編碼與 Qt SVG 光柵化） |

> **使用者必讀：為什麼即時預覽和匯出的 PNG 在縫線處可能有一點點不同？**
> 在 3D／2D 即時視窗中，為了保持互動操作流暢且不改動網格三角面數，少數正好跨過原始貼圖縫線的三角面會被強制留在同一個 UV 島內顯示。這能徹底消除洋紅撕裂與背面透色，但細看縫線邊緣時，該三角面的局部邊緣可能會有一點點「拉扯／壓扁」感。
> 這屬於**刻意設計的即時預覽取捨**；只要點擊 **`Generate SVG`** 或 **`Save Data`**，匯出的 `_patch.svg` 與 `_patch.png` 會針對每一個像素直接回到原始 3D 表面重新查色，呈現完整、無變形、逐像素精確的貼圖結果。

---

## 4. 關鍵實作細節（`src/pattern_texture.cpp`）

1. **`SourceSurfaceIndex`（不改動 `const TraceMesh`）**：
   - 建立 `SourceFaceEntry` 陣列，快取每面的 3D 頂點、wedge UV、預計算單位幾何法向量與 AABB，並以 generation-counter `EntryMarker` 搭配 `vcg::GridStaticPtr<SourceFaceEntry, Scalar>`，完全無需修改輸入 `source` 的 VCG face mark 或依賴預先計算的 `f.cN()`／`FFAdj`。
   - **退化面容錯**：建索引時自動略過 `IsD()`、面積為零（`crossSqNorm <= 1e-30`）或含非有限 UV 的源面，避免單一退化三角面導致整件衣服貼圖轉移失敗。
   - **UV 連續圖與同島自縫偵測**：依 3D 共享邊建立 UV 連續鄰接表 `uvAdj_`（兩端 wedge UV 差皆 `<= 1e-5`）並以 BFS 分派 `chartId`；同時對所有共享邊與共享頂點記錄 UV 不連續對面關係 `seamOpposite_`。若某張 `chartId` 內存在指向同 `chartId` 的 `seamOpposite_`，則標記 `chartHasSelfSeam_[cid] = true`（精確涵蓋袖筒、褲管閉合縫與省道切口）。
2. **兩階段法向量感知查詢（`findClosestNormalAware`）**：
   - **Pass 1**：無約束空間網格查詢取得最近面 `eAny`。若目標面無有效法向或 `eAny->normal · targetNormal > 0`，立即回傳（涵蓋絕大多數查詢）。
   - **Pass 2**：僅當 Pass 1 命中背面時，在受限半徑 `normalMaxDist = min(maxDistance, max(4 * dAny, 2 * localScale, 0.05 * bboxDiag))` 內執行正向篩選查詢。若局部確實不存在正向面（例如 > 90° 尖銳摺角），安全回退至 `eAny`，避免吸到遠處無關布面。
3. **局部 UV 連續區域收集（`collectLocalUvPatch`）**：
   - 以目標面重心對應的 `seed` 為起點沿 `uvAdj_` 做受限 BFS（上限 `1024` 面，絕不跨過任何 UV 縫線邊）。
   - 對含同島自縫的 chart，額外封鎖所有已造訪面的 `seamOpposite_`（包含共享縫線頂點的對側三角面），並套用 3D 累積路徑距離與 UV 跳躍防護，防止 BFS 繞過圓筒背面或省道尖端誤抓縫線對側。
4. **逐像素 3D 表面重投影烘焙（`bakePattern`）**：
   - 當 `textureSource == nullptr` 時保留既有線性內插路徑，維持 100% 向後相容。
   - 當傳入 `textureSource` 時：
     - **單一平坦源面快速路徑**：若目標面 3 個角點與重心皆落在同一個源面且貼合誤差 `<= 1e-4 * avgEdgeLen`，直接對該源面線性內插（數學上與逐像素投影完全等價）。
     - **一般逐像素重投影**：對每個覆蓋像素將重心座標夾限於 `>= 0` 並重新正規化（避免掃描線 `-1e-9` 邊界容差造成外插），還原 3D 點 `p3d`，優先測試上一像素命中面 `lastHit` 並以 AABB 平方距離下界剪枝局部正向候選面；若最小距離超出 `margin`（或無局部正向候選），自動回退呼叫 `findClosestNormalAware(p3d, ...)`，確保結果與全網格精確查詢一致。

---

## 5. 實測驗證數據（`wet_3d_painted.obj`）

以 [`data/texture_diagnostic_test/wet_3d_painted.obj`](../data/texture_diagnostic_test/wet_3d_painted.obj)（`10` 個 UV 島、`2048×2048` 圖集含 `16 px` 邊緣外擴與螢光洋紅縫隙，原始 `max_UV_edge = 0.05828`）執行完整 `BatchProcess`（`UVMode = PMCloth`、`Model Unit = m`）與 `SvgExporter::ExportUVPolyline`（可由 `QT_QPA_PLATFORM=offscreen ./build/test_texture_projection --full-batch` 重現）：

| 指標 | 修正前（Issue #2 基線） | 修正後（雙路徑架構） |
| :--- | :---: | :---: |
| **對稱模式** 投影 UV 邊長 `> 0.12` 之面數 | `412 / 2622` (`15.7%`) | **`0 / 2622`**（`maxUvEdge = 0.0586`） |
| **對稱模式** 誤吸背面角點數 (`sf.N · tf.N < 0`) | `18 / 7866` | **`0 / 7866`** |
| **對稱模式** 匯出 PNG 螢光洋紅縫隙像素數（`4000×3962`） | `170,044` | **`0`** |
| **非對稱模式** 投影 UV 邊長 `> 0.12` 之面數 | `371 / 2474` (`15.0%`) | **`0 / 2474`**（`maxUvEdge = 0.0753`） |
| **非對稱模式** 誤吸背面角點數 (`sf.N · tf.N < 0`) | `25 / 7422` | **`0 / 7422`** |
| **非對稱模式** 匯出 PNG 螢光洋紅縫隙像素數（`4000×3811`） | `137,316` | **`0`** |

---

## 6. 輸入前提與職責邊界

### 輸入網格前提
- **單張漫反射貼圖**：目前每個模型支援單張貼圖（`txt.png` 或 `.mtl` 中的首張 `map_Kd`），多材質模型需事先烘焙成單張圖集。
- **一致朝外的法向量**：法向量感知查詢依賴源網格與目標網格具備一致的朝外法向量（`sourceFace.N · targetFace.N > 0`）；若輸入網格局部法向翻轉，可能導致該處改採回退或誤選對側。
- **有限 UV 座標**：初始載入階段（`loadSourceUVs()`）仍要求所有原始 UV 為有限數值（非 `NaN` / `Inf`）。
- **退化面容錯範圍**：`projectSourceUVs()` 與 `bakePattern()` 會安全略過零面積源面，但為了下游方向場與攤平求解器穩定，輸入網格仍應維持零退化三角面（詳見 [input-mesh-guide.md](input-mesh-guide.md)）。

### 職責邊界（非本機制涵蓋範圍）
- **Issue #3**：SVG／PNG 畫布垂直翻轉或座標鏡射屬於 2D 畫布座標系問題，與本貼圖轉移機制獨立。
- **Issue #4**：逐步執行 `MakeMeshSymmetric(SaveStep=true)` 時未同步更新 `texture_projection_source` 屬於互動流程狀態同步問題。
- **Issue #5**：非對稱模式 `PMCloth` 在極端區域產生 2D 翻轉／重疊三角面屬於攤平求解器問題。
- **Issue #6**：依 `Textured` 核取方塊決定是否於 SVG 匯出嵌入貼圖屬於 UI 匯出開關控制（且本實作透過結尾預設參數 `textureSource = nullptr` 維持完整相容）。
