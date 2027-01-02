# Parafashion 演算法原理與實作架構解析

本文件整理 **Parafashion** 的整套演算法原理、程式架構分工、原始論文（*Computational Pattern Making from 3D Garment Models*, Pietroni et al., SIGGRAPH 2022, ACM TOG 41(4)）的核心貢獻、布料物理模型的真實邊界，以及為何將 `Max Compression` 或 `Max Tension` 設為 `0` 會導致切版與攤平結果崩壞。

- **文件定位**：配合實際程式碼（主專案 `parafashion` 及其子模組 `lib/xfield_tracer`、`lib/garment-flattening`）說明演算法背後的設計與實作細節，避免僅看論文摘要產生誤解。
- **相關文件**：
  - 左側控制面板參數與單位：[left-panel-parameters.md](left-panel-parameters.md)
  - 輸入網格規範與建議：[input-mesh-guide.md](input-mesh-guide.md)
  - 貼圖轉移雙路徑架構（即時預覽與 SVG/PNG 匯出）：[texture-transfer.md](texture-transfer.md)

> **主要參考原始碼**：`include/parafashion.h`、`include/symmetrizer.h`、`include/field_computation.h`、`include/parametrizer.h`、`src/myglwidget.cpp`、`configs/final_config.json`、`lib/xfield_tracer/tracing/patch_tracer.h`、`lib/xfield_tracer/tracing/patch_manager.h`、`lib/xfield_tracer/tracing/tracer_interface.h`、`lib/garment-flattening/include/param/cloth_param.h`、`lib/garment-flattening/src/param/cloth_param.cpp`、`lib/garment-flattening/include/param/bary_optimizer.h`、`lib/garment-flattening/src/param/bary_optimizer.cpp`、`lib/garment-flattening/src/param/multi_patch_param.cpp`、`lib/garment-flattening/src/param/metrics.cpp`、`lib/garment-flattening/src/param/param_utils.cpp`、`lib/garment-flattening/include/param/multiple_poses_param.h`。

---

## 1. 整體管線與兩大階段分工

執行 **`Batch Process`** 時，`Parafashion::BatchProcess()`（`include/parafashion.h` 第 1128–1246 行）會依序執行四個階段：

```mermaid
flowchart TD
    A["輸入 3D 單層服裝網格"] --> B["1. 對稱化與手繪約束 (MakeMeshSymmetric / Symmetrizer)"]
    B --> C["2. 十字方向場計算 (ComputeField / DirectionalFieldSmoother)"]
    C --> D["3. 切版與試誤搜尋 (TracePatch: PatchTracer + MeshArapQuality)"]
    D --> E{"對稱模型且開啟 Rem Symmetry?"}
    E -- "是" --> F["嘗試移除 X=0 中線縫線 (RemoveOnSymmetryPathIfPossible)"]
    E -- "否" --> G["4. 最終多裁片攤平與排版 (DoParametrize / Parametrizer::Parametrize)"]
    F --> G
    G --> H["multi_patch_param: finalParamMultiPatch (無應變上下限約束)"]
    H --> I["2D UV 排版 (ArrangeUVPatches) 與 SVG/OBJ 匯出"]
```

整套系統最關鍵的設計事實是：**「決定縫線怎麼切」與「實際攤平出 2D pattern」是完全拆開的兩階段**，兩者分工如下：

| 階段 | 對應函式／模組 | 核心目標 | 是否使用 `Max Compression` / `Max Tension` | 攤平器權重來源 |
|---|---|---|---|---|
| **切版階段（搜尋拓撲）** | `TracePatch()` → `PatchTracer` + `MeshArapQuality`（含選配 `RemoveOnSymmetryPathIfPossible()`） | 搜尋縫線與省道切法，讓每塊裁片試攤後的線應變盡量落在容許區間且無自交 | **有**（僅作事後通過／拒絕的**驗收門檻**） | `BaryOptimizer` 程式預設值（`stretch_coeff_ = 5.0`、`edges_coeff_ = 1.0`） |
| **最終攤平階段（輸出紙樣）** | `DoParametrize()` → `Parametrizer::Parametrize()` → `finalParamMultiPatch()` | 對已定案的裁片拓撲做聯合 2D 攤平，兼顧經緯保長、斜向剪切、縫線等長可反射與省道對稱 | **完全不使用**（函式簽章未傳入這兩個參數） | `configs/final_config.json` 寫死參數（`stretch_coeff = 10.0`、`edges_coeff = 1.0`、`seam_coeff = 5.0`、`dart_sym_coeff = 100.0`） |

