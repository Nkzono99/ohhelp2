# 領域と場の設定（C / Fortran）

`oh_context_configure_level3()` に渡す引数と、場の配列の用意のしかたをまとめます。
例はすべて同じ計算です: 23 × 14 × 6 格子を 3 × 2 × 1 の領域に分け、電場 E と電荷密度 rho を持ちます。
x と y は周期境界、z は両端が開いた境界です。

```c
oh_context_configure_level3(ctx, pcoord, sdoms, scoord, nbound, bcond, bounds,
                            ftypes, cfields, ctypes, fsizes);
```

| 引数 | 形（C） | 決めること |
| --- | --- | --- |
| `pcoord` | `[3]` | 各軸の領域の数。積は process の数と同じにする |
| `sdoms` | `[N][3][2]` | 領域の範囲を自分で決めるとき。`NULL` なら `pcoord` で等分する |
| `scoord` | `[3][2]` | 計算領域全体の範囲 |
| `nbound` | 整数 | 境界の種類の数 |
| `bcond` | `[3][2]` | 計算領域の端の境界の種類 |
| `bounds` | `[N][3][2]` | `sdoms` を渡すときの、領域ごとの境界の種類 |
| `ftypes` | `[][7]` | 場ごとの要素の数と、family で受け渡す範囲 |
| `cfields` | `[]` | 境界の交換が、それぞれどの場を扱うか |
| `ctypes` | `[][nbound][2][3]` | 境界の交換が運ぶ面 |
| `fsizes` | `[][3][2]` | 出力。場の配列に要る大きさ |

`N` は領域の数（= process の数）です。Fortran の配列は添字の順が逆になり、`ctypes(3,2,nbound,*)` のように宣言します。
値は C と同じで、場や境界の番号も 0 から数えます。

`OH_DIMENSION` を 1 か 2 にして build したときは、表の `3`（軸の数）がその値になります。`ctypes` の最後の 3 は変わりません。

## 領域の分け方と境界

![23 × 14 格子を 3 × 2 の領域に分ける。x は 7, 8, 8 格子。bcond の 0 は周期境界、1 以上は端で終わる境界](../figures/geometry.svg)

```c
int pcoord[3] = {3, 2, 1};
int scoord[3][2] = {{0, 23}, {0, 14}, {0, 6}};
int bcond[3][2] = {{0, 0}, {0, 0}, {1, 1}};   /* nbound = 2 */
```

- 領域の番号は x が先に進みます。rank `m` の process が、領域 `m` を持ちます。
- 割り切れない軸では、番号の大きい側の領域が 1 格子広くなります。
- 境界の種類は `0` から `nbound - 1` までの番号です。`0` は隣がある面で、計算領域の端では周期境界になります。
  `1` 以上は端で終わる境界で、`ctypes` で種類ごとに別の指定を書けます。

