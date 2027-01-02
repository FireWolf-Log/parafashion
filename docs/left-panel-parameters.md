# Parafashion 左側控制面板參數完整說明

本文件詳細解釋 **Parafashion** 左側控制面板（`parafashion menu`，由 **AntTweakBar** 建立）中的每一個參數、開關、下拉選單與按鈕，並依據實際原始碼紀錄預設值、作用機制、調參建議與實作細節。

- **定義位置**：`src/myglwidget.cpp` 的 `InitBar()`（面板寬度約為視窗寬度的 `1/5`、高度為視窗高度的 `80%`，位於視窗左上角 `x = 10, y = 30`）。
- **結構總覽**：面板以 3 條分隔線分為 **4 個區塊**，共 **50 個常駐控制項** + **1 個條件編譯控制項**（`Use Frames`，需啟用 `MULTI_FRAME` 才會出現）。
- **分支範圍**：本文件對應目前分支 `feat/unit-handling`，包含本 fork 新增的 **`Symmetric Model`** 與 **`Model Unit`**。
- **相關文件**：輸入網格與匯出規格請參閱 [input-mesh-guide.md](input-mesh-guide.md)；貼圖轉移雙路徑架構（即時預覽 vs. SVG/PNG 匯出）請參閱 [texture-transfer.md](texture-transfer.md)。

> **主要參考原始碼**：`src/myglwidget.cpp`、`src/pattern_texture.cpp`、`include/pattern_texture.h`、`include/parafashion.h`、`include/field_computation.h`、`include/smooth_field_directional.h`、`include/parametrizer.h`、`include/animation_manager.h`、`include/svg_exporter.h`、`include/unit_scale.h`、`lib/xfield_tracer/tracing/patch_tracer.h`、`lib/xfield_tracer/tracing/patch_manager.h`、`lib/xfield_tracer/tracing/tracer_interface.h`、`lib/garment-flattening/src/param/multi_patch_param.cpp`、`lib/garment-flattening/src/param/cloth_param.cpp`、`lib/garment-flattening/src/param/bary_optimizer.cpp`、`lib/garment-flattening/src/param/metrics.cpp`、`lib/vcglib/vcg/complex/algorithms/parametrization/distortion.h`、`configs/final_config.json`。

---

## 完整參數速查表（依面板由上到下順序）

| # | 區塊 | 介面名稱 | 型別 | 預設值 | 物理量／單位 | 一句話說明 |
|---:|---|---|---|---:|---|---|
| 1 | 顯示／動畫／著色 | `Draw Mode` | Enum | `Smooth` | — | 3D 網格著色與線框顯示模式 |
| 2 | 顯示／動畫／著色 | `Draw 3D Mesh` | Bool | `true` | — | 顯示或隱藏整個 3D 場景 |
| 3 | 顯示／動畫／著色 | `Draw UV Mesh` | Bool | `false` | — | 顯示或隱藏已展開的 2D UV 裁片 |
| 4 | 顯示／動畫／著色 | `Textured` | Bool | `false` | — | 在 3D 與 2D UV 上顯示載入的貼圖 |
| 5 | 顯示／動畫／著色 | `Rotate` | Bool | `false` | — *(僅視角每幀 `0.4°`)* | 讓 3D 模型繞 `+Y` 軸自動旋轉 |
| 6 | 顯示／動畫／著色 | `Field Anim Mode` | Enum | `Field Anim None` | 視覺化：主曲率各向異性／動態伸縮比（無因次） | 多影格動畫時的視覺化場模式 |
| 7 | 顯示／動畫／著色 | `Animate` | Bool | `false` | — | 循環播放多影格動畫 |
| 8 | 顯示／動畫／著色 | `CurrentFrame` | Int | `-1` | — *(影格索引)* | 手動切換到指定動畫影格 |
| 9 | 顯示／動畫／著色 | `Color Distortion` | Button | — | 視覺化：線應變 $\varepsilon$／形變能（無因次） | 依目前 `UV Mode` 計算並著色形變／應變分布 |
| 10 | 顯示／動畫／著色 | `Color Patch` | Button | — | — | 依裁片 ID（Patch）分散上色 |
| 11 | 顯示／動畫／著色 | `Color None` | Button | — | — | 將網格表面設為純白色 |
| 12 | 顯示／動畫／著色 | `Draw Deformed` | Bool | `true` | — | 顯示主處理網格與裁片邊界 |
| 13 | 顯示／動畫／著色 | `Draw Reference` | Bool | `true` | — | 顯示參考網格（預設橘黃色） |
| 14 | 顯示／動畫／著色 | `Draw Field` | Bool | `false` | — | 顯示十字方向場與奇異點 |
| 15 | 顯示／動畫／著色 | `Draw Symm Plane` | Bool | `false` | — | 顯示 `X = 0` 對稱基準平面 |
| 16 | 顯示／動畫／著色 | `Draw Constraints` | Bool | `true` | — | 以粗紅線顯示特徵／手繪縫線約束 |
| 17 | 核心打版流程 | `Symmetric Model` | Bool | `true` | — *(幾何對稱假設)* | 是否啟用 `X = 0` 雙邊對稱處理 *(fork 新增)* |
| 18 | 核心打版流程 | `Symmetrize Deformed` | Button | — | — | 單步執行對稱化與手繪約束套用 |
| 19 | 核心打版流程 | `Field Mode` | Enum | `Curvature` | 模型開關（內部依主曲率 $\kappa$，$L^{-1}$） | 十字方向場計算模式 |
| 20 | 核心打版流程 | `Compute Field` | Button | — | — | 單步計算方向場並顯示 |
| 21 | 核心打版流程 | `Match Valence` | Bool | `false` | — | 強制裁片角點數等於期望價數 |
| 22 | 核心打版流程 | `Patch Mode` | Enum | `Avg T-Junctions` | — | 移除縫線時對 T 字接縫的拆分策略 |
| 23 | 核心打版流程 | `Max Corners` | Int | `8` | — | 單一裁片允許的最大角點數 |
| 24 | 核心打版流程 | `Allow SelfGlue` | Bool | `true` | 結構開關（可展曲面單片包覆，無單位） | 允許裁片自我縫合（如圓筒袖、褲管） |
| 25 | 核心打版流程 | `Allow Darts` | Bool | `false` | 結構開關（依高斯曲率 $K$，$L^{-2}$） | 允許產生省道（未貫穿裁片的局部切口） |
| 26 | 核心打版流程 | `Dart Interval` | Int | `3` | — *(演算法切分段數)* | 縮短省道時將縫線切分成幾等分逐段嘗試 |
| 27 | 核心打版流程 | `Trace Paths` | Button | — | — | 單步追蹤縫線並分區裁片 |
| 28 | 核心打版流程 | `Boundary Tolerance` | Double | `0.03` | **相對間距比例（無因次；換算後為長度 $L$）** | 2D UV 排版時各裁片之間的間距比例 |
| 29 | 核心打版流程 | `UV Mode` | Enum | `Cloth` | 材料／變形本構模型（無單位） | 選擇 2D 展開演算法 |
| 30 | 核心打版流程 | `Dart Continuity` | Bool | `true` | 縫合相容性開關（省道弧長／對稱誤差，長度 $L$） | 布料展開時約束省道兩側對稱與等長 |
| 31 | 核心打版流程 | `Seams Continuity` | Bool | `true` | 縫合相容性開關（縫線長度／對位誤差，長度 $L$） | 布料展開時聯合最佳化相鄰裁片縫線一致性 |
| 32 | 核心打版流程 | `Parametrize Deformed` | Button | — | — | 單步執行 2D 展開並開啟 UV 預覽 |
| 33 | 批次進階控制 | `Rem Symmetry` | Bool | `false` | — | 批次處理後自動嘗試移除對稱中線縫線 |
| 34 | 批次進階控制 | `Check Stress` | Bool | `true` | 應變檢查開關（超標面積 $L^2$） | 追蹤與合併縫線時是否檢查應變上限 |
| 35 | 批次進階控制 | `Simplify to Test` | Bool | `false` | — *(試算加速重網格)* | 應變測試前先簡化重網格化副本以加速試算 |
| 36 | 批次進階控制 | `Max Compression` | Double | `-0.05` | **壓縮線應變下限 $\varepsilon_{\min}$（無因次，小數／`%`）** | 允許的最大壓縮應變下限（`-5%`） |
| 37 | 批次進階控制 | `Max Tension` | Double | `0.05` | **拉伸線應變上限 $\varepsilon_{\max}$（無因次，小數／`%`）** | 允許的最大拉伸應變上限（`+5%`） |
| 38 | 批次進階控制 | `Sample Rate` | Double | `1.0` | — *(演算法採樣比例)* | 迴圈縫線追蹤的起點採樣比例 `(0, 1]` |
| 39 | 批次進階控制 | `Priority Mode` | Enum | `Blend` | — | 新增候選縫線時的追蹤優先策略 |
| 40 | 批次進階控制 | `Check UV Inters` | Bool | `true` | 幾何可行性開關（平面布片無自交，無單位） | 縮短省道時檢查周邊是否發生 UV 自交 |
| 41 | 批次進階控制 | `Smooth Before Remove` | Bool | `true` | — | 最終移除縫線前先平滑縫線邊界 |
| 42 | 批次進階控制 | `Check T Junction` | Bool | `true` | — | 移除縫線前是否阻擋中段含 T-Junction 的路徑 |
| 43 | 批次進階控制 | `Final Removal` | Bool | `true` | — | 完成切分後是否執行多餘縫線精簡移除 |
| 44 | 批次進階控制 | `Use Frames` | Bool | `false` | 多姿勢動態變形開關（無單位） | 多姿勢聯合展開 *(需 `#ifdef MULTI_FRAME` 編譯)* |
| 45 | 批次進階控制 | `Batch Process` | Button | — | — | 一鍵執行完整自動打版流程 |
| 46 | 批次進階控制 | `Remove Along Symmetry` | Button | — | — | 手動嘗試移除 `X = 0` 中線上的縫線 |
| 47 | 單位／匯出／除錯 | `Model Unit` | Enum | `m` | **長度單位／空間尺度（`mm` / `cm` / `m`）** | 宣告輸入 3D 模型單位供 SVG 1:1 輸出 *(fork 新增)* |
| 48 | 單位／匯出／除錯 | `Generate SVG` | Button | — | 內建實體輸出尺寸（`mm`：縫份 `15`、線寬 `2` 等） | 匯出 `_patch.svg`、`_patch.png` 與 `_patch.txt` |
| 49 | 單位／匯出／除錯 | `Save Data` | Button | — | 同 `Generate SVG` | 匯出所有結果檔（OBJ、UV、Patch、SVG、PNG） |
| 50 | 單位／匯出／除錯 | `Save Debug Patches` | Button | — | — | 逐片匯出獨立 3D 與 UV OBJ 檔 |
| 51 | 單位／匯出／除錯 | `Test Colorization` | Button | — | 視覺化：高斯曲率 $K$（$L^{-2}$，依名次映射） | 依高斯曲率上色並輸出 `TestCol.ply`（開發測試） |