> **核心結論**：這套系統**並未**把真實布料的拉伸／壓縮物理量或應變上下限直接寫進攤平最佳化求解器裡；它本質上是**「用寫死幾何權重的攤平器當評分黑盒，外層對縫線與省道拓撲做大量 try-and-error 搜尋」**。

---

## 2. 原論文（SIGGRAPH 2022）的核心貢獻

論文摘要（見專案 `README.md`）寫到 *"models woven fabric deformation, respecting its anisotropic behavior"* 與 *"ensuring that the deformation of each pattern piece stays within prescribed bounds of cloth stress"*，很容易讓人誤以為它是完整的布料力學（例如 FEM）模擬與打版求解器。

實際上，在 SIGGRAPH 2022 幾何處理的脈絡下，Pietroni 等人的真正貢獻是**首度把「快速幾何展開」與「自動切塊」整套管線改造成符合真實成衣打版（tailoring）規範的系統**，主要包含四項貢獻：

### 2.1 梭織布各向異性幾何攤平（`lib/garment-flattening`）
- **與傳統 UV 展開的差異**：LSCM、ARAP、SLIM、OptCuts、AutoCuts 等經典方法皆為**各向同性（旋轉不變）**，在各方向上給予相同的拉伸與剪切懲罰，未考慮布料織紋結構。
- **抓住梭織布（woven fabric）的核心幾何特性**：經紗與緯紗方向（`U` / `V`）幾乎不可伸長，但 45° 斜向（bias）容易發生**剪切（shear）**（如 `garment-flattening/README.md` 所言：*"If your pair of jeans isn't even isotropic, why should its parameterization be?"*）。
- **作法**：在 `BaryOptimizer` 中對 `U` / `V` 經緯向長度施加高權重懲罰（`stretch_coeff`），對一般三角形邊長施加較低權重（`edges_coeff`），並透過 `rotationVote` 將 3D 垂直軸 `+Y`（布紋 grain）對齊到 2D `+V` 軸。藉由允許斜向剪切吸收高斯曲率，同一塊曲面能比 ARAP 少切許多縫線，且整個問題是**純稀疏線性最小二乘**，計算速度極快。

### 2.2 符合打版規則的自動切版引擎（改編自 `lib/xfield_tracer`）
- `xfield_tracer` 原為作者前一年 SIGGRAPH 2021 的四邊網格（Quad-Remeshing）布局演算法（*Reliable Feature-Line Driven Quad-Remeshing*）。
- 傳統自動切縫演算法（如 AutoCuts、OptCuts）僅最小化數學畸變，容易切出曲折、不對稱、難以車縫的縫線；本論文將 `xfield_tracer` 改造成自動打版切縫器，加入：
  - **沿主曲率方向場走線**：縫線自然貼合人體與衣服結構。
  - **雙邊對稱處理**（`Symmetrizer`）：預設只切右半邊再鏡射到另一側。
  - **省道（Darts）與自黏裁片（Self-glued patches）**：允許切縫停在裁片內部收省道（`RemoveDarts()`），或讓圓筒袖、褲管保持單片展開，大幅減少碎片數量。
  - **互動式約束**：運算夠快，允許設計師手動繪製必切縫線（`PickedPoints`）進行迭代調整。

### 2.3 多裁片聯合的可車縫性（Sewability）約束（`finalParamMultiPatch`）
- 傳統 UV 展開是各裁片獨立攤平，常導致相鄰兩片布的同一條縫線攤平後**長度不一致、曲線不互補**，實體車縫難以對位。
- 本論文在最終全局聯合最佳化中加入：
  - **縫線可反射／等長約束**（`seam_coeff` + 每次迭代以 `procrustes()` 計算鏡射目標位置）。
  - **省道對稱約束**（`dart_sym_coeff`，強制省道兩側邊等長且對稱，縫合後平整服貼）。