`sdoms` に `NULL` を渡したときの領域の範囲は、[`oh_context_get_level3_geometry()`](pic-lifecycle.md#3-領域と場を設定する) で受け取ります。
`sdoms` を自分で渡すときは、`scoord` と `bcond` は使われません。代わりに `bounds` で領域ごとの境界を渡します
（`NULL` ならすべて `0`）。その場合も `pcoord` から隣を決めるので、隣り合う領域の面の範囲は一致していなければなりません。

Level 1・2 で使うときや、場の通信を自分で行うときは、`ftypes` から後ろを `NULL` にします。

### 座標の単位

粒子の座標は、`scoord` と同じ、計算領域全体の座標で渡します。単位は格子の幅です。m などの単位で持つプログラムは、
`oh_context_configure_level3()` のすぐ後に、格子の幅を 1 度だけ伝えます。

```c
double size[3] = {dx, dy, dz};
oh_context_grid_size(ctx, size);
```

Fortran では `call oh_context_grid_size(ctx, size)` です（`size` は `real(c_double), target`）。
`scoord` と `sdoms` は、格子の数のままです。

## 場ごとの設定: ftypes

`ftypes` は、場 1 つにつき 7 個の整数です。

```c
enum { FIELD_E, FIELD_RHO, NFIELDS };
int ftypes[NFIELDS + 1][7] = {
  /* 要素の数, 余分に確保, bcast の範囲, reduce の範囲 */
  {3,          0, 0,       0, 1,         0, 0},   /* E */
  {1,          0, 0,       0, 0,         0, 1},   /* rho */
  {0}                                             /* 終わりの印 */
};
```

範囲は、領域の下端と上端からのずれで書きます。領域の格子の数を `S` とすると、`{0, 1}` は格子点 `0` から `S` までです。

![領域の格子点と、ftypes の範囲、fsizes の返す大きさ。E は点 0 から S を配り、rho は点 0 から S を合計する](../figures/field-array.svg)

- 粒子に力を補間するには、領域の両端の格子点が要るので、E を配る範囲は `{0, 1}` です。
- 粒子の電荷は両端の格子点にも入るので、rho を合計する範囲も `{0, 1}` です。
- 場の番号は、この表の並びの順です。`oh_context_bcast_field()` などの最後の引数に使います。

### family の中の通信

![場を配る、持ち主に合計する、全員に合計を配る、の 3 つの通信](../figures/family-fields.svg)

| 関数 | 動き | 使う範囲 |
| --- | --- | --- |
| `oh_context_bcast_field` | 持ち主の primary の配列を、手伝う process の secondary の配列に写す | bcast |
| `oh_context_reduce_field` | 手伝う process の secondary の配列を、持ち主の primary の配列に足す | reduce |
| `oh_context_allreduce_field` | 合計を、family の全員が持つ | reduce |

bcast と reduce は、範囲の始めの格子点から終わりの格子点までを、memory の上の 1 かたまりとして送ります。
その間にある範囲外の格子点（`rho` の点 `-1` など）も、一緒に写され、足されます。

## 場の配列を用意する

`fsizes[f][d]` は、場 `f` の軸 `d` に要る格子点の範囲 `{下端, 上端}` です。上端の点は含みません。
どの領域を手伝ってもよいように、いちばん広い領域に合わせた大きさが返ります。

```c
int es = ftypes[f][0];
ptrdiff_t nx = fsizes[f][0][1] - fsizes[f][0][0];
ptrdiff_t ny = fsizes[f][1][1] - fsizes[f][1][0];
ptrdiff_t nz = fsizes[f][2][1] - fsizes[f][2][0];
ptrdiff_t len = es * nx * ny * nz;
double *base = calloc(2 * len, sizeof(double));   /* primary と secondary */

/* 領域の原点の格子点 (0,0,0) を指す pointer */
field[f][0] = base - es * (fsizes[f][0][0] +
                           nx * (fsizes[f][1][0] + ny * fsizes[f][2][0]));
field[f][1] = field[f][0] + len;
```

格子点 `(i, j, k)` の要素 `c` は、`field[f][side][c + es * (i + nx * (j + ny * k))]` です。
要素が先、次に x、y、z の順に並びます。値は `double` です。

Fortran では、下端を `fsizes` に合わせて宣言し、点 `(0,0,0)` の番地を渡します。

```fortran
real(c_double), allocatable, target :: ef(:,:,:,:,:)

allocate(ef(3, fsizes(1,1,1):fsizes(2,1,1)-1, &
               fsizes(1,2,1):fsizes(2,2,1)-1, &
               fsizes(1,3,1):fsizes(2,3,1)-1, 2))
call oh_context_bcast_field(ctx, c_loc(ef(1,0,0,0,1)), &
                            c_loc(ef(1,0,0,0,2)), field_e)
```

## 境界の交換: cfields と ctypes

`cfields` は交換ごとの場の番号を並べ、負の値で終わります。`ctypes` は、交換ごと、境界の種類ごと、向きごとに、
`{from, to, size}` を 3 個の整数で書きます。

```c
enum { EXCHANGE_E, EXCHANGE_RHO, NEXCHANGES };
int cfields[NEXCHANGES + 1] = {FIELD_E, FIELD_RHO, -1};
int ctypes[NEXCHANGES][2][2][3] = {
  /*  境界 0: 下向き, 上向き    境界 1: 下向き, 上向き */
  {{{0, 0, 1}, {0, 0, 0}},   {{0, 1, 0}, {1, 0, 0}}},   /* E */
  {{{0, 0, 0}, {0, -1, 1}},  {{0, 1, 0}, {1, 0, 0}}}    /* rho */
};
```

| 向き | 送る面 | 受け取る面 |
| --- | --- | --- |
| 下向き（下側の隣へ） | 点 `from` から `size` 枚 | 点 `S + to` から `size` 枚 |
| 上向き（上側の隣へ） | 点 `S + from` から `size` 枚 | 点 `to` から `size` 枚 |

![E は隣の点 0 を自分の点 S に写す。rho は自分の点 S を隣の点 -1 に渡し、アプリケーションが点 0 に足す](../figures/border-exchange.svg)

**E** は、隣が計算した点 `0` の値を、自分の点 `S` に写します。**rho** は、点 `S` に入った電荷を上側の隣へ渡します。
OhHelp は受け取った面を点 `-1` に置くだけなので、点 `0` に足すのはアプリケーションです。

```c
/* 領域の格子の数を S[3] として、rho の点 -1 を点 0 に足す（z は開いた境界なので不要） */
for (int k = 0; k <= S[2]; k++)
  for (int j = -1; j <= S[1]; j++)
    RHO(0, j, k) += RHO(-1, j, k);
for (int k = 0; k <= S[2]; k++)
  for (int i = 0; i <= S[0]; i++)
    RHO(i, 0, k) += RHO(i, -1, k);
```

`RHO(i, j, k)` は上の式で格子点を指す macro です。交換は x、y、z の順に進み、後の軸は、先の軸で受け取った面も運びます。
角の点の電荷も、この順に足せば正しく集まります。

`oh_context_exchange_borders()` の最後の引数 `bcast` を 1 にすると、受け取った面を、手伝う process の secondary の配列にも配ります。

### 開いた境界の指定

開いた境界では面を送らないので、`size` は 0 です。ただし、`from` と `to` を 0 のままにすると、
**ほかの軸の交換が、開いた端の格子点を運ばなくなります**。

![開いた境界の from と to が 0 だと、x 方向の交換が z の端の点 S を運ばない。1 にすると運ぶ](../figures/open-boundary.svg)

ある軸の交換が運ぶ面の広さは、ほかの軸の `from`、`to`、`size` から決まるためです。
端の点 `S` まで場を持つ計算では、上の例のように `{{0, 1, 0}, {1, 0, 0}}` と書きます。

## Fortran での指定

```fortran
integer(c_int), target :: pcoord(3), scoord(2,3), bcond(2,3)
integer(c_int), target :: ftypes(7,3), cfields(3), ctypes(3,2,2,2)
integer(c_int), target :: fsizes(2,3,2)
integer(c_int), parameter :: field_e = 0, field_rho = 1
integer(c_int), parameter :: exchange_e = 0, exchange_rho = 1

pcoord = [3, 2, 1]
scoord = reshape([0, 23, 0, 14, 0, 6], [2, 3])
bcond = reshape([0, 0, 0, 0, 1, 1], [2, 3])
ftypes = reshape([3, 0,0, 0,1, 0,0, &
                  1, 0,0, 0,0, 0,1, &
                  0, 0,0, 0,0, 0,0], [7, 3])
cfields = [field_e, field_rho, -1_c_int]
ctypes = reshape([0,0,1, 0,0,0,  0,1,0, 1,0,0, &
                  0,0,0, 0,-1,1, 0,1,0, 1,0,0], [3, 2, 2, 2])

call oh_context_configure_level3(ctx, c_loc(pcoord(1)), c_null_ptr, &
  c_loc(scoord(1,1)), 2_c_int, c_loc(bcond(1,1)), c_null_ptr, &
  c_loc(ftypes(1,1)), c_loc(cfields(1)), c_loc(ctypes(1,1,1,1)), &
  c_loc(fsizes(1,1,1)))
```

領域の範囲は、下端の番号を 0 にした配列で受け取ると、領域の番号をそのまま添字に使えます。

```fortran
integer(c_int), allocatable, target :: sdoms(:,:,:)
allocate(sdoms(2, 3, 0:nranks-1))
call oh_context_get_level3_geometry(ctx, c_loc(sdoms(1,1,0)), c_null_ptr, &
                                    0_c_int, c_null_ptr, ierr)
```

v1 の Fortran code が持つ、1 から数える境界の番号の扱いは [添字の約束](../design/index-conventions.md) にあります。

## 間違えやすいところ

| 症状 | 見るところ |
| --- | --- |
| 開いた境界の近くだけ、隣の領域との境目で場や電荷がずれる | 開いた境界の `from`、`to`（[上の節](#開いた境界の指定)） |
| 電荷の合計が粒子の数と合わない | 受け取った点 `-1` を点 `0` に足しているか。端の点 `0` と `S` を二重に数えていないか |
| 手伝う領域の粒子だけ力がおかしい | bcast の範囲が、補間に使う点を含んでいるか。境界の交換を bcast より先に行っているか |
| `Level 3 field configuration requires ctypes when cfields defines boundary exchanges` | `cfields` を渡して `ctypes` を渡していない |
| `… field type … outside configured range` | 場の番号を 1 から数えていないか |