---

## 具實際物理意義的參數總覽（物理量與單位）

面板上的 51 個控制項中，多數屬於視覺化顯示、拓撲策略或演算法加速開關；**真正對應實際物理量、材料行為或實體成衣製造尺度**的參數可分為以下三類（下文以 $L$ 表示輸入模型的空間長度單位，即 `Model Unit` 所宣告的 `mm`、`cm` 或 `m`）：

### 一、直接具數值物理量與單位的參數（4 項）

| # | 參數名稱 | 對應物理量 | 數學定義（依實作） | 單位與量綱 | 關鍵物理與實作說明 |
|---:|---|---|---|---|---|
| 36 | **`Max Compression`** | **壓縮線應變下限**（Compressive linear / engineering strain, $\varepsilon_{\min}$） | `Cloth`：$\varepsilon_u = \frac{L_{2\text{D},u}}{L_{3\text{D},u}} - 1$、$\varepsilon_v = \frac{L_{2\text{D},v}}{L_{3\text{D},v}} - 1$<br>`Conformal`/`Arap` 試算：三邊平均 $1 - \frac{L_{2\text{D},\text{scaled}}}{L_{3\text{D}}}$ | **無因次**（$\text{m}/\text{m}$）；以小數輸入，對應百分比（預設 `-0.05` = `-5%`） | 實質為**應變（Strain）**而非應力（Stress，Pa），系統不含楊氏模數 $E$。在 `Cloth` 中負值代表 2D 展開長度短於 3D 曲面長度（布料穿著時需受拉）。 |
| 37 | **`Max Tension`** | **拉伸線應變上限**（Tensile linear / engineering strain, $\varepsilon_{\max}$） | 同上 | **無因次**（$\text{m}/\text{m}$）；以小數輸入，對應百分比（預設 `0.05` = `+5%`） | 同樣為**應變（Strain）**上限。在 `Cloth` 試算的收斂判定（`ClothParam::constraintSatisfied`）中，同時作為對稱區間 `(-Max Tension, +Max Tension)` 的門檻。 |
| 47 | **`Model Unit`** | **空間長度單位／比例尺**（Length unit / spatial scale） | 1 模型座標單位 $\mapsto \{1, 10, 1000\}\text{ mm}$ | **長度 $L$**：`mm`（$10^{-3}\text{ m}$）、`cm`（$10^{-2}\text{ m}$）、`m`（SI 基本單位） | 決定 2D UV 座標與真實物理世界之間的尺度對應，直接控制 SVG 1:1 實體列印／雷切尺寸與毫米標註比例。 |
| 28 | **`Boundary Tolerance`** | **裁片排版相對邊距比例**（換算為 2D 平面實體間距） | $\text{AbsDelta} = \sqrt{A} \times \text{param\_boundary}$<br>（$A$ 為全部裁片 2D 總面積） | 參數本身為**無因次比例**；換算後的 `AbsDelta` 為**長度 $L$**（與 `Model Unit` 同單位） | 排版時將每片 2D 包圍盒向外擴張 `AbsDelta`；實務上需預留足夠實體間距，以免 `Generate SVG` 外擴雙側各 `15 mm` 縫份後裁片彼此重疊。 |

> **命名提醒（Strain vs. Stress）**：介面上的 `Check Stress`、`Max Compression`、`Max Tension` 雖借用了力學中的應力／拉壓術語，但原始碼全程僅計算幾何長度變化比例——即**無因次線應變（Engineering Strain, $\varepsilon = \Delta L / L$）**，並未建立力（$\text{N}$）或應力（$\text{Pa}$ / $\text{N}\cdot\text{m}^{-1}$）的本構換算。

### 二、控制物理模型、材料特性與實體縫製條件的開關／模式（9 項）

以下控制項本身為布林開關或模式選單（**控制項本身無單位**），但決定演算法採用的物理假設或內部約束的物理量：

