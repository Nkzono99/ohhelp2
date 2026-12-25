# OhHelp の仕組み

OhHelp は、MPI の PIC（particle-in-cell）計算で、process ごとの粒子の計算量をそろえるライブラリです。
この頁では、関数の使い方に入る前に、何を分担し、1 step の中でいつ何をするのかを説明します。

## 解きたい問題

PIC を領域分割で並列化すると、1 つの process が 1 つの領域を持ち、その中の粒子を計算します。
粒子が一様なら計算量はそろいますが、物体の周りや磁気圏のように粒子が集まる計算では、
混んだ領域を持つ process をほかの全 process が待つことになります。

![4 × 4 領域の粒子の偏りと、process ごとの粒子数。領域 5 に 420 粒子が集まる。OhHelp が分担した後は、どの process も 100 粒子になる](../figures/overview.svg)

OhHelp は領域の切り方を変えません。手の空いた process が、混んだ領域の粒子の一部を引き取ります。
上の図は、16 process で実際に `oh_context_transbound1()` を呼んだ結果です
（[`balance_example.c`](../figures/balance_example.c)）。最も多い process の粒子数が 420 から 100 に減っています。

## 1 つの process が持つもの

どの process も、多くて 2 つの領域を受け持ちます。

- **primary**: 自分の領域。最初から最後まで変わりません。process `m` が領域 `m` を持ちます。
- **secondary**: 手伝う領域。粒子の偏り方で変わり、無いこともあります。

![process 4 は、自分の領域 4 の粒子 60 個と、手伝う領域 5 の粒子 40 個を持つ。領域ごとに場の配列と電流・電荷の配列がある](../figures/one-process.svg)

手伝う領域の粒子を動かすには、その領域の場が要ります。そのため場と電流の配列も、primary と secondary の
2 組を用意します。受け持つ領域が 2 つを超えないので、場の配列の大きさは 2 領域分で足ります。

いま受け持っている領域の番号は `sdid` に入ります。

| | C | Fortran | 値 |
| --- | --- | --- | --- |
| 自分の領域 | `sdid[0]` | `sdid(1)` | いつも自分の rank |
| 手伝う領域 | `sdid[1]` | `sdid(2)` | 領域の番号。無ければ `-1` |

## だれがどの領域を手伝うか

1 つの領域の持ち主と、そこを手伝う process をまとめて **family** と呼びます。
場を配る、電流を合計する、といった通信は family の中だけで行います。

![手伝う関係は木になる。process 10 が根で、領域 5 の family は持ち主の process 5 と、手伝う process 0, 3, 4, 7, 8, 12](../figures/family-tree.svg)

手伝う関係は、全 process をつなぐ 1 本の木になります。混んだ領域の持ち主も、ほかの領域を手伝えます
（図の process 5 は、領域 5 の 90 粒子と領域 9 の 10 粒子を持ちます）。自分の領域だけで平均に達する process は、
木にはつながりますが、手伝う粒子は 0 個です（図の 6 と 9）。根の process には手伝う領域がなく、`sdid[1]` は `-1` です。

## 1 step の流れ

![PIC の 1 step。粒子を動かす、行き先を数える、場を解くのはアプリケーション、粒子を送る、family の中で合計する、境界を交換するのは OhHelp](../figures/pic-step.svg)

中心になるのは手順 3 の **transbound** です。領域の境界をまたいだ粒子を送り、同時に、負荷が偏っていないかを
調べて、必要なら手伝う相手を組み直します。アプリケーションは、その前に粒子の行き先を数えておきます（手順 2）。

図は Level 3 の例です。Level によって OhHelp に任せる範囲が変わります
（[Level の選び方](api-by-level.md)）。

## 分担を組み直すとき

transbound は、呼ぶたびに分担を組み直すわけではありません。いまの分担で足りるうちは、そのまま使います。

![transbound の判定。全領域の負荷が上限以下なら手伝い無し、いまの手伝い先で収まればそのまま、収まらなければ組み直す](../figures/modes.svg)

`maxfrac` は、平均より何 % 多い負荷まで許すかを決める値です。小さくすると負荷はよくそろい、組み直しが増えます。

戻り値の `mode` は 2 つのことに使います。

- 次の transbound に、そのまま渡す。
- `OH_MODE_REBALANCE_SECONDARY` なら手伝う領域が変わったので、場など、領域ごとに持つ配列を新しい領域のものに替える。

## 粒子の数え方と重み

負荷は「粒子数 × 領域の重み」です。重みの既定は 1 で、粒子数がそろうように分担します。
1 粒子の計算時間が領域によって違うとき（物体との衝突判定がある領域など）は、領域ごとに重みを付けます。

![領域 2 の重みを 3 にすると、process 2 の粒子は 120 個から 60 個に減り、粒子数 × 重みが全 process で 180 にそろう](../figures/weighted-load.svg)

この図も実際の出力です。使い方は [粒子の形と重み](v2-particle-and-weight.md#領域の重み) にあります。

## 用語

| 用語 | 意味 |
| --- | --- |
| 領域（region、subdomain） | 計算領域を process の数に切ったもの。0 から番号が付く |
| 持ち主（owner） | 領域 `m` を primary として持つ process `m` |
| helper | 領域を secondary として手伝う process |
| family | 1 つの領域の持ち主と helper |
| primary mode | どの process も手伝う領域を持たない状態 |
| secondary mode | 手伝いがある状態 |
| transbound | 粒子を送り、分担を決める関数（`oh_context_transbound1/2/3`） |
| rebalance | transbound の中で、手伝う相手を組み直すこと |
| context | OhHelp の状態をまとめた object（C は `oh_context *`、Fortran は `type(oh_context_handle)`） |
| 注入（injection） | step の途中で新しい粒子を足すこと |
| species | 粒子の種類（電子、イオンなど） |

次は、[PIC への組み込み（C）](pic-lifecycle.md) か [Fortran 版](pic-lifecycle-fortran.md) に進んでください。
分担の計算そのものを知りたいときは、設計の [Weighted Load Balancing](../design/load-balancing.md) にあります。