- 論文並實際裁切輸出的 SVG 縫製多件緊身與寬鬆成衣，驗證其物理可製作性。

### 2.4 多姿勢（Multi-pose）動態打版（`multiple_poses_param.h`）
- 可搭配 `AnimationManager` 輸入多個動作影格的 3D 網格，由 `multiplePosesParam()` 透過共用並平均各姿勢右側項向量 `b` 來產出兼顧活動空間的 2D 紙樣。
- **註**：本倉庫預設 `CMakeLists.txt` 與 `Parafashion.pro` **皆未定義 `MULTI_FRAME`**，因此一般編譯版本不會啟用此路徑。

---

## 3. 切版階段原理：縫線與省道拓撲的 Try-and-Error 搜尋

要釐清一個常見說法：程式**不是**在「不斷調整攤平演算法的權重參數重試」。對於同一塊固定裁片，`ClothParam::paramAttempt(10)` 呼叫 `BaryOptimizer` 是完全確定性的（固定權重 `stretch_coeff_ = 5.0`、`edges_coeff_ = 1.0`，固定最多 10 次迭代）。

真正進行 try-and-error 的對象，是外層 `PatchTracer` 所維護的**縫線與省道拓撲**：

1. **切分階段**（`BatchAddLoops` → `SolveSubPatches` → `UpdatePartitionType`）：
   - `lib/xfield_tracer/tracing/patch_tracer.h` 的 `UpdatePartitionType()`（第 2528–2543 行）在 `check_quality_functor` 為 `true` 時，會抽取出該裁片網格並呼叫 `MeshArapQuality` 試攤一次。
   - 該函式回傳超出 `[MinQ(), MaxQ()]` 範圍（或在 `Cloth` 模式下發生 UV 自交）的**違規雙倍面積** `QualityFunctorValue`（`vcg::DoubleArea`）。
   - 若 `QualityFunctorValue > 0`，該裁片被標記為 `NoQualityMatch`，`SolveSubPatches()`（`lib/xfield_tracer/tracing/tracer_interface.h`）便繼續在內部補切候選縫線。
2. **合併與縮省道階段**（`RemoveIfPossible` → `BetterConfiguration` / `RemoveDarts`）：
   - `RemoveIfPossible()`（`patch_tracer.h` 第 2992–3131 行）採標準的試探與還原流程：
     1. 暫時移除一條縫線（取消選取對應邊），將相鄰裁片合併。
     2. 重新呼叫 `UpdatePatchAround()` → `UpdatePartitionType()` → `MeshArapQuality` 試攤一次。
     3. 交由 `BetterConfiguration()`（`lib/xfield_tracer/tracing/patch_manager.h` 第 2439–2588 行）比較拓撲與違規面積 `NonQArea0`、`NonQArea1`。
     4. 若超標或發生自交（`!CanRemove`），立刻**還原（rollback）** `ChoosenPaths[IndexPath] = OldTr` 並重選原本的邊，換下一條再試。
   - 若開啟 `Allow Darts`，`RemoveDarts()`（`patch_tracer.h` 第 4782–4913 行）會將縫線切分成 `Dart Interval` 等分逐段試著縮短，並在啟用 `Check UV Inters` 時呼叫 `PatchManager::SelfOverlapUV()` 檢查周邊是否發生自交；若自交同樣立刻還原。

**效能代價與相關程式碼**：
- 由於每試刪一條縫線或每縮短一段省道都可能觸發一次完整攤平，單次 `TracePatch` 會呼叫攤平器數十到上千次。
- `include/parafashion.h` 內因此設有 `COUNT_PARAM_CALLS` 計數巨集與 `PRINT_PARAFASHION_TIMING` 計時，UI 也提供 **`Simplify to Test`**（`remesh_on_test`），在 `MeshArapQuality::operator()` 試攤前先對臨時副本執行 `Remesh(m)` 降面加速（不影響最終輸出解析度）。

---

## 4. 攤平演算法原理：實際考量了什麼、沒考量什麼

### 4.1 求解流程（`ClothParam` + `BaryOptimizer` + `finalParamMultiPatch`）