| # | 參數名稱 | 對應物理意義 | 內部涉及的物理量與單位 |
|---:|---|---|---|
| 34 | **`Check Stress`** | 是否在裁片合併時強制執行布料應變容限 | 線應變 $\varepsilon$（無因次）；違規程度以超標面積總和 $2A_{\text{violated}}$（面積 $L^2$）量測 |
| 29 | **`UV Mode`** | 選擇展開所採用的材料變形本構模型：`Cloth`（梭織各向異性：經緯向抗伸、斜向可剪）、`Arap`（各向同性近似剛體彈性）、`Conformal`（純保角、允許面積伸縮） | `Cloth`：經緯線應變 $\varepsilon_u, \varepsilon_v$（無因次）；`Arap`：變形能密度 $\frac{1}{2}\big((\sigma_1-1)^2+(\sigma_2-1)^2\big)$（無因次）；`Conformal`：局部夾角不變（角度 $\text{rad}$ 畸變為 0） |
| 30 | **`Dart Continuity`** | 真實車縫省道時的物理幾何相容性（省道兩邊等長且對稱，縫合後平整無皺） | 省道對應邊之 2D 位置／弧長誤差（**長度 $L$**，權重 `dart_sym_coeff` 無因次） |
| 31 | **`Seams Continuity`** | 真實車縫相鄰裁片時的縫線長度與曲線互補一致性（避免多餘吃勢或對位錯位） | 縫線長度差 `Seam length error` 與反演對位誤差 `Reflectability error`（**長度 $L$**，終端機註記單位為 `m`，權重 `seam_coeff` 無因次） |
| 19 | **`Field Mode`** | 決定縫線是否順應曲面的主曲率方向（及多姿勢褶皺方向） | **主曲率** $\kappa_1, \kappa_2$（量綱 $L^{-1}$，如 $\text{m}^{-1}$），內部正規化為無因次曲率各向異性 $\in [0, 1]$ |
| 25 | **`Allow Darts`** | 允許在高雙曲率區域以局部切口（省道）釋放平面展開應變 | **高斯曲率** $K = \kappa_1 \kappa_2$（量綱 $L^{-2}$，如 $\text{m}^{-2}$），用以決定省道縮短優先序 |
| 24 | **`Allow SelfGlue`** | 允許圓筒／錐面等可展曲面以單片布料包覆後自我縫合（如袖子、褲管） | 幾何可展性與閉合縫合條件（無單位） |
| 40 | **`Check UV Inters`** | 確保實體布片在 2D 裁床平面上不發生自交重疊（實體可裁剪性） | 2D 輪廓非自交拓撲條件（無單位） |
| 44 | **`Use Frames`** | 考量人體動態活動時的多組 3D 姿勢變形，聯合求解單一 2D 裁片 | 多姿勢 3D 座標（**長度 $L$**）與各姿勢下之經緯線應變（無因次） |

### 三、視覺化與匯出動作涉及的物理量與固定物理尺寸（非可調參數）

- **視覺化分析工具**：
  - **`Color Distortion`（#9）**：依 `UV Mode` 顯示經緯向線應變 $\varepsilon$（無因次，對應 `[Max Compression, Max Tension]`）、ARAP 能量密度（無因次）或平均邊長相對畸變（無因次）。
  - **`Field Anim Mode`（#6）**：`Field Anim Curv` 顯示正規化主曲率各向異性（源自 $\kappa_1, \kappa_2$，單位 $L^{-1}$）；`Field Anim Stretch/Compress` 顯示相對靜止態的 Jacobian 動態拉伸／壓縮比（$\lambda \ge 1$ 為 $\lambda - 1$、$\lambda < 1$ 為 $1 - 1/\lambda$，無因次）。
  - **`Test Colorization`（#51）**：計算並依名次著色頂點高斯曲率 $K = \kappa_1 \kappa_2$（單位 $L^{-2}$）。
- **SVG 實體匯出內建固定尺寸**（`Generate SVG` #48 / `Save Data` #49，定義於 `include/svg_exporter.h`，單位皆為 **`mm`**，無法由面板調整）：
  - 縫份外擴寬度（`boundSize`）：**`15 mm`**
  - 裁片與縫份輪廓線寬（`penwidth`）：**`2 mm`**
  - 縫合對位編號字高（`fontsize`）：**`7 mm`**
  - 縫合對位標記間距（`fontsize * 4`）：**`28 mm`**
  - 畫布四周留白（`margin = max(30, boundSize + fontsize*3 + penwidth*2)`）：預設 **`40 mm`**（下限 `30 mm`）
- **其餘控制項**：如顯示開關、攝影機自動旋轉（`Rotate` 每幀遞增 `0.4°` 僅為視角展示）、角點上限、T-Junction 拆分策略、採樣率、重網格加速與除錯匯出等，均屬 UI 呈現或幾何演算法控制，**不對應實際物理量**。

---

## 區塊一：顯示、動畫與著色（#1–#16）

此區塊僅控制畫面呈現、多影格動畫播放與著色模式，**不會改變打版演算法或輸出幾何**。

### 1. `Draw Mode`
- **變數／型別**：`drawmode`（`vcg::GLW::DrawMode`，Enum）
- **預設值**：`Smooth`
- **選項**：
  - `Smooth`：平滑法線著色，適合觀察曲面連續性與整體輪廓。
  - `Per Points`：僅繪製頂點點雲，適合檢查頂點分布密度。
  - `FlatWire`：平面著色並疊加三角形線框，適合檢查拓撲、細長三角形與切線走向。
  - `Flat`：純平面著色（無平滑插值、無線框），適合直接判斷單一三角面法線與折痕。
- **運作說明**：同時套用於 `deformed_mesh` 與 `reference_mesh` 的 OpenGL 繪製。

### 2. `Draw 3D Mesh`
- **變數／型別**：`draw3D`（Bool）
- **預設值**：`true`
- **運作說明**：3D 場景顯示總開關，會同時隱藏或顯示 `deformed_mesh`、`reference_mesh`、方向場、對稱平面。
- **版面互動細節**：
  - 同時開啟 `Draw 3D Mesh` 與 `Draw UV Mesh`（且已完成參數化）時：3D 模型置中，2D UV 縮放顯示於視窗右上角；若已執行過 `Generate SVG` / `Save Data`，PNG 版面預覽會顯示於右下角。
  - 關閉 `Draw 3D Mesh` 且開啟 `Draw UV Mesh` 時：2D UV 裁片會居中放大顯示，便於仔細檢查裁片形狀與縫線。

### 3. `Draw UV Mesh`
- **變數／型別**：`drawParam`（Bool）
- **預設值**：`false`（執行 `Parametrize Deformed` 或 `Batch Process` 後自動設為 `true`）
- **運作說明**：控制是否繪製已展開的 2D UV 裁片與其邊界線。若尚未完成參數化（`parametrized == false`），開啟也不會顯示內容。

### 4. `Textured`
- **變數／型別**：`textured`（Bool）
- **預設值**：`false`
- **運作說明**：當系統成功載入貼圖（優先搜尋模型同目錄的 `txt.png`，其次解析 `.obj` 對應 `.mtl` 中的 `map_Kd`）時，啟用本選項會在 3D 網格與 2D UV 預覽上繪製貼圖。若未載入貼圖則無視覺效果。
- **即時預覽與匯出的差異**：經過對稱化或切版平滑後，3D 與 2D 即時預覽透過 `parafashion_tex::projectSourceUVs()` 以**法向量感知 + 單 UV 島限制**快速重算角點 UV（不增生額外三角面），因此能完全避免跨島圖集縫隙撕裂與背面透色；但對少數正好跨過原始 UV 縫線的三角面，即時視窗在縫線邊緣可能呈現輕微的局部貼圖壓縮／拉扯。最終製作等級的逐像素精確貼圖請使用 **`Generate SVG`**（或 **`Save Data`**）匯出，詳見 [texture-transfer.md](texture-transfer.md)。

### 5. `Rotate`
- **變數／型別**：`do_rotate`（Bool）
- **預設值**：`false`
- **運作說明**：開啟後啟動定時器，讓 3D 視角中的模型繞 `+Y` 軸持續自動旋轉（每次更新遞增 `alpha = 0.4°`）。

### 6. `Field Anim Mode`
- **變數／型別**：`FAnimMode`（`FieldAnimMode`，Enum）
- **預設值**：`Field Anim None`
- **物理量與單位**：視覺化模式選擇（本身無單位）；`Field Anim Curv` 顯示正規化主曲率各向異性（無因次，源自主曲率 $\kappa_1, \kappa_2$，單位 $L^{-1}$），`Field Anim Stretch/Compress` 顯示相對靜止態的 Jacobian 動態拉伸／壓縮比（$\lambda \ge 1$ 為 $\lambda - 1$、$\lambda < 1$ 為 $1 - 1/\lambda$，無因次）。
- **選項**：
  - `Field Anim None`：僅更新每影格頂點位置並維持目前基礎著色（裁片色或形變色）。
  - `Field Anim Curv`：每影格繪製主曲率方向場，並依曲率各向異性（`ColorByAnisotropy()`）做灰階著色（依第 90 百分位截斷）。
  - `Field Anim Stretch/Compress`：每影格繪製相對於靜止態的 Jacobian 拉伸／壓縮方向場，並依拉伸壓縮量（`ColorByStretch()`）做灰階著色。
