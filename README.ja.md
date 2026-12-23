<p align="center">
  <img src="Docs/images/header.webp" alt="LoadingFX – Spinners + loading bars" width="100%">
</p>

# LoadingFX

[![Available on Fab](https://img.shields.io/badge/Fab-Available-0096FF?style=flat&logo=epicgames&logoColor=white)](https://www.fab.com/listings/8907b7ec-4db6-4bd4-9f98-2052f3f23032)
[![Unreal Engine](https://img.shields.io/badge/Unreal%20Engine-5.5%20--%205.9-black?style=flat&logo=unrealengine&logoColor=white)](https://www.unrealengine.com/)
[![Version](https://img.shields.io/badge/Version-1.2.0-brightgreen?style=flat)](CHANGELOG.md)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow?style=flat)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Win64%20%7C%20Linux-blue?style=flat)](Plugins/LoadingFX/LoadingFX.uplugin)
[![Sponsor](https://img.shields.io/badge/Sponsor-EmbarrassingMoment-ff69b4?style=flat&logo=github-sponsors&logoColor=white)](https://github.com/sponsors/EmbarrassingMoment)

> English version → [README.md](README.md)

LoadingFX は Unreal Engine 5 向けのローディング表示プラグインです。プロシージャルなマテリアル製のスピナーとローディングバー、どこからでも表示・非表示できてゲームスレッドが止まっている間も回り続ける**ローディングアイコン**、進捗付きの軽量な**アセットローダー**を提供します。ローディングアイコンとアセットローダーは独立しているので、片方だけでも、組み合わせても使えます。

![同梱のスピナーとバー](Docs/images/spinners.gif)

## 特徴

- **スピナー 23 種、ローディングバー 3 種、プログレスリング 1 種**。すべてテクスチャを使わないプロシージャル（SDF）マテリアルで、どんな大きさでもにじみません。色や速さは共通のパラメータ（`PrimaryColor`、`Speed`、`Thickness` など）で揃えて変えられます。
- **ローディングアイコン Subsystem**: Blueprint / C++ から `Acquire` / `Release` で表示・非表示。表示要求は参照カウントで管理するので、複数のシステムが同時に要求しても安全です。要求にオーナーを付けておけば、そのオブジェクトが破棄されたときに自動で解除されます。マップ遷移をまたいでも消えません。
- **ブロッキングロード中も回り続ける**: `OpenLevel` や同期ロードでゲームスレッドが止まっている間は、エンジンの MoviePlayer を通してアイコンを描画するので、アニメーションが止まりません。
- **表示までの遅延と最低表示時間**: 短いロードでは何も出さず、遅延を少し越えただけのロードでもチラつきません。
- **UMG ウィジェット**: *LoadingFX Spinner* は好きなマテリアルを自分のウィジェットに置けます。*LoadingFX Progress Bar* はバーやリングのマテリアルを `Progress` の値まで、なめらかに塗ります。
- **アセットローダー**: 進捗とキャンセル付きの非同期ロード、同期ロード、ハンドルとオーナーによる保持。どのロードにも「読み込み中はローディングアイコンを出す」指定ができます。
- **Blueprint のみのプロジェクトでも C++ プロジェクトでも**使えます。

## 動作環境

- Unreal Engine 5.5 – 5.9
- Windows (Win64) で動作確認済み。Linux はコンパイル確認のみ（UE 5.5 / 5.8 のクロスコンパイルツールチェーン）で、実機では未確認です。

## インストール

**Fab から:** [LoadingFX](https://www.fab.com/listings/8907b7ec-4db6-4bd4-9f98-2052f3f23032)（無料）をライブラリに追加し、Epic Games Launcher からエンジンにインストールします。その後プロジェクトの *Edit > Plugins > User Interface > LoadingFX* を有効にしてエディタを再起動してください。

**このリポジトリから:** `Plugins/LoadingFX` をプロジェクトの `Plugins` フォルダにコピーし、同じように有効にします。C++ プロジェクトではプロジェクトと一緒にビルドされます。Blueprint のみのプロジェクトでは、そのエンジンバージョン用のビルド済みバイナリが必要です（Fab のパッケージには同梱されています）。

プラグインはランタイムモジュール 3 つで構成されています。`LoadingFX`（スピナー、ローディングアイコン、UMG ウィジェット）と `LoadingFXLoader`（アセットローダー）は互いに依存せず、`LoadingFXBridge` が両者をつないで「ロード中にアイコンを出す」機能を提供します。

## クイックスタート: ローディングアイコン

1. *Project Settings > Plugins > LoadingFX* を開き、**Loading Icon Material** を選びます（同梱スピナーのどれでも。既定は `M_LoadingDotRing`）。大きさと位置もここで決めます。
2. ロードを始める場所で *LoadingFX Icon Subsystem*（Game Instance Subsystem）の **Acquire Loading Icon** を呼び、返ってきたハンドルを保持します。ロードが終わったら、そのハンドルで **Release Loading Icon** を呼びます。

![マップ遷移中もローディングアイコンが回り続ける](Docs/images/loading-icon.gif)

Blueprint では *Get LoadingFXIconSubsystem* → *Acquire Loading Icon*（`Reason` はログ用のラベル、`Owner` は省略可）→ ハンドルを変数に保存 → あとで *Release Loading Icon*、という流れです。`Owner` を渡すと、そのオブジェクトが破棄されたときにも要求が解除されるので、ウィジェットやアクターが自分の寿命の間だけアイコンを出し、解除を忘れても構いません。

C++ では次のとおりです。

```cpp
#include "LoadingFXIconSubsystem.h"

ULoadingFXIconSubsystem* Icon = GetGameInstance()->GetSubsystem<ULoadingFXIconSubsystem>();
FLoadingFXIconHandle Handle = Icon->Acquire(TEXT("Inventory"), /*Owner*/ this);
// ... あとで
Icon->Release(Handle);
```

アイコンは最初の要求から `IconShowDelay`（既定 0.5 秒）後に現れます。その前に全部の要求を解除すれば、何も表示されません。一度現れたら `IconMinimumDisplayTime`（既定 1 秒）は表示が続きます。`IsIconVisible` と `OnVisibilityChanged` イベントは、実際に画面に出ているかどうかを返します。

**マップ遷移などのブロッキングロード。** マップのロードが始まった時点でアイコンが要求されていれば、プラグインがエンジンのローディング画面（MoviePlayer）を引き継いでそこにアイコンを描くので、ゲームスレッドが止まっている間も回り続けます。ほかに必要な設定はありません。ブロック中の背景は単色で、`LoadingScreenBackgroundColor` を変えなければ黒です。遷移がいつ終わったかはプラグインは判断しません。`Open Level` の前に `Acquire` し、移動先のマップで準備ができたら `Release` してください。

> MoviePlayer はエディタと PIE では使えないため、そこではブロッキングロード中にアイコンが止まります。`-game` またはパッケージ版で確認してください。

### 設定

| 設定 | 既定値 | 内容 |
|---|---|---|
| Loading Icon Material | `M_LoadingDotRing` | アイコンが描くマテリアル。この設定のマテリアル（と進捗バーの既定 `M_LoadingBarFill`）は自動でクックされます。ほかの同梱マテリアルは、ウィジェットやアセットから参照されていればクックされます。パスだけで読み込むものは *Directories to Always Cook* に追加してください。 |
| Icon Size | 64 × 64 | Slate 単位の大きさ（ビューポートの DPI でスケール）。不定バーを使うなら 192 × 12 のように横長に。 |
| Icon Horizontal / Vertical Alignment、Icon Padding | 右、下、32 | ビューポート内の位置。 |
| Icon Tint | 白 | マテリアルに乗算されます。アルファでフェードできます。 |
| Icon Show Delay | 0.5 秒 | 最初の要求からアイコンが出るまでの時間。0 なら即座に出ます。 |
| Icon Minimum Display Time | 1 秒 | 一度出たアイコンの最低表示時間。0 なら最後の解除で消えます。 |
| Icon Z-Order | 10010 | ビューポートウィジェットの中での順序。通常の小さい値で追加した HUD や、10000 に置かれる全画面のオーバーレイ（TransitionFX のウィジェット層トランジションなど）より手前です。 |
| Loading Screen Background Color | 黒 | ブロッキングロードを MoviePlayer で描いている間の、アイコンの背景色。常に不透明です。 |

## スピナーマテリアル

どのスピナーも UI ドメインのマテリアルで、3 通りの使い方ができます。

- **ローディングアイコン**として（Project Settings で選ぶ）
- 自分のウィジェットに **LoadingFX Spinner** ウィジェットを置いて（パレットのカテゴリは *LoadingFX*。マテリアル、色と不透明度、大きさを設定。`Get Dynamic Material` で実行時にパラメータを変えられるインスタンスが取れます）
- 標準の UMG **Image** にブラシとして貼って。ウィジェットに付けた色・不透明度・フェード（`ColorAndOpacity`、`RenderOpacity`、アニメーション）は頂点カラー経由でマテリアルに届きます。

縦横比が変わっても見た目は崩れません（横長・縦長のウィジェットでも形は丸いまま中央に収まります）。ピクセル単位でアンチエイリアスしているので、16 px から全画面までくっきり描けます。

| マテリアル | 見た目 |
|---|---|
| `M_LoadingDotRing` | <img src="Docs/images/materials/M_LoadingDotRing.gif" width="80" height="80" alt="M_LoadingDotRing"><br>輪に並んだ点が尾に向かって小さくなり、時計回りに回る。既定のローディングアイコン。 |
| `M_LoadingDotGrid` | <img src="Docs/images/materials/M_LoadingDotGrid.gif" width="80" height="80" alt="M_LoadingDotGrid"><br>四角形に並んだ 8 つの点を、膨らみのパルスが時計回りに巡る。 |
| `M_LoadingBoxes` | <img src="Docs/images/materials/M_LoadingBoxes.gif" width="80" height="80" alt="M_LoadingBoxes"><br>角丸の四角 4 つが順に明るくなる。 |
| `M_LoadingSpokes` | <img src="Docs/images/materials/M_LoadingSpokes.gif" width="80" height="80" alt="M_LoadingSpokes"><br>おなじみの放射状スピナー。丸い棒の明るさが一周する。 |
| `M_LoadingArc` | <img src="Docs/images/materials/M_LoadingArc.gif" width="80" height="80" alt="M_LoadingArc"><br>1 本の丸い弧が、伸び縮みしながら回る。 |
| `M_LoadingComet` | <img src="Docs/images/materials/M_LoadingComet.gif" width="80" height="80" alt="M_LoadingComet"><br>丸い頭と、一周かけて細く薄くなる尾。 |
| `M_LoadingDotRow` | <img src="Docs/images/materials/M_LoadingDotRow.gif" width="80" height="80" alt="M_LoadingDotRow"><br>横に並んだ点が左から順に膨らんで明るくなる。ボタンなど横長で小さい場所向き。 |
| `M_LoadingDualArc` | <img src="Docs/images/materials/M_LoadingDualArc.gif" width="80" height="80" alt="M_LoadingDualArc"><br>外側と内側の輪に 2 対の弧。互いに逆向きに回る。 |
| `M_LoadingSegments` | <img src="Docs/images/materials/M_LoadingSegments.gif" width="80" height="80" alt="M_LoadingSegments"><br>輪に並んだ丸いセグメントが 1 つずつ点灯し、同じ順に消える。 |
| `M_LoadingTimer` | <img src="Docs/images/materials/M_LoadingTimer.gif" width="80" height="80" alt="M_LoadingTimer"><br>細い輪の中の扇形が時計回りに満ちて、また空になる。 |
| `M_LoadingHourglass` | <img src="Docs/images/materials/M_LoadingHourglass.gif" width="80" height="80" alt="M_LoadingHourglass"><br>砂が上から下へ落ちきると、砂時計がひっくり返る。 |
| `M_LoadingBounce` | <img src="Docs/images/materials/M_LoadingBounce.gif" width="80" height="80" alt="M_LoadingBounce"><br>ボールが跳ねて着地でつぶれ、影は上昇に合わせて縮む。 |
| `M_LoadingRipple` | <img src="Docs/images/materials/M_LoadingRipple.gif" width="80" height="80" alt="M_LoadingRipple"><br>中心から広がる輪が、減速しながら薄れていく。 |
| `M_LoadingEqualizer` | <img src="Docs/images/materials/M_LoadingEqualizer.gif" width="80" height="80" alt="M_LoadingEqualizer"><br>丸い棒の列が順に伸び縮みする、イコライザー風。 |
| `M_LoadingGooey` | <img src="Docs/images/materials/M_LoadingGooey.gif" width="80" height="80" alt="M_LoadingGooey"><br>丸い核から液体のように雫が分かれ、全体が回りながら外へ広がり、また溶け込む。 |
| `M_LoadingMorph` | <img src="Docs/images/materials/M_LoadingMorph.gif" width="80" height="80" alt="M_LoadingMorph"><br>角丸の四角が 4 分の 1 回転し、途中で円になり、止まる。 |
| `M_LoadingLine` | <img src="Docs/images/materials/M_LoadingLine.gif" width="80" height="80" alt="M_LoadingLine"><br>細い不定ライン。薄いトラックの左から棒が伸びて右へ抜ける。スピナーと同じ大きさなので、同じ場所に置けます。 |
| `M_LoadingChase` | <img src="Docs/images/materials/M_LoadingChase.gif" width="80" height="80" alt="M_LoadingChase"><br>点が輪の上で追いかけ合い、上で固まって一つに溶け、また離れる。 |
| `M_LoadingHeartbeat` | <img src="Docs/images/materials/M_LoadingHeartbeat.gif" width="80" height="80" alt="M_LoadingHeartbeat"><br>心電図モニター。明るい点が波形を左から右へ描き、描いた波形は後ろで薄れて消える。 |
| `M_LoadingRadar` | <img src="Docs/images/materials/M_LoadingRadar.gif" width="80" height="80" alt="M_LoadingRadar"><br>レーダー画面。針が扇形の残像を引いて回り、針が通ると点が光る。 |
| `M_LoadingDotWave` | <img src="Docs/images/materials/M_LoadingDotWave.gif" width="80" height="80" alt="M_LoadingDotWave"><br>横に並んだ点が左から右へ進む波に乗って上下し、山にある点ほど明るい。 |
| `M_LoadingRoll` | <img src="Docs/images/materials/M_LoadingRoll.gif" width="80" height="80" alt="M_LoadingRoll"><br>角の丸い箱が角を支点に右へ転がり、着地でつぶれる。足元の破線の床は逆向きに流れる。 |
| `M_LoadingHoneycomb` | <img src="Docs/images/materials/M_LoadingHoneycomb.gif" width="80" height="80" alt="M_LoadingHoneycomb"><br>7 つの六角形が少し行き過ぎて弾むように 1 つずつ現れ（上から時計回り、最後に中央）、同じ順に縮んで消える。 |

### パラメータ

どのマテリアルも、マテリアルインスタンスのエディターで同じようにグループ分けされています。

- **Appearance**: `PrimaryColor`（アルファは不透明度に乗ります）と、付属部分の不透明度（いちばん薄い / 濃い要素の `OpacityMin` / `OpacityMax`、`TrackOpacity`、`RingOpacity`、`ShadowOpacity`）。
- **Shape**: 配置と大きさ。`Count`、`Radius`（輪の半径。1 がウィジェットの短い辺の端）、`Thickness`、`Spacing`、`DotRadius` / `DotRadiusMin` / `DotRadiusMax`、それにマテリアルごとの `Arc`、`Gap`、`Smoothness` など。
- **Motion**: `Speed` は 1 秒あたりの周期（回るものは回転数/秒。正で時計回り、負で逆回転）。ほかに `Stagger`、`PulseWidth`、`TailDelay`、`Easing` などのタイミング。

既定値ではすべてのスピナーが同じ大きさに見えるので、レイアウトを触らずに差し替えられます。色や速さをエディターで変えるなら同梱マテリアルの Material Instance を作り、実行時に変えるならスピナーウィジェットの `Get Dynamic Material` から `Set Scalar Parameter Value` / `Set Vector Parameter Value` を呼んでください。

## ローディングバー

![バー 3 種](Docs/images/bars.gif)

バーは置かれたウィジェットいっぱいに広がります。四辺から同じだけ内側に寄せた横長のピル型なので、320 × 16 のような横長のウィジェットに置いてください（正方形に置くと円になります）。`Thickness` は既定の 1.6 で少し余白が残り、2 でウィジェットを埋めます。`TrackOpacity` はトラックの濃さです。

| マテリアル | 見た目 |
|---|---|
| `M_LoadingBarSlide` | <img src="Docs/images/materials/M_LoadingBarSlide.gif" width="160" height="40" alt="M_LoadingBarSlide"><br>不定。帯が左から伸び、右へ走って縮んで消える（`TailDelay` で帯の長さ）。 |
| `M_LoadingBarStripes` | <img src="Docs/images/materials/M_LoadingBarStripes.gif" width="160" height="40" alt="M_LoadingBarStripes"><br>不定。斜めの縞が右へ流れる（`Period`、`Duty`）。 |
| `M_LoadingBarFill` | <img src="Docs/images/materials/M_LoadingBarFill.gif" width="160" height="40" alt="M_LoadingBarFill"><br>進捗あり。`Progress` パラメータ（0〜1）まで塗る。塗った部分を光沢が掃くので、粗い進捗の段差でも動きが見えます（`SheenWidth`、`SheenStrength`。光沢は `PrimaryColor` に色を付けたときに見えます）。 |

プログレスリングは、進捗ありのマテリアルをスピナーの形にしたものです。スピナーと同じく正方形に置きます。

| マテリアル | 見た目 |
|---|---|
| `M_LoadingRingFill` | <img src="Docs/images/materials/M_LoadingRingFill.gif" width="80" height="80" alt="M_LoadingRingFill"><br>進捗あり。リングが `Progress` パラメータまで時計回りに塗られ、中央にパーセントを表示する。光沢はバーと同じ。数字は切り捨てなので、100 % になるのはロードが終わったときだけです（`PercentSize`。`PercentOpacity` を 0 にすると数字が消えます）。 |

不定バーはローディングアイコンにも使えます（*Icon Size* を横長に）。進捗ありのマテリアルは **LoadingFX Progress Bar** ウィジェット用です。既定で `M_LoadingBarFill`（`Progress` パラメータを持つマテリアルなら何でも可。`M_LoadingRingFill` なら *Size* を正方形に）を描き、`Set Progress` で塗りが動きます。増えるときは `SmoothingTime`（0.25 秒）かけてなめらかに、減るときは即座に反映されるので、次のロードのためにリセットしても逆向きに動きません。

アセットローダーとつなぐなら、*Load Assets Async* → *On Progress* → バーの *Set Progress*。配線はこれだけです。

> マップ遷移やブロッキングロードの進捗はエンジンが出しません。ゲームスレッドが止まっている間はウィジェットも更新できません。それらにはスピナーか不定バーを使い、進捗バーは自分で始めたアセットロードに使ってください。

## アセットローダー

`ULoadingFXLoaderSubsystem`（Game Instance Subsystem）は、ソフトオブジェクト参照とソフトクラス参照を非同期または同期で読み込み、解放するまで読み込んだアセットを保持します。

**Blueprint**

- **Load Assets Async**（非同期ノード）: `Assets`（ソフトオブジェクト参照）、`Classes`（ソフトクラス参照）、`Reason`、`Owner`（既定は self）、`Show Loading Icon`。実行ピンは *On Progress*、*On Completed*、*On Canceled* で、どれもハンドル・進捗・読み込んだアセットとクラス（要求した順。失敗したものは null で、ログに警告が 1 つ）を出します。ノードの戻り値はアクションで、`Cancel` と `Is Active` があります。
- **Load Assets Sync**: 同じ入力でブロッキング。ハンドルと、読み込んだアセットとクラスを返します。
- **Release Loaded Assets**（ハンドル）と **Release All Loaded Assets**。読み込み中のロードを解放するとキャンセルになります。問い合わせ用に `Is Handle Active`、`Is Load In Progress`、`Get Load Progress`。

読み込んだアセットは、ハンドルを解放するか `Owner` が破棄されるまでメモリに残ります。ウィジェットやアクターが自分の寿命の間だけ保持する、という使い方ができます。もっと長く保持したいときは Game Instance をオーナーにして、手で解放してください。

要求の **Show Loading Icon** を付けると、そのロードの間ローディングアイコンが要求されます。非同期ロードなら開始から完了（またはキャンセル）まで、同期ロードなら呼び出しの間で、同期の場合は即座に画面が MoviePlayer に切り替わります。フラグなしの同期ロードは、すでに要求されているアイコンを止めないだけです。フラグなしの非同期ロード（バックグラウンドの先読み）がアイコンを出すことはありません。

**C++**

```cpp
#include "LoadingFXLoaderSubsystem.h"

ULoadingFXLoaderSubsystem* Loader = GetGameInstance()->GetSubsystem<ULoadingFXLoaderSubsystem>();
TArray<FSoftObjectPath> Paths = { FSoftObjectPath(TEXT("/Game/UI/T_Portrait.T_Portrait")) };

FLoadingFXLoadHandle Handle = Loader->LoadAssetsAsync(
    Paths, TEXT("Portrait"), /*Owner*/ this, /*bShowLoadingIcon*/ true,
    FLoadingFXLoadCompleted::CreateLambda([](FLoadingFXLoadHandle, const TArray<UObject*>& Loaded)
    {
        // Loaded[i] は Paths[i] に対応。失敗したものは null。
    }),
    FLoadingFXLoadProgressChanged::CreateLambda([](FLoadingFXLoadHandle, float Progress) {}));

// 同期ロード。アイコンが要求されていれば、この間も回り続ける。
TArray<UObject*> Loaded;
Loader->LoadAssetsSync(Paths, TEXT("Portrait"), this, false, Loaded);
```

進捗は「読み込み終わったアセット数 / 要求したアセット数」なので、1 件の要求では 0 から 1 に一気に進みます。コールバックがロードの呼び出しの内側で呼ばれることはありません。

### ブロッキングセクション

自前の処理（*Load Asset Blocking* ノード、ほかのプラグインの同期ロード、重いループなど）でゲームスレッドを止める間もアイコンを回し続けたいときは、その処理をブロッキングセクションで囲みます。

**Blueprint:** *Get LoadingFXIconSubsystem* → **Begin Blocking Section**（`Reason`）→ ブロックするノード → **End Blocking Section** を、一続きの実行の流れでつなぎます。セクションは同じフレームのうちに終えてください。間に *Delay* などの latent ノードを挟むと、そこでブロックせずにフレームが終わります。フレームの終わりにまだ開いているセクションはそこで終了し、ログに警告が出ます。セクションは Slate のティックの外で始めてください。ウィジェットの *Event Tick* の中では MoviePlayer が描画できないので、その間アイコンは止まり、ログに警告が出ます。セクションが開いているかは **Is In Blocking Section** でわかります。

**C++:**

```cpp
#include "LoadingFXIconSubsystem.h"

{
    FLoadingFXBlockingScope Scope(this, TEXT("Building the world"));
    // ... 重い同期処理
}
```

`BeginBlockingSection` / `EndBlockingSection` が手動の形です。スコープなら終了を呼び忘れることがありません。

セクションが MoviePlayer を引き継ぐのは、アイコンが要求されていて（先に `Acquire` してください）、ほかのローディング画面が出ていないときだけです。MoviePlayer が使えない環境（エディタ、PIE、`-NoLoadingScreen`）では何もしません。引き継ぐと、ごく短い処理でもその時点で画面がローディング画面の背景色に変わります。セクションは入れ子にできます。MoviePlayer は、アイコンが要求されている状態で始まった最初のセクションが開始し、そのセクションの終わりで停止します。

## 動かしてみる: サンプル

このリポジトリは開発用プロジェクトです。`LoadingFX_Dev.uproject` を UE 5.5 で開いてください。

**Blueprint サンプル（`Content/Sample`）。** レベル 2 つで、処理はすべて Blueprint です。エディタを開くと `L_LFXSample_Hub` が開きます。*Standalone Game* で再生してください（エディタのビューポート内では MoviePlayer が使えないので、レベルの読み込み中はアイコンが止まります）。

- `L_LFXSample_Hub`: *Loading Icon* ページでは、アイコンを 0.3 秒・0.8 秒・3 秒のあいだ要求し、実際に表示された時刻と消えた時刻をログに出します。表示遅延と最低表示時間の働きが見られます。同じページの *2 s blocking work* ボタンは、アイコンを要求してから *Begin Blocking Section* と *End Blocking Section* のあいだでゲームスレッドを 2 秒止めます（*Load Asset Blocking* ノードやほかのプラグインの同期ロードの代わりに debug hitch を使っています）。そのあいだもアイコンはローディング画面で回り続けます。*Asset Loader* ページでは、同梱のマテリアルを *Load Assets Async* で読み込んで *LoadingFX Progress Bar* に進捗を出します（Cancel と Release 付き）。*Open the Gallery level* はアイコンを要求して Gallery を開きます。要求の Owner は PlayerController なので、遷移で自動的に解除されます。
- `L_LFXSample_Gallery`: 重いレベルを模して、レベルの読み込み中にゲームスレッドを 2 秒止めます（その間もロード画面でアイコンが回ります）。続いて *Show Loading Icon* 付きの *Load Assets Async* で自分のマテリアルを読み込み、27 種すべてを *LoadingFX Spinner* で並べます。1 つ選ぶと、*Get Dynamic Material* で `PrimaryColor` と `Speed` を変えられます。

**コンソールコマンド（プロトタイプ）。** `Source/LoadingFX_Dev/Prototype` の `LFXProto.*` コマンドで、全マテリアルの表示とプラグインの動作確認ができます。エディタの外でプロジェクトを起動し、コマンドを渡します。

```
UnrealEditor.exe <repo>\LoadingFX_Dev.uproject -game -windowed -ResX=1280 -ResY=720 -ExecCmds="LFXProto.Showcase 128"
```

| コマンド | 内容 |
|---|---|
| `LFXProto.Showcase [Size] [ref]` | 同梱マテリアル全部を黒背景に並べる（1 枚 `Size` px。`ref` で大きさの基準線を重ねる）。 |
| `LFXProto.Gallery shot quit` | 全マテリアルを正方形・横長・縦長・色付き・小サイズで描き、`Saved/Screenshots` に保存。 |
| `LFXProto.ProgressBar` | 進捗バー: 実際のアセットロードで動くもの、段階的な更新、スムージング、色付け、不定バー。 |
| `LFXProto.IconTravel` | 4 秒のブロックを模したマップロードを挟んだローディングアイコン。 |
| `LFXProto.Loader quit` | アセットローダーとアイコン連携の 13 ケースをログに出す。 |
| `LoadingFX.Icon.Show` / `Hide` / `Dump`、`LoadingFX.Loader.Dump` | プラグインのコンソールコマンド。どのプロジェクトでも使えます。アイコンを手で出す・消す、要求とロードの一覧を出す。 |

## AI コーディングエージェントで使う

プラグインフォルダには、Claude Code、Codex、Cursor、GitHub Copilot、Gemini CLI などの AI コーディングエージェント向けの `AGENTS.md`（`Plugins/LoadingFX/AGENTS.md`）が入っています。Blueprint と C++ の公開 API、設定と既定値、同梱マテリアルとそのパラメータ、マップ遷移のパターン、ローディング画面の確かめ方、落とし穴をまとめたものです。隣の `CLAUDE.md` は Claude Code に同じファイルを読むよう指示します。

エージェントはプロジェクト内のファイルしか読まないため、Fab からエンジンにインストールした場合（`<EngineDir>/Engine/Plugins/Marketplace/LoadingFX`）は自分では見つけられません。プロジェクトの `Plugins` フォルダに置いた場合も、Claude Code がプラグインの `CLAUDE.md` を読むのはそのフォルダのファイルを開いたときだけなので、案内を書いておくのが確実です。**あなたの**プロジェクトのルートにある指示ファイルに次を貼り、パスを合わせてください:

```markdown
## LoadingFX (loading icon, spinners, asset loader)

This project uses the LoadingFX plugin. Before writing or changing loading icon, spinner,
progress bar, map travel loading or asset loading code, read the plugin's agent guide:

- Project install: `Plugins/LoadingFX/AGENTS.md`
- Engine install:  `<EngineDir>/Engine/Plugins/Marketplace/LoadingFX/AGENTS.md`
  (online copy: https://github.com/EmbarrassingMoment/LoadingFX_Dev/blob/main/Plugins/LoadingFX/AGENTS.md)

Do not edit assets inside the plugin folder; make material instances in the project.
```

| ツール | プロジェクトのルートに置くファイル |
|---|---|
| Claude Code | `CLAUDE.md`（`@Plugins/LoadingFX/AGENTS.md` だけの行を書くとガイド全体を読み込みます） |
| Codex、Cursor、Gemini CLI など | `AGENTS.md` |
| GitHub Copilot | `AGENTS.md` または `.github/copilot-instructions.md` |

ガイドは英語のみですが、どの言語で指示してもエージェントは問題なく読めます。

## 制限事項

- **エディタと PIE**: MoviePlayer が使えないため、ブロッキングロード中はローディングアイコンが止まります。ほかの機能は動きます。ブロック中も回る様子は `-game`、*Standalone Game*、パッケージ版で確認してください。
- **マップ遷移の進捗は出ません。** エンジンが報告しないためです。進捗バーはアセットロード専用です。
- ブロック中のアイコンの背景は**単色**です（`LoadingScreenBackgroundColor`、既定は黒）。直前のゲーム画面は残らないので半透明にはできず、その色への切り替えと戻りは一瞬です。
- ローディングアイコンのマテリアルは**プロジェクトで 1 つ**です。要求ごとの切り替えはありません。
- プラグインの `PlatformAllowList` は **Win64 と Linux** だけで、Linux はコンパイル確認のみです。それ以外のプラットフォームではモジュールがビルドされず、プラグインを使う Blueprint はそのプラットフォーム向けの cook に失敗します。試す場合は `LoadingFX.uplugin` の各モジュールの `PlatformAllowList` にプラットフォームを足してください。プラットフォーム固有のコードはありません。

## FAQ

### Q: LoadingFX は UEFN（Unreal Editor for Fortnite）で動作しますか？

いいえ。LoadingFX は UEFN が制限しているランタイム機能に依存しています。具体的には、C++ プラグインのロード、GameInstance サブシステム、エンジンの MoviePlayer によるローディング画面とマップロードのフック（`PreLoadMap`、`OnPrepareLoadingScreen`）、ゲームビューポートへの Slate ウィジェットの直接追加（`AddViewportWidgetContent`）が挙げられます。これらはアーキテクチャ上の根本的な依存関係であり、軽微な非互換性ではないため、ビルドフラグや条件付きコンパイルで解決できるものではありません。Epic Games が将来的に UEFN のランタイム機能を拡張した場合には、サポートの可能性を改めて検討します。

よくある質問とトラブルシューティングについては [FAQ](Docs/FAQ_JP.md) を参照してください。

## リポジトリ構成

| パス | 内容 |
|---|---|
| `Plugins/LoadingFX/` | プラグイン本体（[Fab](https://www.fab.com/listings/8907b7ec-4db6-4bd4-9f98-2052f3f23032) で配布するもの） |
| `Plugins/LoadingFX/AGENTS.md` | AI コーディングエージェント向けの使い方ガイド（プラグインに同梱） |
| `Plugins/DevMaterialTools/` | マテリアルアセットを Python スクリプトから生成するローカルのエディタツール（配布しません） |
| `Plugins/DevSampleTools/` | Blueprint サンプルをテキストから生成するローカルのエディタツール（配布しません） |
| `Source/LoadingFX_Dev/` | サンプルプロジェクトのモジュール。`LFXProto.*` の検証コマンドを含む |
| `Content/Sample/` | Blueprint のサンプルマップとウィジェット |
| `Docs/` | FAQ（英語と日本語）と、この README の画像 |

## 謝辞

スピナーの形状は [Inigo Quilez](https://iquilezles.org/) 氏が MIT ライセンスで公開しているコードをもとにしています。[`sdArc`、`sdPie`、`sdSegment`、`sdHexagon`](https://iquilezles.org/articles/distfunctions2d/)、2D で使っている [`sdRoundBox` と `sdEllipsoid` の下限距離](https://iquilezles.org/articles/distfunctions/)、Gooey / Chase の点を溶け合わせる [多項式 smooth minimum](https://iquilezles.org/articles/smin/) です。元のコードとライセンスは、関数ごとに使っているアセットの一覧と一緒にプラグインの `Source/ThirdParty/InigoQuilez` に入っています。

## ライセンス

[MIT](LICENSE)