1. **初始化**（`lib/garment-flattening/src/param/cloth_param.cpp` 第 73–110 行）：
   - 預設採 `CLOTH_INIT_LSCM` 呼叫 `paramLSCM()`（`param_utils.cpp` 第 293–310 行）：僅固定邊界上兩個頂點 `bnd(0)` 與 `bnd(bnd.size()/2)`，求解無防翻折保證的 LSCM 展開。
   - 若第 0 個三角面法向朝負（`n0(2) < 0`），將 `V` 座標乘上 `-1` 翻正。
   - 依 3D / 2D 平均邊長比進行等比縮放（`rescale_init`）。
   - 呼叫 `rotationVote()` 將 3D 垂直軸 `(0, 1, 0)` 的平均投影方向旋轉對齊至 2D `+V` 軸 `(0, 1, 0)`。
2. **Local-Global 加權線性最小二乘**（`lib/garment-flattening/src/param/bary_optimizer.cpp` 第 425–529 行）：
   - 每次迭代重建稀疏矩陣 `A`、目標向量 `b` 與對角權重矩陣 `W`。
   - 透過 Eigen 的 `SimplicialLDLT` 直接解正規方程式：

   $$
   (A^T W^2 A)\, x = A^T W^2 b
   $$

   - **無單射／防翻折阻障項（no injectivity / foldover barrier）**：系統純粹是線性最小二乘，不保證解不會產生三角形翻折或邊界自交。
3. **多裁片聯合迭代**（`lib/garment-flattening/src/param/multi_patch_param.cpp` 第 163–219 行）：
   - 外迴圈重複 `max_iter` 次（預設 `20`，若找到 `../configs/final_config.json` 則覆寫為 `40`）：
     1. 針對每條相鄰縫線，呼叫 `computeTargetPositions()` 用 `procrustes()` 計算兩側縫線的平均鏡射目標位置。
     2. 將目標位置寫入各裁片的 `ClothParam`（`setSeamTargets()`）。
     3. 各裁片獨立執行 `paramIter(1)` 更新 2D 頂點（含 `rotationVote()`）；若出現 `NaN` 則退回上一次迭代結果。

### 4.2 方程式項目與寫死權重

| 項目（`BaryOptimizer`） | 作用說明 | `TracePatch` 試算預設值（`bary_optimizer.h`） | 最終攤平 `configs/final_config.json` |
|---|---|---:|---:|
| `stretch_coeff` | 每個三角形 `U` / `V` 經緯方向長度項（對拉伸與壓縮**完全對稱**，目標永遠是零應變） | `5.0` | `10.0` |
| `edges_coeff` | 每個三角形三邊剛性項（權重遠低於 `stretch_coeff`，藉此允許斜向剪切） | `1.0` | `1.0` |
| `dart_sym_coeff` | 省道對應頂點對稱與省道尖端固定項 | `1.0` | `100.0` |
| `seam_coeff` | 跨裁片縫線對應頂點趨向 Procrustes 鏡射目標位置 | `1.0` | `5.0` |
| `selected_coeff` | 選定頂點對齊 `V` 軸（預設關閉 `enable_selected_eqs_ = false`） | `20.0`（未啟用） | `0.0` |
| `tri_align_coeff` | 逐面垂直對齊（預設關閉 `enable_tri_align_eqs_ = false`） | `0.1`（未啟用） | `0.00` |
| `max_iter` | Local-Global 迭代次數上限 | `10`（`paramAttempt`） | `40` |

### 4.3 為何確定 `Max Compression` / `Max Tension` 沒有參與最終攤平？

從程式碼呼叫鏈可以直接確認三點：
1. `Parafashion::DoParametrize()`（`include/parafashion.h` 第 893–904 行）呼叫 `Parametrizer::Parametrize()`（`include/parametrizer.h` 第 581–721 行）時，**參數列表根本沒有 `max_compression` 與 `max_tension`**。
2. 在 `Cloth` 模式下，`finalParamMultiPatch()`（`multi_patch_param.cpp` 第 127–132 行）建立每個裁片的 `ClothParam` 時，傳入的 `max_stretch` 是**寫死的 `0.0`**。
3. `ClothParam::max_stretch_`（`cloth_param.h` 第 111 行）**從未被傳進 `BaryOptimizer`**，僅用在事後布林檢查 `constraintSatisfied()`（`cloth_param.h` 第 71–77 行）；而 `parametrizer.h` 第 688 行**直接忽略了 `finalParamMultiPatch()` 的布林回傳值**。