- **前提**：必須於啟動命令列傳入第 3 個參數 `frames_txt`（`hasFrames == true`）且開啟 `Animate` 才會生效。

### 7. `Animate`
- **變數／型別**：`do_anim`（Bool）
- **預設值**：`false`
- **運作說明**：啟動或停止多影格動畫循環播放（`curr_frame = (curr_frame + 1) % NumFrames()`）。無載入 `frames_txt` 時無作用。

### 8. `CurrentFrame`
- **變數／型別**：`selectedF`（Int）
- **預設值**：`-1`
- **運作說明**：手動切換至指定動畫影格編號；程式會自動對總影格數取餘數（`selectedF % AManager.NumFrames()`）。當數值為 `0` 時會呼叫 `RestoreRPos()` 還原回靜止姿勢。無載入 `frames_txt` 時無作用。

### 9. `Color Distortion`
- **回呼／函式**：Button → `ColorByArapDist` → `DoColorByDistortion()`
- **前提**：需先完成參數化（`parametrized == true`），否則直接返回。
- **物理量與單位**：視覺化無因次變形指標——`Cloth` 顯示經／緯向最大絕對值之有號線應變 $\varepsilon$（無因次，常以 `%` 表示）、`Arap` 顯示 ARAP 能量密度 $\frac{1}{2}\big((\sigma_1 - 1)^2 + (\sigma_2 - 1)^2\big)$（無因次，$\ge 0$）、`Conformal` 顯示平均相對邊長畸變 `EdgeDist`（無因次，$\ge 0$）。
- **運作說明**：依目前選擇的 `UV Mode` 計算每個三角面的形變量，再平均至頂點（per-vertex）並以藍–綠–紅漸層上色，同時在畫面底部顯示色條圖例：
  - `UV Mode == Cloth`：呼叫 `SetQasClothDistorsion()`，計算每個三角面的 `StretchU` 與 `StretchV`，取絕對值較大者保留正負號。
  - `UV Mode == Arap`：使用 `vcg::tri::Distortion::ARAPDist`。
  - `UV Mode == Conformal`：使用 `vcg::tri::Distortion::EdgeDist`。
  - 顏色範圍：`<= Max Compression` 塗純藍、`>= Max Tension` 塗純紅，中間線性插值，並在終端機印出 `MinV` / `MaxV`。完成後會還原面原本儲存的 Patch ID（`face.Q()`）。
- **實作細節提醒**：`GLDrawLegenda()` 繪製底部色條右側文字標籤時，誤將 `max_compression` 的絕對值印成 `% Tension`（若將 `Max Compression` 與 `Max Tension` 設為不同絕對值，右側標籤文字會顯示左側數字）；**但網格實際著色邏輯仍然正確地分別採用 `max_compression` 與 `max_tension`**。

### 10. `Color Patch`
- **回呼／函式**：Button → `ColorByPatch` → `DoColorByPatch()`
- **運作說明**：將 `colored_distortion` 設回 `false`（關閉形變色條與 per-vertex 著色），重新對分區 ID 做一致性整理（`MakePartitionOnQConsistent`），並依裁片編號（`face.Q()`）分散隨機上色。

### 11. `Color None`
- **回呼／函式**：Button → `ColorByNone`
- **運作說明**：將 `deformed_mesh` 所有三角面顏色設為純白色 `(255, 255, 255, 255)`，方便單純檢視線框、方向場或約束紅線。
- **實作細節提醒**：此按鈕不會自動將 `colored_distortion` 設回 `false`。若先前按過 `Color Distortion`（處於 per-vertex 著色模式），須先按一次 `Color Patch` 切回 per-face 著色，再按 `Color None` 才會顯示純白。

### 12. `Draw Deformed`
- **變數／型別**：`drawDefMesh`（Bool）
- **預設值**：`true`
- **運作說明**：控制是否繪製主處理網格（命令列第 1 個模型）及其裁片邊界線與約束邊。

### 13. `Draw Reference`
- **變數／型別**：`drawRefMesh`（Bool）
- **預設值**：`true`（執行 `Batch Process` 後自動設為 `false`）
- **運作說明**：控制是否繪製參考網格（命令列第 2 個參數；若未指定，則複製第 1 個網格並著橘黃色 `(255, 185, 15)`）。

### 14. `Draw Field`
- **變數／型別**：`drawfield`（Bool）
- **預設值**：`false`（執行 `Compute Field` 後自動設為 `true`）
- **運作說明**：顯示 3D 網格上的十字方向場（`GLDrawFaceField`，線段比例 `0.007`）與奇異點（`GLDrawSingularity`）。適合檢查曲率場是否平滑、奇異點是否落在合理位置（例如肩線、腋下或胸點）。

### 15. `Draw Symm Plane`
- **變數／型別**：`drawSymmetryPlane`（Bool）
- **預設值**：`false`
- **運作說明**：繪製紅色半透明的 `X = 0`（YZ）對稱基準平面（`Symmetrizer::SymmPlane()`）。在對稱模式下可用來肉眼確認服裝中線是否已正確對齊 `X = 0`。

### 16. `Draw Constraints`
- **變數／型別**：`drawConstraints`（Bool）
- **預設值**：`true`
- **運作說明**：以線寬 `10` 的粗紅線繪製網格上的尖銳特徵與使用者透過 `Space` + 左鍵拖曳手繪的縫線約束邊（`GLDrawSharpEdges`）。

---

## 區塊二：對稱化、方向場、縫線追蹤與單步展開（#17–#32）

此區塊對應 Parafashion 核心管線的四個階段，可逐一按按鈕單步測試，也可調整參數後在區塊三按 **`Batch Process`** 一次執行。

### 17. `Symmetric Model` *(本 fork 新增)*
- **變數／型別**：`PFashion.symmetric_model`（Bool）
- **預設值**：`true`
- **運作說明**：決定是否將輸入模型視為沿 `X = 0` 平面雙邊對稱的服裝。
  - **勾選 `[x]`（預設）**：呼叫 `SymmetrizeDeformedMesh()` 對模型進行剛性對齊、沿 `X = 0` 切割、保留 `+X` 半邊執行方向場計算與縫線追蹤，最後鏡像回完整網格。適合左右對稱的服裝（T 恤、褲子、裙子、連身衣）。
  - **取消 `[-]`**：略過切割與鏡像，直接將完整 `deformed_mesh` 複製為工作網格進行計算與展開；同時停用 `Rem Symmetry` 與 `Remove Along Symmetry`。適合天然非對稱模型（手套、單邊設計服裝、不對稱掃描網格）。
- **注意事項**：取消勾選後，由於追蹤與展開是處理完整網格而非半邊，計算量會明顯增加，建議控制適當的三角面數。

### 18. `Symmetrize Deformed`
- **回呼／函式**：Button → `SymmetrizeDeformed` → `DoSymmetrize()`
- **運作說明**：單步執行 `PFashion.MakeMeshSymmetric(GPath.PickedPoints)`，完成對稱化處理並套用使用者手繪的約束路徑（若有載入多影格動畫，會同步更新投影基底 `UpdateProjectionBasis()`）。若 `Symmetric Model` 為 `false`，會印出訊息並跳過。

