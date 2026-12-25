# PIC への組み込み（C）

Fortran mirror: [pic-lifecycle-fortran.md](pic-lifecycle-fortran.md)

PIC のプログラムに OhHelp を入れる手順を、Level 3 の例で順に示します。
primary、secondary、family という言葉は [OhHelp の仕組み](concepts.md) で説明しています。

![context を使う順番。作る、設定する、結び付ける、毎 step transbound を呼ぶ、外して消す](../figures/context-lifecycle.svg)

例に出てくる記号は次のとおりです。

| 記号 | 意味 |
| --- | --- |
| `rank`, `nranks` | MPI の rank と process の数。領域の数も `nranks` |
| `nspec` | species の数 |
| `maxfrac` | 平均より何 % 多い負荷まで許すか（20 なら平均の 1.2 倍まで） |
| `pcoord`、`scoord`、`bcond`、`nbound` | 領域の分け方と境界（[領域と場の設定](level3-geometry.md#領域の分け方と境界)） |
| `ftypes`、`NFIELDS`、`FIELD_E`、`FIELD_RHO` | 場ごとの設定と、場の番号（[ftypes](level3-geometry.md#場ごとの設定-ftypes)） |
| `cfields`、`ctypes`、`EXCHANGE_E`、`EXCHANGE_RHO` | 境界の交換の設定と、交換の番号（[cfields と ctypes](level3-geometry.md#境界の交換-cfields-と-ctypes)） |
| `field_e[2]`、`rho[2]` | primary と secondary の場の配列（[場の配列を用意する](level3-geometry.md#場の配列を用意する)） |

## 1. context を作る

```c
#include "ohhelp_c.h"

oh_context *ctx = NULL;
if (oh_context_create(MPI_COMM_WORLD, &ctx) != MPI_SUCCESS)
  MPI_Abort(MPI_COMM_WORLD, 1);
oh_context_configure_particles(ctx, nspec, maxfrac);
```

context は OhHelp の状態をすべて持つ object です。communicator は中で複製されます。
独立した計算を 2 つ動かすなら、context を 2 つ作ります。

領域ごとに 1 粒子の計算時間が違うときは、ここで[重み](v2-particle-and-weight.md#領域の重み)を付けます。

## 2. 粒子の形を伝える

粒子の構造体は自由に決められます。どこに行き先の領域と species があるかを、**particle adapter** で伝えます。

```c
#include <stddef.h>   /* offsetof */

struct my_particle {
  double x, y, z, vx, vy, vz;
  int region, species;          /* species は 0 から */
};

MPI_Datatype particle_type = MPI_DATATYPE_NULL;
oh_particle_adapter_make_byte_type(sizeof(struct my_particle), &particle_type);

oh_particle_adapter adapter = oh_default_particle_adapter(particle_type);
adapter.stride = sizeof(struct my_particle);
oh_particle_adapter_use_integer_fields(
    &adapter, offsetof(struct my_particle, region), sizeof(int),
    offsetof(struct my_particle, species), sizeof(int));
oh_context_set_particle_adapter(ctx, &adapter);
MPI_Type_free(&particle_type);  /* context が写しを持つ */
```

![粒子の構造体と adapter の設定。region と species の位置、stride を伝える](../figures/particle-adapter.svg)

行き先を座標から求めさせる方法（`oh3_particle_adapter_use_subdomain_position_fields()`）は
[粒子の形と重み](v2-particle-and-weight.md#座標で行き先を決めるlevel-3) にあります。
項目ごとに別の配列を持つプログラムでは、代わりに [SoA](soa-particles.md) を使います。

## 3. 領域と場を設定する

```c
int fsizes[NFIELDS][3][2];
oh_context_configure_level3(ctx, pcoord, NULL, &scoord[0][0], nbound,
                            &bcond[0][0], NULL, &ftypes[0][0], cfields,
                            &ctypes[0][0][0][0], &fsizes[0][0][0]);
```

領域の分け方、境界の種類、場の配列で受け渡す範囲を渡します。`fsizes` には、場の配列に要る大きさが返ります。
それぞれの引数の書き方は [領域と場の設定](level3-geometry.md) にあります。

領域の範囲は `sdoms[m][d][0]` 以上 `sdoms[m][d][1]` 未満です。library が決めた値は次で受け取ります。

```c
int (*sdoms)[3][2] = malloc(sizeof(int[3][2]) * nranks);
oh_context_get_level3_geometry(ctx, &sdoms[0][0][0], NULL, 0, NULL);
```

> **Level 1・2 でも、領域の隣接関係は要ります。** transbound は隣の領域を知っている前提で動くので、
> この設定を省くと、粒子を分担する段で `PARTICLE TRANSFER SCHEDULING ERROR` で止まります。
> 場を任せないときは、`ftypes` から後ろを `NULL` にします。

## 4. 粒子と、数を入れる配列を結び付ける

```c
int maxlocalp = oh_context_max_local_particles_for_capacity(
    ctx, global_particle_limit, capacity_percent, min_margin);
struct my_particle *particles = malloc(sizeof(*particles) * maxlocalp);

int sdid[2] = {rank, -1};
int *nphgram = calloc(2 * nspec * nranks, sizeof(int));
int *totalp = calloc(2 * nspec, sizeof(int));
int pbase[3] = {0, 0, 0};
int *nphgram_slot = nphgram, *totalp_slot = totalp, *pbase_slot = pbase;

oh_context_bind_region_ids(ctx, sdid, OH_PARTICLES_BORROWED);
oh_context_bind_particles(ctx, particles, maxlocalp, OH_PARTICLES_BORROWED);
oh_context_bind_particle_accounting(ctx, &nphgram_slot, &totalp_slot,
                                    &pbase_slot, OH_PARTICLES_BORROWED);
```

`OH_PARTICLES_BORROWED` は、配列の持ち主がアプリケーションのままという意味です。OhHelp は中身を書き換えますが、
解放はしません。配列は、結び付けを外すまで残しておきます。

| 配列 | 書く側 | 中身 |
| --- | --- | --- |
| `sdid[2]` | OhHelp | 受け持っている領域の番号 |
| `nphgram` | アプリケーション | 粒子の行き先ごとの数。transbound が終わると 0 に戻る |
| `totalp` | OhHelp | transbound の後の、primary / secondary と species ごとの粒子数 |
| `pbase[3]` | OhHelp | transbound の後の、primary と secondary の区切り。`pbase[0]` はアプリケーションが 0 にしておく |

`maxlocalp` は 1 process が持てる粒子の数です。`maxfrac` とは別に、粒子を一度に多く足す step の余裕も見込んで決めます。
上の関数は、1 process あたりの平均に `capacity_percent` % を足した数を返します（余裕は `min_margin` 個以上）。
初期配置で一部の process に偏る粒子も、この中に収めます。

> **`maxlocalp` は余裕を持たせてください。** transbound の後の粒子数が `maxlocalp` を超えても、構造体の配列（AoS）では
> 検査が無く、表示なしで配列の後ろに書き込みます。重みを付けると、軽い領域を持つ process の粒子数は平均より多くなります。

## 5. 初期配置をならす

粒子を buffer の先頭から species ごとにまとめて置き、数えてから最初の transbound を呼びます。
次の例は、どの process も自分の領域の粒子だけを置いたときです。

```c
#define NPHGRAM(side, s, m) nphgram[(m) + nranks * ((s) + nspec * (side))]

/* particles[0..n-1] に、species 0, 1, … の順に粒子を置いた後 */
for (int i = 0; i < n; i++) {
  particles[i].region = rank;
  NPHGRAM(0, particles[i].species, rank)++;
}
oh_context_set_total_particles(ctx);
int mode = oh_context_transbound3(ctx, OH_MODE_NORMAL_PRIMARY, 0);
```

粒子が自分の領域の外にもあるときは、`region` を次の値にして、その領域で数えます。最初の transbound が持ち主へ送ります。

```c
particles[i].region = oh_context_map_particle_to_subdomain(
    ctx, particles[i].x, particles[i].y, particles[i].z);
```

`oh_context_set_total_particles()` は、`nphgram` から粒子の総数を決める関数です。最初の transbound と、
最初の粒子の注入の前に呼びます。transbound の最後の引数 `stats` には 0 を渡します。

初期の場があるときは、ここで `oh_context_bcast_field()` を呼び、手伝う process に配ります。

## 6. 毎 step の処理

transbound が終わると、粒子は primary、secondary の順に、species ごとに並んでいます。

![transbound の後の粒子の buffer。primary が pbase[0] から pbase[1]、secondary が pbase[1] から pbase[2]](../figures/buffer-layout.svg)

粒子の loop は、この 2 つの範囲を同じ形で回します。

```c
for (int step = 0; step < nsteps; step++) {
  /* (1) 粒子を動かし、(2) 行き先を書いて数える */
  for (int side = 0; side < 2; side++) {
    if (sdid[side] < 0) continue;
    for (int i = pbase[side]; i < pbase[side + 1]; i++) {
      struct my_particle *p = &particles[i];
      push(p, field_e[side], sdoms[sdid[side]]);
      p->region = oh_context_map_particle_to_neighbor(ctx, &p->x, &p->y,
                                                      &p->z, side);
      if (p->region >= 0) NPHGRAM(side, p->species, p->region)++;
    }
  }

  /* (3) 粒子を送る。前の戻り値を渡す */
  mode = oh_context_transbound3(ctx, mode, 0);

  /* (4) 電荷を足す。0 で始め、primary と secondary を別々の配列に */
  clear(rho[0]);
  clear(rho[1]);
  for (int side = 0; side < 2; side++) {
    if (sdid[side] < 0) continue;
    for (int i = pbase[side]; i < pbase[side + 1]; i++)
      deposit(&particles[i], rho[side], sdoms[sdid[side]]);
  }

  /* (5) family の中で合計し、(6) 隣の領域と境界の面を交換する */
  oh_context_reduce_field(ctx, rho[0], rho[1], FIELD_RHO);
  oh_context_exchange_borders(ctx, rho[0], rho[1], EXCHANGE_RHO, 0);
  add_received_planes(rho[0]);

  /* (7) 自分の領域の場を解き、(8) 境界を交換して family に配る */
  solve_field(field_e[0], rho[0]);
  oh_context_exchange_borders(ctx, field_e[0], field_e[1], EXCHANGE_E, 0);
  oh_context_bcast_field(ctx, field_e[0], field_e[1], FIELD_E);
}
```

番号は [1 step の流れの図](concepts.md#1-step-の流れ) と同じです。`push`、`clear`、`deposit`、
`add_received_planes`、`solve_field` は、アプリケーションが用意する関数です。
`field_e[side]` と `rho[side]` は、領域の原点の格子点を指します（[場の配列の用意](level3-geometry.md#場の配列を用意する)）。

### 行き先を数える

`nphgram` には、自分が持つ粒子を、いまの側（primary / secondary）、species、行き先の領域で分けて数えます。

![nphgram の数え方。process 4 が領域 4 の粒子 60 個と領域 5 の粒子 40 個を、行き先の領域ごとに数える](../figures/counting.svg)

- `oh_context_map_particle_to_neighbor()` は、周期境界を越えた粒子の座標を反対側に直し、行き先の領域を返します。
  開いた境界から出た粒子には `-1` を返します。`-1` の粒子は数えません。次の transbound で消えます。
- この関数が見つけるのは、いまの領域とその隣だけです。1 step で隣より遠くへ動く粒子があるなら、
  全領域から探す `oh_context_map_particle_to_subdomain()` を使います（周期境界は自分で直します）。
- 粒子の `region` と `nphgram` が食い違うと、粒子を正しく送れません。必ず両方に書きます。

### 戻り値の mode

- **次の transbound には、前の戻り値を渡します。** 毎回 `OH_MODE_NORMAL_PRIMARY` を渡すと、手伝いが始まった次の step で
  止まります。
- 戻り値は `OH_MODE_NORMAL_PRIMARY`、`OH_MODE_NORMAL_SECONDARY`、`OH_MODE_REBALANCE_SECONDARY` のどれかです。
  意味は [仕組みの頁の図](concepts.md#分担を組み直すとき) にあります。
- **`OH_MODE_REBALANCE_SECONDARY` なら、手伝う領域が変わっています。** 領域ごとに持ち続ける配列は、
  新しい領域のものに替えます。上の loop は、場を毎 step (8) で配り、電荷を毎 step 0 から足すので、替えるものはありません。
  helper も場を解く組み方（`oh_context_allreduce_field()` で合計を全員に配り、primary と secondary の両方を進める）では、
  次のように場を配り直します。

  ```c
  if (mode == OH_MODE_REBALANCE_SECONDARY)
    oh_context_bcast_field(ctx, field_e[0], field_e[1], FIELD_E);
  ```

`sdid` を結び付けていないときは、`oh_context_get_region_ids(ctx, ids)` で同じ値を写し取れます。

## 粒子を足す

step の途中で粒子を足すには、粒子を 1 つ用意して渡します。OhHelp が buffer の後ろに写し、行き先を数えます。

```c
struct my_particle p = make_new_particle();   /* region と species も入れる */
struct my_particle *copy = oh_context_inject_particle_get(ctx, &p);
```

足した粒子は、次の transbound で primary か secondary の並びに入ります。戻り値は、buffer の中の写しを指します
（Fortran では `type(c_ptr)` で返ります）。

足した粒子を取り消すときや、行き先を変えるときは、数も合わせます。

```c
oh_context_remove_injected_particle(ctx, copy);   /* 数を戻す */
copy->region = new_region;                        /* 座標も直す */
oh_context_remap_injected_particle(ctx, copy);    /* 新しい行き先で数える */
```

![粒子を足す関数と、行き先ごとの数の変化。remove を呼ばずに remap すると二重に数えられる](../figures/injection.svg)

- `oh_context_remap_injected_particle()` は加算だけをします。先に remove を呼ばないと、前の数が残ります。
- `region` を負にするだけでは、数は戻りません。
- 行き先を[座標で決める](v2-particle-and-weight.md#座標で行き先を決めるlevel-3) adapter では、取り消しに座標の変更も要ります。
- 粒子を足した後に `oh_context_set_total_particles()` を呼ぶと、その粒子はふつうの粒子として確定し、
  remove と remap は使えなくなります。

## 終わり

```c
oh_context_unbind_particle_accounting(ctx);
oh_context_unbind_particles(ctx);
oh_context_unbind_region_ids(ctx);
oh_context_destroy(ctx);     /* MPI_Finalize() より前に */
```

## 止まったとき

| 表示 | 見るところ |
| --- | --- |
| `currmode given to oh_transbound() does not match with that the library maintains` | transbound に、前の戻り値を渡していない |
| `PARTICLE TRANSFER SCHEDULING ERROR` | 領域の設定（手順 3）をしていない |
| `particle accounting is not bound` | 手順 4 の `oh_context_bind_particle_accounting()` が無い |
| `local particle buffer overflow on rank …` | 粒子を足すときか数えるときに、`maxlocalp` を超えた |
| 表示なしで粒子やほかの配列が壊れる | transbound の後の粒子数が `maxlocalp` を超えていないか（AoS では検査が無い） |
| `… cannot change particle layout while particles are bound` | adapter を変える前に `oh_context_unbind_particles()` が要る |

上の 3 つは、このとおりに間違えた短いプログラムで表示を確かめたものです。