此外，另外兩種 `UV Mode` 同樣不含布料應變上下限約束：
- `PMConformal`：呼叫 `vcg::tri::InitializeArapWithLSCM(..., 0)`（`parametrizer.h` 第 602–610 行）。
- `PMArap`：最終展開呼叫 `vcg::tri::OptimizeUV_ARAP(..., 100, 0, true)`（`parametrizer.h` 第 612–620 行）；但在切版階段的 `MeshArapQuality` 試算中（`parafashion.h` 第 444–461 行）**僅呼叫 `InitializeArapWithLSCM`**（ARAP 迭代行已被註解掉），兩者並不一致。

### 4.4 有內建 vs 未內建（速度換物理精度的取捨）

| 面向 | 本實作已內建 | 本實作未內建 |
|---|---|---|
| 材料方向性 | 寫死比例的 `U`/`V` 經緯保長 vs 斜向可剪切（一階幾何各向異性代理模型） | 楊氏模數 $E$、蒲松比、經向與緯向**不同**彈性剛度 |
| 拉壓行為 | 以應變 `0` 為中心的對稱平方誤差最小化 | 拉伸與壓縮**非對稱**本構、布料受壓起皺／屈曲（buckling） |
| 應變限制 | 僅在外層切版階段用 try-and-error 事後驗收 | 最佳化內建的**不等式硬約束（bounded distortion）** |
| 物理尺度與厚度 | 僅在匯出 SVG 時套用 `Model Unit`（`mm`/`cm`/`m`） | 布料厚度、彎曲剛度、縫份物理寬度對折疊的影響 |

這屬於典型的**電腦圖學「以速度換物理精度」的工程取捨**：若在內層放入真正的非線性布料 FEM 求解器或帶不等式阻障約束的 solver，外層試誤搜尋跑數百到上千次試攤將會慢到難以互動使用。

---

## 5. 為何將 `Max Compression` 或 `Max Tension` 設為 `0` 會導致結果崩壞

直覺上，把這兩個參數的其一或全部設為 `0` 像是要求「最嚴格、不允許拉伸或壓縮」。但由於它們實際上只控制切版階段的品質閘門，且實作中存在條件漏洞與不對稱邏輯，設為 `0` 會把裁片分割推向**「完全沒把關（全部併成一整坨）」**或**「永遠無法通過（切得支離破碎）」**兩種極端，進而讓攤平後的 2D pattern 肉眼即可看出整個壞掉。

### 5.1 情況一：兩個都設成 `0`（或任何 `Max Compression >= Max Tension` 的情況）

例如 `(0, 0)`，或忘記打負號輸入 `(0.05, 0.05)`、`(0.05, 0.02)`：

1. **品質檢查被靜默關閉**：
   - `Parafashion::TracePatch()`（`include/parafashion.h` 第 603–610 行）與 `RemoveOnSymmetryPathIfPossible()`（第 1022–1028 行）都寫了以下防呆：
     ```cpp
     if (max_compression < max_tension)
     {
         MeshArapQuality<TriMeshType>::UVMode() = UVMode;
         MeshArapQuality<TriMeshType>::MaxQ()   = max_tension;
         MeshArapQuality<TriMeshType>::MinQ()   = max_compression;
         MeshArapQuality<TriMeshType>::RemeshOnTest() = remesh_on_test;
         PTr.check_quality_functor = check_stress;
     }
     ```
   - `PatchTracer` 建構子（`lib/xfield_tracer/tracing/patch_tracer.h` 第 5773 行）將 `check_quality_functor` 預設為 **`false`**。當 `max_compression < max_tension` 不成立時，整個 `if` 區塊被跳過，即使 UI 上的 **`Check Stress`** 有打勾，品質檢查仍靜默維持關閉。
