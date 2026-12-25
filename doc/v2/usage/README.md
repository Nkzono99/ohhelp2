# OhHelp v2 の使い方

PIC のプログラムに OhHelp を組み込む人のための文書です。

## 読む順番

1. [OhHelp の仕組み](concepts.md): 何を分担し、1 step の中でいつ何をするか
2. PIC への組み込み: 呼ぶ関数を順番に
   - [C](pic-lifecycle.md)
   - [Fortran](pic-lifecycle-fortran.md)
3. [領域と場の設定](level3-geometry.md): 領域の分け方、境界、場の配列と通信の指定（C / Fortran）

## 必要になったら

| 知りたいこと | 頁 |
| --- | --- |
| どこまで OhHelp に任せるか、関数の一覧 | Level の選び方と API（[C](api-by-level.md)、[Fortran](api-by-level-fortran.md)） |
| 自分の粒子の構造体を使う、領域ごとに重みを付ける | 粒子の形と重み（[C](v2-particle-and-weight.md)、[Fortran](v2-particle-and-weight-fortran.md)） |
| 粒子を項目ごとの配列で持つ | [SoA で粒子を持つ](soa-particles.md) |
| 番号を 0 と 1 のどちらから数えるか | [添字の約束](../design/index-conventions.md) |
| エラーで止まった | [止まったとき](pic-lifecycle.md#止まったとき)、[領域と場で間違えやすいところ](level3-geometry.md#間違えやすいところ) |

## 使える範囲

| 項目 | C | Fortran（`ohhelp_v2` module） |
| --- | --- | --- |
| Level 1〜3（context） | ○ | ○ |
| 領域ごとの重み | ○ | ○ |
| 自由な形の粒子（AoS） | ○ | ○ |
| SoA | Level 2・3 の context、Level 4 | Level 2・3 の context、Level 4 |
| v1 の初期化の引数をそのまま使う | `oh2_init()` / `oh3_init()` | `oh2_init_raw()` / `oh3_init_raw()` |
| Level 4p / 4s | ○ | ○（module `ohhelp4p` / `ohhelp4s`） |

Fortran からも Level 1-4 は利用対象です。任意の Fortran 粒子 layout は、adapter か SoA で扱えます。

## 動く例

| file | 内容 |
| --- | --- |
| [`sample/v2_context_level2_custom_particle.c`](../../../sample/v2_context_level2_custom_particle.c)、[`.F90`](../../../sample/v2_context_level2_custom_particle.F90) | v2 heap context と custom particle adapter の最小の例（Level 2） |
| [`figures/balance_example.c`](../figures/balance_example.c) | 仕組みの頁の図の数値を出した例（Level 1） |

`sample/sample.F90` は legacy（v1）の書き方の例で、compile だけを確かめています。