### 19. `Field Mode`
- **變數／型別**：`PFashion.FMode`（`FieldMode`，Enum）
- **預設值**：`Curvature`
- **物理量與單位**：模型選擇（本身無單位）；曲率相關模式依據 3D 曲面**主曲率 $\kappa_1, \kappa_2$（單位 $L^{-1}$，如 $\text{m}^{-1}$）**計算主方向與正規化各向異性（無因次 $\in [0, 1]$）。
- **選項**：
  - `Curvature Only`：僅使用 `DirectionalFieldSmoother::InitByCurvature(mesh, 3)`（3-ring 鄰域）估算主曲率方向，**不進行方向場平滑**，並依曲率各向異性為模型上色。適合單純觀察原始曲率品質。
  - `Boundary Only`：設定 `alpha_curv = 0`、`curv_thr = 0`，完全忽略表面曲率，僅對齊服裝開孔邊界（領口、袖口、下擺）與硬約束後平滑插值十字場。適合曲面吵雜或曲率場雜訊嚴重時的備案。
  - `Curvature`（預設）：設定 `alpha_curv = 1000`、`curv_thr = 0.3`，同時對齊開孔邊界、硬約束以及高曲率各向異性區域，再以 PolyVector 平滑求解 4-RoSy 十字場。
  - `Curvature Frames`：使用 `AnimationManager` 聚合所有動畫影格的曲率資訊（`curv_thr = 0.5`、`alpha_curv = 1000`），讓縫線順應動態變形的摺皺方向；若影格數 `< 2`，會印出警告並自動退回 `Curvature`。

### 20. `Compute Field`
- **回呼／函式**：Button → `SmoothField` → `DoSmoothField()`
- **運作說明**：單步執行 `PFashion.ComputeField()`（在 `Symmetric Model` 開啟時對半邊網格計算再鏡像複製方向場），並自動開啟 `Draw Field` 顯示方向場與奇異點。若有載入多影格動畫會同步更新投影基底。

### 21. `Match Valence`
- **變數／型別**：`PFashion.match_valence`（Bool）
- **預設值**：`false`
- **運作說明**：控制 `PatchTracer` 是否強制要求每塊裁片的實際角點數等於由場論計算的期望價數（`ExpectedValence`）。
- **調參建議**：此選項承襲自四邊形重網格化（Quad Remeshing）的嚴格條件。服裝打版不需要每個裁片都是標準四邊形，維持 **`false`** 可大幅減少不必要的過度切分。

### 22. `Patch Mode`
- **變數／型別**：`PFashion.PMode`（`PatchMode`，Enum）
- **預設值**：`Avg T-Junctions`
- **選項**（控制移除多餘縫線階段如何處理交叉點與 T 字接縫）：
  - `Min T-Junctions`：`PreRemoveStep = true`、`split_on_removal = false`。只嘗試整條移除完整路徑，**不**在交叉點拆分，產出的 T-Junction 最少、縫線較連貫，但部分可合併的裁片可能無法合併。
  - `Avg T-Junctions`（預設）：`PreRemoveStep = true`、`split_on_removal = true`。先執行整條預移除，再於交叉點拆成子路徑繼續嘗試移除，兼顧縫線整潔與裁片簡化程度。
  - `All T-Junctions`：`PreRemoveStep = false`、`split_on_removal = true`。跳過預移除，直接拆分後逐段移除，最積極合併裁片但可能產生較多 T-Junction。
- **實作細節**：若區塊三的 `Final Removal` 設為 `false`，`PreRemoveStep` 會被強制覆寫為 `false`。

### 23. `Max Corners`
- **變數／型別**：`PFashion.max_corners`（Int）
- **預設值**：`8`
- **運作說明**：設定 `PTr.MaxVal`（同時寫入 `PatchGeneralParameters::MaxAdmittable()`），代表單一裁片允許的最大角點（corner）數量。超過此上限的裁片會被判定為 `HighCorners` 並進一步切分。
- **調參建議**：數值調小（如 `4–6`）會讓裁片形狀更規則但裁片數量增加；數值調大（如 `8–12`）允許更複雜的多邊形大裁片。

### 24. `Allow SelfGlue`
- **變數／型別**：`PFashion.allow_self_glue`（Bool）
- **預設值**：`true`
- **物理量與單位**：布林結構開關（無單位）；對應可展曲面（如圓柱、圓錐狀袖管與褲管）以單一實體布片捲繞並自我縫合的打版結構條件。
- **運作說明**：允許單一裁片在 3D 空間中「自我縫合」（即 `AllowSelfGluedPatch`）。例如圓筒形的袖子或褲管，只要沿著內側剪開一條母線就能攤平為單一 2D 裁片（不需強制切成前後兩片）。
- **調參建議**：開啟通常能大幅減少多餘的縱向接縫，更貼近真實成衣製版；若希望得到全對稱的獨立前後片，可嘗試關閉後比較結果。

### 25. `Allow Darts`
- **變數／型別**：`PFashion.use_darts`（Bool）
- **預設值**：`false`
- **物理量與單位**：布林結構開關（無單位）；開啟後以頂點**高斯曲率 $K = \kappa_1 \kappa_2$（量綱 $L^{-2}$，如 $\text{m}^{-2}$）**決定省道優先序，透過局部切口釋放不可展雙曲面攤平時的布料應變。
- **運作說明**：是否允許產生「省道」（Darts，即一端連到裁片邊界、另一端終止於裁片內部的局部切口，如西裝或洋裝上的收腰／胸省）。開啟後：
  - 追蹤流程會改用 `RecursiveProcessWithDarts` / `RecursiveProcessForTexturingWithDarts`。
  - 系統會用 `igl::principal_curvature`（4-ring）計算每個頂點的高斯曲率（`PV1 * PV2`）作為省道移除優先序，並逐步將可合併的縫線縮短為省道。
- **調參建議**：貼身且曲率變化大的服裝（如緊身連衣裙、馬甲、潛水衣）開啟本項可明顯減少裁片總數；但計算時間會顯著增加。

### 26. `Dart Interval`
- **變數／型別**：`PFashion.dart_intervals`（Int）
- **預設值**：`3`
- **運作說明**：對應 `PTr.subInt`，**僅在 `Allow Darts` 開啟時生效**（以及手動執行 `Remove Along Symmetry` 時若開啟省道也會使用）。`SplitIntoIntervals()` 會把每條待縮短的縫線依 `round(PathNodes.size() / subInt)` 的間隔切成約 `Dart Interval` 等分，再逐段嘗試移除以控制省道長度。
- **調參建議**：數值越大（如 `4–6`），省道長度控制越細緻、有機會保留較短的省道，但測試次數與耗時會線性增加。

### 27. `Trace Paths`
- **回呼／函式**：Button → `TracePath` → `DoTracePath()`
- **運作說明**：單步執行 `PFashion.TracePatch()`，依據目前方向場與區塊二／三的所有追蹤參數完成縫線追蹤、裁片分區、邊界標記與分區上色。

### 28. `Boundary Tolerance`
- **變數／型別**：`PFashion.param_boundary`（Double）
- **預設值**：`0.03`
- **物理量與單位**：參數本身為**無因次相對比例**；經下方公式換算後得到的 `AbsDelta` 為 2D 排版外擴偏移**長度（量綱 $L$，與 `Model Unit` 相同，匯出 SVG 時換算為 `mm`）**，其中 $A$ 為全部裁片 2D 總面積（單位 $L^2$）。
- **運作說明**：控制 2D 排版（`PatchManager::ArrangeUVPatches`）時各裁片之間的最小間距比例。實際間距公式為：
  $$\text{AbsDelta} = \sqrt{A} \times \text{param\_boundary}$$
  其中 $A$ 為所有裁片的總 2D 面積。
- **調參建議**：本參數**不影響**單一裁片形狀或展開精度，只影響排版鬆緊。若匯出 SVG 外擴 `15 mm` 縫份後相鄰裁片的外框彼此重疊或標記擠在一起，請適度調大本值（例如 `0.05`–`0.10`）後重新按 `Parametrize Deformed` 或 `Batch Process`。