2. **應變與自交檢查同時失效**：
   - `UpdatePartitionType()` 不再呼叫 `MeshArapQuality`，高曲率區域不會被應變門檻切開。
   - 預設模式（`allow_self_glue = true`）進入 `RecursiveProcessForTexturing()`（`tracer_interface.h` 第 971–982 行）時，設定 `MinVal = 0`、`AllowSelfGluedPatch = true`、`CheckQuadrangulationLimits = false`；且 `NonQArea0 == NonQArea1 == 0`。只要合併後拓撲仍為單連通圓盤（`Genus == 1`，含自黏裁片），幾乎所有縫線都會被刪光。
   - 即使開啟 **`Allow Darts`**，`RecursiveProcessWithDarts()`（第 920–931 行）與 `RecursiveProcessForTexturingWithDarts()`（第 1014–1025 行）看到 `!PTr.check_quality_functor` 也會**直接跳過 `RemoveDarts()`**（連其中的 `SelfOverlapUV()` 檢查一起跳過）。
3. **最終攤平崩壞**：
   - 整件衣服被併成 1～2 塊高度雙曲率的不可展（non-developable）3D 大殼。
   - 交給 `finalParamMultiPatch()` 後，無防翻折的 `paramLSCM()` 立即產生大量翻折與重疊，接著無阻障的 `BaryOptimizer` 迭代 40 次並疊加 Procrustes 縫線拉力（`seam_coeff = 5.0`），導致 2D pattern **嚴重扭曲、摺疊、自交揉成一團**。

### 5.2 情況二：僅 `Max Tension = 0`（而 `Max Compression < 0`，如 `-0.05`）

此時 `-0.05 < 0` 成立，`check_quality_functor` 會開啟，並設 `MinQ() = -0.05`、`MaxQ() = 0.0`，但隨即觸發三層連環問題：

1. **`Cloth` 模式的快速達標條件在數學上恆為 `false`**：
   - `MeshArapQuality::operator()`（`parafashion.h` 第 381–383 行）把 `MaxQ()`（即 `0.0`）當成 `max_stretch` 傳入 `ClothParam`。
   - `ClothParam::constraintSatisfied()`（`cloth_param.h` 第 71–77 行）檢查的是嚴格的對稱開區間：
     ```cpp
     return stretch_u_.minCoeff() > -max_stretch_   // > 0.0
         && stretch_u_.maxCoeff() <  max_stretch_   // < 0.0
         && stretch_v_.minCoeff() > -max_stretch_   // > 0.0
         && stretch_v_.maxCoeff() <  max_stretch_;  // < 0.0
     ```
   - 任何實數都不可能同時 `> 0.0` 且 `< 0.0`，因此連完全平坦的平面都會回傳 `success = false`。
2. **退回逐面檢查後，幾乎每塊裁片的違規面積都 `> 0`**：
   - `MeshArapQuality` 在 `Cloth` 模式（`parafashion.h` 第 405–415 行）與 `Conformal` / `Arap` 模式（第 431–460 行）逐面判斷 `> 0.0` 並累積 `vcg::DoubleArea`。
   - 由於 `BaryOptimizer` 做的是圍繞 `0` 的對稱最小二乘（無「單邊禁止拉伸」約束），加上 3D 曲率、浮點誤差，以及 `metrics.cpp` 第 23 行與 `bary_optimizer.cpp` 第 124 行寫死的 `D_bary(0.333333, 0.333333, 0.333333)`（總和為 `0.999999 ≠ 1.0`），幾乎每塊裁片都會出現微正應變（即使 `+1e-6` 也 `> 0.0`），導致 `A > 0` 幾乎永遠成立。
3. **過度切碎與縫線合併癱瘓 → 攤平失真／NaN**：
   - 幾乎每塊裁片都被標記為 `NoQualityMatch`，`SolveSubPatches()` 不斷往內部補切。
   - 進入移除階段時，`RemoveIfPossible()`（`patch_tracer.h` 第 3036–3044 行）在計算移除前的 `PatchInfos0` 時暫時將 `check_quality_functor` 設為 `false`（所以 `NonQArea0` 恆為 `0`），計算移除後的 `PatchInfos1` 才恢復開啟（`NonQArea1 > 0`）。因此 `BetterConfiguration()`（`patch_manager.h` 第 2584–2585 行）判斷 `NonQArea1 < NonQArea0`（即 `> 0 < 0`）幾乎永遠回傳 `false`，**無法將碎塊合併回合理裁片**。
   - 過度碎裂產生的狹長細條與極小面，在後續 `SmoothPatches(10, 0.5, false)`（`TracePatch` 傳入 `check_smooth_folds = false`，關閉折疊檢查）可能擠出退化面；短縫線使 `procrustes()` 欠定且 `seam_coeff = 5.0` 壓過 `edges_coeff = 1.0`；若出現雙倍面積 `<= 10e-6`（即 `1e-5`）的極小面，`rotationVote()`（`param_utils.cpp` 第 410–427 行）甚至可能因 `total_weights == 0` 除以零而產生 `NaN`，最終 pattern 支離破碎、形狀大亂。

### 5.3 情況三：僅 `Max Compression = 0`（而 `Max Tension > 0`，如 `0.05`）

此情況的實際結果取決於 `UV Mode`：

- **`Conformal` / `Arap` 模式**（`parafashion.h` 第 421–461 行）：
  - 直接逐面檢查 `m.face[i].Q() < MinQ()`（即 `< 0.0`）。因 `EdgeComprStretch` 同樣圍繞 `0` 分布，幾乎每塊裁片都會超標，觸發與「僅 `Max Tension = 0`」**完全相同的過度切碎與移除癱瘓**。
- **`Cloth` 模式（預設）**（`parafashion.h` 第 376–419 行）：
  - 存在實作上的不對稱細節：`ClothParametrize()` 只傳入 `MaxQ()`（`0.05`），因此 `ClothParam::constraintSatisfied()` 只檢查對稱區間 `(-0.05, +0.05)`。
  - 若該裁片落在 `(-0.05, +0.05)` 內，`parafashion.h` 第 399 行的 `if (success) return 0;` 會**直接回傳 `0`，完全繞過 `MinQ() = 0.0` 的檢查**；只有未達標而落入逐面檢查迴圈的裁片，才會把 `< 0.0` 的面計入違規面積。
  - 因此在 `Cloth` 模式下，幾何結果有時會「偷偷沿用 `(-Max Tension, +Max Tension)`」而沒有立刻碎裂，但 **`Color Distortion`**（`DoColorByDistortion()`，`src/myglwidget.cpp` 第 402–415 行）會將所有 `<= 0` 的頂點塗成純藍，且底部色條繪製 `GLDrawLegenda()`（第 349–358 行）存在複製貼上錯誤（右側 `% Tension` 誤讀 `max_compression`），兩邊文字標籤都會顯示 `0%`。

### 5.4 對照總結與正確參數規則

| 設定方式 | 實際觸發的程式碼行為 | 裁片與 2D pattern 結果 |
|---|---|---|
| **兩者皆為 `0`**（或 `Compression >= Tension`） | `max_compression < max_tension` 為 `false` → `check_quality_functor` 靜默保持 `false`，應變與自交檢查全關 | 幾乎所有縫線被刪光 → 巨型不可展大殼強行 LSCM + 無阻障最小二乘攤平 → **嚴重摺疊、自交、整片亂掉** |
| **僅 `Max Tension = 0`**（`Compression < 0`） | `ClothParam::constraintSatisfied()` 出現 `min > 0 && max < 0` 必敗；逐面檢查 `> 0.0` 幾乎每片超標 | 過度切碎＋`RemoveIfPossible` 幾乎無法合併（`NonQArea0 = 0 < NonQArea1`）→ **狹長碎條、縫線拉力與退化面導致變形／NaN** |
| **僅 `Max Compression = 0`**（`Tension > 0`） | `Conformal` / `Arap`：逐面 `< 0.0` 恆觸發；`Cloth`：`if (success) return 0;` 繞過 `MinQ()` | `Conformal` / `Arap` 會碎裂壞掉；`Cloth` 則部分悄悄沿用 `(-Max Tension, +Max Tension)`（但 Distortion 色圖與色條文字異常） |

**實務設定建議**：在目前程式碼實作下，這兩個參數必須嚴格滿足

$$
\text{Max Compression} < 0 < \text{Max Tension}
$$

例如預設的 `-0.05` 與 `0.05`（±5%），或視布料彈性收緊至 `-0.02` / `0.02` 或放寬至 `-0.08` / `0.08`，切勿將任一端點設為 `0`。