### 29. `UV Mode`
- **變數／型別**：`PFashion.UVMode`（`ParamMode`，Enum）
- **預設值**：`Cloth`
- **物理量與單位**：材料變形本構模型選擇（本身無單位）。`Cloth` 模擬梭織布料經緯向近乎不可伸長、斜向可剪切的各向異性行為；`Arap` 採各向同性剛性變形能（無因次）；`Conformal` 保持局部夾角（角度畸變 `0 rad`）但允許面積伸縮。
- **選項**：同時影響追蹤階段的應變品質測試（`MeshArapQuality`）與最終 2D 展開（`Parametrizer::Parametrize`）：
  - `Conformal`：保角映射（LSCM，保留局部角度但允許較大面積伸縮）。
  - `Arap`：As-Rigid-As-Possible 等距剛性展開（最終展開執行 `OptimizeUV_ARAP` 100 次迭代）。
    - *實作細節*：在追蹤階段的應變品質測試中，`PMArap` 僅呼叫 `InitializeArapWithLSCM` 做快速初始化（已註解掉 ARAP 迭代），與最終展開行為不同。
  - `Cloth`（預設）：論文核心的梭織布料各向異性展開模型，會將經緯紗向對齊 `+Y` 軸並模擬布料低伸展、允許斜向剪切的特性。於最終展開階段會呼叫 `finalParamMultiPatch()` 進行多裁片與省道聯合最佳化（最佳化權重讀取自 `../configs/final_config.json`，含 `max_iter`、`stretch_coeff`、`edges_coeff`、`dart_sym_coeff`、`seam_coeff` 等）。

### 30. `Dart Continuity`
- **變數／型別**：`PFashion.continuity_darts`（Bool）
- **預設值**：`true`
- **物理量與單位**：布林開關（無單位）；對應省道實體縫合時的**兩側弧長相等與對稱性幾何約束**（2D 位置誤差量綱為長度 $L$；最佳化權重 `dart_sym_coeff` 為無因次係數）。
- **運作說明**：**僅在 `UV Mode == Cloth` 且未啟用 `MULTI_FRAME` 的最終展開階段生效**。開啟時，系統會將省道頂點配對傳入 `finalParamMultiPatch()`，並以 `configs/final_config.json` 中的 `dart_sym_coeff`（預設 `100.0`）約束省道兩側切線對稱且等長，確保實體縫合時平整服貼。

### 31. `Seams Continuity`
- **變數／型別**：`PFashion.continuity_seams`（Bool）
- **預設值**：`true`
- **物理量與單位**：布林開關（無單位）；對應相鄰裁片實體車縫時的**縫線長度一致與對位幾何約束**（`measureSeamScore()` 輸出的 `Seam length error` 與 `Reflectability error` 量綱皆為長度 $L$，終端機註記單位預設為 `m`；權重 `seam_coeff` 為無因次係數）。
- **運作說明**：**僅在 `UV Mode == Cloth` 且未啟用 `MULTI_FRAME` 的最終展開階段生效**。開啟時，系統會將相鄰裁片共用的縫線頂點配對傳入 `finalParamMultiPatch()`，每次迭代透過 Procrustes 對齊計算目標位置，並以 `seam_coeff`（預設 `5.0`）約束兩片對應縫線的長度一致且曲線互補。

### 32. `Parametrize Deformed`
- **回呼／函式**：Button → `Parametrize` → `DoParametrize()`
- **運作說明**：單步執行 `PFashion.DoParametrize()` 與縫線折線萃取（`GetUVSeamsPolylines`），並自動開啟 `Draw UV Mesh` 顯示展開結果。若僅調整了 `Boundary Tolerance`、`UV Mode`、`Dart Continuity` 或 `Seams Continuity`，可直接按此鈕更新展開與排版，無需重新追蹤縫線。

---

## 區塊三：批次處理進階控制與執行（#33–#46）

此區塊主要控制 `Trace Paths` / `Batch Process` 的品質閾值、採樣與移除策略，並提供一鍵執行入口。

### 33. `Rem Symmetry`
- **變數／型別**：`PFashion.remove_along_symmetry`（Bool）
- **預設值**：`false`
- **運作說明**：控制 `Batch Process` 在完成 `TracePatch()` 之後、進入最終展開之前，是否自動呼叫 `RemoveOnSymmetryPathIfPossible()` 嘗試移除 `X = 0` 對稱中線上的縫線（以合併左右兩半，例如將左右前片合成一整片前片）。
- **前提**：只有在 `Symmetric Model` 同時為 `true` 時才會執行。

### 34. `Check Stress`
- **變數／型別**：`PFashion.check_stress`（Bool）
- **預設值**：`true`
- **物理量與單位**：布林開關（無單位）；介面雖稱為 Stress，但實作實際檢查的是**無因次線應變 $\varepsilon$** 是否超出 `[Max Compression, Max Tension]`，並將超標三角面累積為**違規面積 $2A_{\text{violated}}$（`vcg::DoubleArea`，量綱 $L^2$）**。
- **運作說明**：控制追蹤與縫線移除時是否啟用 `MeshArapQuality` 應變檢查函式（`PTr.check_quality_functor`）。
  - 開啟時：每合併一條縫線或縮短一段省道，都會試算該裁片的 2D 展開；若應變超出 `[Max Compression, Max Tension]` 或發生自交（`Cloth` 模式），會回傳違規面積（大於 0）以拒絕該次移除。
  - 關閉時：僅依拓撲與角點條件簡化裁片，完全忽略布料應變。
- **實作細節**：必須滿足 `Max Compression < Max Tension` 才會寫入 `check_quality_functor`。

### 35. `Simplify to Test`
- **變數／型別**：`PFashion.remesh_on_test`（Bool）
- **預設值**：`false`
- **運作說明**：開啟後，在追蹤階段每次呼叫 `MeshArapQuality` 試算裁片應變前，會先對測試用臨時副本執行 `Remesh(m)`（目標邊長為平均邊長 `2×` 的 5 次 Isotropic Remeshing）。
- **影響與建議**：**不會修改最終輸出裁片的解析度**，僅用來加速高面數網格在追蹤階段的反覆展開試算；但因簡化可能造成細微幾何與應變估計誤差，中低面數模型（`< 10,000` 面）建議維持 `false`。

### 36. `Max Compression`
- **變數／型別**：`PFashion.max_compression`（Double）
- **預設值**：`-0.05`（即 `-5%`）
- **物理量與單位**：**允許的最大壓縮線應變下限（Engineering linear strain, $\varepsilon_{\min}$），無因次（$\text{m}/\text{m}$）**，以小數表示（`-0.05` = `-5%`）。
  - 在 `Cloth` 模式（`metrics.cpp`）中，每個三角面沿經緯向 $(U, V)$ 的應變定義為 $\varepsilon_u = \frac{L_{2\text{D},u}}{L_{3\text{D},u}} - 1$、$\varepsilon_v = \frac{L_{2\text{D},v}}{L_{3\text{D},v}} - 1$（負值表示 2D 展開長度短於 3D 曲面長度）。
  - 在 `Conformal` / `Arap` 試算（`EdgeComprStretch`）中，為三邊平均 $1 - \frac{L_{2\text{D},\text{scaled}}}{L_{3\text{D}}}$（同樣為無因次線應變，但正負號定義與 `Cloth` 相反）。
  - 注意：實質物理量為**應變（Strain）**而非應力（Stress，Pa），不含材料楊氏模數。
- **運作說明**：允許的布料最大壓縮應變下限（應設為**負值**或 `0`）。
  - 在 `MeshArapQuality` 中：面或邊的應變 `< Max Compression` 會被計入超標面積。
  - 在 `Color Distortion` 中：對應色條的藍色端點（`<= Max Compression` 塗純藍）。
- **調參建議**：彈性針織布可放寬（如 `-0.10`）以減少裁片數量；無彈性平織布或紙樣請收緊（如 `-0.02` 到 `-0.05`）。

### 37. `Max Tension`
- **變數／型別**：`PFashion.max_tension`（Double）
- **預設值**：`0.05`（即 `+5%`）
- **物理量與單位**：**允許的最大拉伸線應變上限（Engineering linear strain, $\varepsilon_{\max}$），無因次（$\text{m}/\text{m}$）**，以小數表示（`0.05` = `+5%`），定義與 `Max Compression` 相同（正值表示 2D 展開長度長於 3D 曲面長度）。
  - 在 `Cloth` 試算中，`ClothParam::constraintSatisfied()` 會先以對稱區間 `(-Max Tension, +Max Tension)` 判斷是否直接達標；僅在未達標時才分別比對 `Max Compression` 與 `Max Tension` 計算違規面積。
- **運作說明**：允許的布料最大拉伸應變上限（應設為**正值**或 `0`）。
  - 在 `Cloth` 品質測試中：同時作為 `ClothParam(V, F, error)` 的目標容許誤差上限。
  - 在 `MeshArapQuality` 中：面或邊的應變 `> Max Tension` 會被計入超標面積。
  - 在 `Color Distortion` 中：對應色條的紅色端點（`>= Max Tension` 塗純紅）。
- **注意事項**：必須大於 `Max Compression`，否則 `TracePatch()` 不會啟用應變檢查設定。

### 38. `Sample Rate`
- **變數／型別**：`PFashion.sample_rate`（Double）
- **預設值**：`1.0`
- **合法範圍**：`(0, 1]`（程式碼含 `assert(sample_ratio > 0)` 與 `assert(sample_ratio <= 1)`，**設為 `0` 或大於 `1` 會觸發中止**）。
- **運作說明**：追蹤閉合迴圈縫線時，起點採樣數為 `clamp(vert.size() * sample_rate, MIN_SAMPLES, MAX_SAMPLES)`（其中 `MIN_SAMPLES = 50`、`MAX_SAMPLES = 1000`）。
- **調參建議**：調小（如 `0.2–0.5`）能加快追蹤速度，但候選迴圈縫線變少，可能得到較不理想的切割位置。

### 39. `Priority Mode`
- **變數／型別**：`PFashion.PrioMode`（`PriorityMode`，Enum）
- **預設值**：`Blend`
- **選項**（決定追蹤時新增候選縫線的順序）：
  - `Blend`（預設）：同時混合邊界連線與閉合迴圈（`TraceBorderAndLoops`）。
  - `Loop`：優先追蹤閉合迴圈縫線（`TraceLoops`），再連接既有開孔邊界（`JoinBoundaries`）。
  - `Border`：優先從開孔邊界互相連接（`JoinBoundaries`），再追蹤閉合迴圈。

### 40. `Check UV Inters`
- **變數／型別**：`PFashion.CheckUVIntersection`（Bool）
- **預設值**：`true`
- **物理量與單位**：布林可行性開關（無單位）；對應實體裁片平鋪於 2D 裁布平面時不可自我重疊（non-self-overlapping）的物理製造約束。
- **運作說明**：主要用於 `Allow Darts` 模式下的 `RemoveDarts()` 階段：每次把縫線拆段並移除後，額外萃取周圍子網格並執行 `PatchManager::SelfOverlapUV(SubMesh)` 檢查是否產生 2D UV 自交重疊；若自交則將該段縫線復原回滾，並印出 `RESTORED FOR SELF INTERSECTION`。

### 41. `Smooth Before Remove`
- **變數／型別**：`PFashion.SmoothBeforeRemove`（Bool）
- **預設值**：`true`
- **運作說明**：在進入 `Final Removal`（移除多餘縫線）之前，是否先呼叫 `PTr.SmoothPatches(3, 0.5, ...)` 對裁片邊界進行 3 次平滑處理，使最終縫線更順暢、減少鋸齒折角。

### 42. `Check T Junction`
- **變數／型別**：`PFashion.check_T_junction`（Bool）
- **預設值**：`true`
- **運作說明**：在評估是否移除某條路徑時，若該路徑中段存在 T-Junction（`PathHasTJunction(IndexPath)`），開啟此項會直接禁止整條移除，避免破壞周圍裁片拓撲與邊界一致性。

### 43. `Final Removal`
- **變數／型別**：`PFashion.final_removal`（Bool）
- **預設值**：`true`
- **運作說明**：完成初步縫線追蹤與子區域求解後，是否執行多餘縫線精簡移除（含 `BatchRemovalOnMesh`、省道縮短 `RemoveDarts` 與自縫合合併）。
- **調參建議**：正常製版務必保持 **`true`**；設為 `false` 會保留追蹤階段產生的所有初始切線（裁片會非常細碎），僅適合用來觀察演算法的第一階段切分結果。

### 44. `Use Frames` *(條件編譯：`#ifdef MULTI_FRAME`)*
- **變數／型別**：`PFashion.useFrames`（Bool）
- **預設值**：`false`
- **物理量與單位**：布林開關（無單位）；啟用後將多組離散姿勢影格（無時間單位 `s`，各影格頂點座標單位為長度 $L$）的動態幾何變形納入同一次布料展開求解。
- **顯示條件**：預設 `CMakeLists.txt` 與 `Parafashion.pro` **未定義 `MULTI_FRAME`**，因此編譯出來的執行檔面板中通常**看不到此選項**。
- **運作說明**：若自行以 `-DMULTI_FRAME` 重新編譯，開啟此項會在 `Batch Process` 中從載入的動畫影格取樣多組姿勢，並呼叫 `multiplePosesParam()` 進行多姿勢聯合展開（考量穿著活動時的動態伸展）。

### 45. `Batch Process`
- **回呼／函式**：Button → `BatchProcess` → `DoBatchProcess()`
- **運作說明**：一鍵執行完整自動打版管線，依序執行：
  1. `RestoreInitMesh()`（重置回載入時狀態）
  2. `MakeMeshSymmetric(GPath.PickedPoints)`（依 `Symmetric Model` 切半鏡像或保留完整網格，並套用手繪約束）
  3. `ComputeField()`（計算方向場）
  4. `TracePatch()`（追蹤縫線與分區）
  5. 若 `Symmetric Model && Rem Symmetry`：執行 `RemoveOnSymmetryPathIfPossible()`
  6. `DoParametrize()`（執行 2D 展開、排版並萃取 UV 縫線）
- **完成後介面狀態變化**：自動設為 `Draw Deformed = true`、`Draw Reference = false`、`Draw UV Mesh = true`、`parametrized = true`，並更新著色與在終端機印出各階段耗時及 `#param calls`。

### 46. `Remove Along Symmetry`
- **回呼／函式**：Button → `RemoveAlongSymmetryLine`
- **運作說明**：手動在目前的追蹤結果上執行 `RemoveOnSymmetryPathIfPossible()`，尋找中點距離 `X = 0` 對稱平面小於 `0.0001` 的縫線嘗試移除（將左右兩側合併），接著自動重新執行 `DoParametrize()` 與 `DoColorByPatch()`。若 `Symmetric Model` 為 `false`，會印出訊息並跳過。

---

## 區塊四：單位設定、匯出與除錯工具（#47–#51）

### 47. `Model Unit` *(本分支 `feat/unit-handling` 新增)*
- **變數／型別**：`modelUnit`（`parafashion::ModelUnit`，Enum）
- **預設值**：`m`
- **物理量與單位**：**空間長度單位（Length unit，$L$）**，對應 SI 長度 `mm`（$10^{-3}\text{ m}$）、`cm`（$10^{-2}\text{ m}$）與 `m`（基本單位），用以定義輸入 3D 網格座標到實體毫米（`mm`）的尺度轉換倍率（`mm / model unit`）。
- **選項**：

  | 選項 | 轉成 SVG 毫米倍率 | 適用情境 |
  |---|---:|---|
  | `mm` | `1×` | 輸入 3D 模型座標本身即為毫米 |
  | `cm` | `10×` | 輸入 3D 模型座標為公分 |
  | `m` *(預設)* | `1000×` | 輸入 3D 模型座標為公尺 |

- **作用範圍**：僅影響 **`Generate SVG`** 與 **`Save Data`** 產出的 `_patch.svg` 與 `_patch.png`，切換後下次匯出立即生效，**無需重新載入或重新展開**。匯出的 `_patch.obj` 與 `_UV.txt` 仍維持輸入模型的原始座標單位。
- **1:1 實體尺寸輸出**：`fixSvgPhysicalDimensionsMm()` 會將 SVG 根標籤的 `width` / `height` 改寫為實際毫米值，覆寫 `QSvgGenerator` 預設的 72 DPI `pt`-to-`mm` 換算，確保 `1 SVG user unit = 1 mm`，方便直接 1:1 列印或雷切。
- **選錯單位的症狀**：由於 SVG 標註尺寸固定為毫米（線寬 `2 mm`、外擴縫份 `15 mm`、字高 `7 mm`、留白 `>= 30 mm`），選太小的單位會讓縫份與標籤文字相對裁片巨大無比，選太大則幾乎看不見線條與文字。建議開啟模型時對照終端機印出的 `Deformed mesh bbox size: (DimX, DimY, DimZ), diag=...` 確認實際單位。

### 48. `Generate SVG`
- **回呼／函式**：Button → `GenerateSVG` → `DoGenerateSVG()`
- **輸出檔案**（以去除副檔名的原檔路徑 `<stem>` 為前綴）：
  - `<stem>_patch.txt`：第 1 行為總面數，後續每行紀錄該面的裁片編號（`face.Q()`）。
  - `<stem>_patch.svg`：向量版型檔，內建固定物理輸出尺寸（單位皆為 **`mm`**）：原始裁片輪廓線寬 `2 mm`、外擴縫份輪廓 `boundSize = 15 mm`、縫合對位標記（`X` 與編號，字高 `7 mm`、沿縫線間距 `28 mm`），並自動計算涵蓋所有輪廓與文字的留白畫布（預設 `40 mm`，下限 `30 mm`）。若模型已載入貼圖（`HasTxt == true`），`DoGenerateSVG()` 會傳入對齊後的原始 3D 表面 `textureSource`，由 `parafashion_tex::bakePattern()` 對每個輸出像素執行**逐像素 3D 表面重投影（法向量感知）**再內嵌為 Base64 PNG 圖層，確保跨原始 UV 縫線處零撕裂、零背面透色且無即時預覽的縫線邊緣壓縮（詳見 [texture-transfer.md](texture-transfer.md)）。
  - `<stem>_patch.png`：從 SVG 渲染至最大 `4000 × 4000 px` 等比例縮放的白底預覽圖，並同步載入成為 3D 視窗右下角的版面預覽貼圖（當 `Draw 3D Mesh` 與 `Draw UV Mesh` 皆開啟時顯示）。

### 49. `Save Data`
- **回呼／函式**：Button → `SaveData`
- **輸出檔案**：完整匯出整套結果：
  1. 呼叫 `SaveDebugPatches()`，輸出各裁片獨立 3D/UV OBJ。
  2. `<stem>_patch.obj`（含對應 `.mtl`）：移除重複頂點並**加回原始中心平移 `CenterDef`** 的完整分區網格（保留 per-face 顏色與 wedge UV 座標）。
  3. 呼叫 `DoGenerateSVG()`，輸出 `<stem>_patch.txt`、`<stem>_patch.svg` 與 `<stem>_patch.png`。
  4. `<stem>_UV.txt`：第 1 行為總面數，後續每行以 `u0,v0;u1,v1;u2,v2` 紀錄每個三角面的三個 UV 頂點座標。

### 50. `Save Debug Patches`
- **回呼／函式**：Button → `SaveDebugPatches` → `PFashion.SaveDebugPatches(pathDef)`
- **輸出檔案**：為每一塊裁片分別輸出（注意此處直接接在**完整原檔路徑**後，保留原副檔名，如 `input.plypatch_3D_0.obj`）：
  - `<pathDef>patch_3D_<編號>.obj`：該裁片的 3D 網格。
  - `<pathDef>patch_UV_<編號>.obj`：將該裁片頂點座標替換為 `(U, V, 0)` 的 2D 網格，方便單獨用其他 3D 工具檢查各片幾何與 UV。

### 51. `Test Colorization`
- **回呼／函式**：Button → `TestCol` → `PFashion.ColorByConvexity()`
- **物理量與單位**：計算各頂點**高斯曲率 $K = \kappa_1 \kappa_2$（量綱 $L^{-2}$，如 $\text{m}^{-2}$）**，但著色採排序名次（無因次序數）映射。
- **運作說明**：開發測試用功能。以 4-ring `igl::principal_curvature` 計算 `half_def_mesh` 各頂點的高斯曲率（`PV1 * PV2`），依排序名次映射顏色並直接匯出 `TestCol.ply` 至目前工作目錄（**不會更新視窗內的畫面顯示**）。

---

## 常見使用情境與調參建議

| 使用情境 | 建議設定與操作流程 |
|---|---|
| **標準對稱服裝打版**（T 恤、褲、裙、連身衣） | 保持預設：`Symmetric Model = [x]`、`Field Mode = Curvature`、`UV Mode = Cloth`、`Allow SelfGlue = [x]`、`Check Stress = [x]` → 按 **`Batch Process`**。想合併左右前／後片時，勾選 `Rem Symmetry` 或事後按 **`Remove Along Symmetry`**。 |
| **非對稱模型**（手套、斜肩服裝、單邊配件） | 先取消 **`Symmetric Model`**（變 `[-]`）→ 按 **`Batch Process`**（不切半不鏡像，直接處理完整網格）。 |
| **高曲率貼身服裝減少裁片數** | 開啟 **`Allow Darts`**（視需求將 `Dart Interval` 設為 `3–5`）、保持 **`Check UV Inters = [x]`**；若需允許較大彈性變形，可適度放寬 `Max Compression` / `Max Tension`（例如 `-0.08` / `0.08`）。 |
| **高面數模型計算過慢** | 可開啟 **`Simplify to Test`**（僅加速試算不影響輸出）或適度調降 **`Sample Rate`**（例如 `0.3–0.5`，切勿為 `0`），並優先關閉 `Allow Darts` 確認基本切分後再視需求開啟。 |
| **確認應變與縫份是否足夠** | 按 **`Color Distortion`** 檢視紅藍熱圖；若匯出 SVG 外框重疊，調大 **`Boundary Tolerance`**（如 `0.05–0.10`）後重按 **`Parametrize Deformed`**。 |
| **輸出 1:1 實際毫米尺寸 SVG** | 先看終端機印出的 `Deformed mesh bbox size` 確認單位 → 將 **`Model Unit`** 設為對應的 `mm` / `cm` / `m` → 按 **`Generate SVG`** 或 **`Save Data`**（不必重跑 `Batch Process`）。 |

---

## 附錄：3D 視窗鍵盤與滑鼠互動

| 操作 | 功能說明 |
|---|---|
| **滑鼠拖曳／滾輪** | 旋轉、平移與縮放 3D 視角（VCG Trackball）。 |
| **按住 `Space` + 左鍵拖曳** | 在 3D 模型表面手繪指定縫線約束（`GPath.PickedPoints`）；放開滑鼠後會自動重跑 **`Batch Process`**。 |
| **滑鼠左鍵雙擊** | 移除點擊位置附近的自訂約束路徑（搜尋半徑為 `half_def_mesh.bbox.Diag() / 10`）；若成功移除會自動重跑 **`Batch Process`**。 |
| **`Q` / `W`** | `Q` 儲存目前攝影機視角（`trackView`）；`W` 還原至已儲存的視角。 |
| **`<` / `>`** | AntTweakBar 內建綁定於多個下拉選單（`Draw Mode`、`Field Anim Mode`、`Field Mode`、`Patch Mode`、`UV Mode`、`Priority Mode`）的增減快捷鍵；因多個選單共用同一組鍵，建議直接以滑鼠點選下拉選單避免誤觸。 |
