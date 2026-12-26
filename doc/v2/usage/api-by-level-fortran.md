# Level の選び方と API（Fortran）

C mirror: [api-by-level.md](api-by-level.md)

OhHelp には 4 つの Level があり、数が大きいほど多くの仕事を任せられます。

![Level ごとの受け持ち。Level 1 は分担と family の通信、Level 2 は粒子の転送、Level 3 は座標から領域を求めることと場の通信、Level 4 は格子点ごとの並べ替えまで受け持つ](../figures/levels.svg)

| 選ぶもの | 向いているプログラム |
| --- | --- |
| **Level 3** | 新しく組み込む PIC の標準。迷ったらこれ |
| Level 2 | 場の通信や、座標から領域を求める処理を既に持っている |
| Level 1 | 粒子の通信まで自分で持っていて、分担だけを決めてほしい |
| Level 4p / 4s | 粒子を格子点ごとに並べた状態に保ちたい |

Fortran では `ohhelp_v2` の opaque handle を使います。

```fortran
use iso_c_binding
use ohhelp_v2

type(oh_context_handle) :: ctx
```

1 つの context（heap-owned context）は、adapter、重み、buffer、領域の設定をそれぞれ別に持つので、
1 つの program で複数の計算を動かせます。Level 4p / 4s だけは、[別の入口](#level-4p4s)から使います。

## 共通の手続き

順番と使い方は [PIC への組み込み](pic-lifecycle-fortran.md) にあります。

| 手続き | すること |
| --- | --- |
| `oh_context_create` / `oh_context_destroy` | context を作る、消す |
| `oh_context_configure_particles` | species の数と、負荷の上限（`maxfrac`） |
| `oh_context_set_region_weights` | [領域の重み](v2-particle-and-weight-fortran.md#領域の重み) |
| `oh_context_set_process_loads` | [process に固有の負荷](v2-particle-and-weight-fortran.md#process-に固有の負荷) |
| `oh_context_configure_level3` | [領域と場の設定](level3-geometry.md)。Level 1・2 でも領域の部分は要る |
| `oh_context_get_level3_geometry` | 領域の範囲と境界を受け取る |
| `oh_context_bind_region_ids` / `oh_context_get_region_ids` | `sdid` を結び付ける、写し取る |
| `oh_context_bind_particle_accounting` | `nphgram`、`totalp`、`pbase` を結び付ける |

### transbound と mode

```fortran
mode = oh_context_transbound3(ctx, mode, 0_c_int)   ! Level 1、2 では transbound1、transbound2
```

引数の `mode` には前の戻り値を渡します（最初は `OH_MODE_NORMAL_PRIMARY`）。戻り値は次の 3 つです。

| 定数 | 値 | 状態 |
| --- | --- | --- |
| `OH_MODE_NORMAL_PRIMARY` | 0 | 手伝いが無い |
| `OH_MODE_NORMAL_SECONDARY` | 1 | 手伝いがあり、相手は前と同じ |
| `OH_MODE_REBALANCE_SECONDARY` | -1 | 手伝う相手を組み直した |

`OH_MODE_ANY_PRIMARY` と `OH_MODE_ANY_SECONDARY` は v1 の符号に合わせた定数で、Level 1〜3 の戻り値には出てきません。

### 番号

- 場の `ftype` と交換の `ctype` は 0 から数えます。1 から数える v1 の番号を受け取る wrapper を書くなら、1 を引いてから渡し、
  0 以下を拒みます。
- `sdid(1)` は自分の領域、`sdid(2)` は手伝う領域です。手伝う領域が無ければ `-1` です。
- `pbase` は粒子の配列の中の位置で、Fortran の下限の番号ではありません。`pbase(2)` は primary と secondary の区切り、
  `pbase(3)` は手元の粒子の総数です。

番号の決まりの全体は [添字の約束](../design/index-conventions.md) にあります。

## Level 1

分担を決め、family の communicator を作ります。粒子はアプリケーションが送ります。

| 手続き | すること |
| --- | --- |
| `oh_context_transbound1` | 行き先ごとの数から、分担を決める |
| `oh_context_broadcast` | family の中で配る |
| `oh_context_reduce` / `oh_context_all_reduce` | family の中で合計する |

粒子の buffer は要りません。`oh_context_bind_particles()` を除いた手順で使います。`sdid` と `totalp` は更新されますが、
`pbase` は更新されません。粒子の並びはアプリケーションが決めます。どの process へ何個送るかの表
（v1 の `rcounts` / `scounts`）を、context に結び付ける方法はまだありません。粒子の通信を持っていないなら、Level 2 を使ってください。

## Level 2

粒子の転送と、配列の並べ直しが加わります。粒子の `region` に行き先を書き、数えてから呼びます。

```fortran
type(oh_particle_adapter_handle) :: adapter
type(c_ptr) :: particles_ptr, sdid_ptr, nphgram_ptr, totalp_ptr, pbase_ptr

call oh_particle_adapter_create_byte(adapter, stride, ierr)
call oh_particle_adapter_use_integer_fields(adapter, region_offset, &
                                            region_size, species_offset, &
                                            species_size)
call oh_context_set_particle_adapter(ctx, adapter)
call oh_particle_adapter_destroy(adapter)

! 場は任せないので、領域の設定だけを渡す
call oh_context_configure_level3(ctx, c_loc(pcoord(1)), c_null_ptr, &
  c_loc(scoord(1,1)), nbound, c_loc(bcond(1,1)), c_null_ptr, &
  c_null_ptr, c_null_ptr, c_null_ptr, c_null_ptr)

particles_ptr = c_loc(particles(1))
sdid_ptr = c_loc(sdid(1))
nphgram_ptr = c_loc(nphgram(1,1,1))
totalp_ptr = c_loc(totalp(1,1))
pbase_ptr = c_loc(pbase(1))
call oh_context_bind_region_ids(ctx, sdid_ptr, OH_PARTICLES_BORROWED)
call oh_context_bind_particles(ctx, particles_ptr, maxlocalp, &
                               OH_PARTICLES_BORROWED)
call oh_context_bind_particle_accounting(ctx, nphgram_ptr, totalp_ptr, &
                                         pbase_ptr, OH_PARTICLES_BORROWED)
mode = oh_context_transbound2(ctx, mode, 0_c_int)
```

| 手続き | すること |
| --- | --- |
| `oh_context_transbound2` | 分担を決め、粒子を送り、primary と secondary、species ごとに並べる |
| `oh_context_bind_particles` | 粒子の配列を結び付ける |
| `oh_context_max_local_particles_for_capacity` | 配列の大きさ（buffer capacity）を見積もる。`maxfrac` とは別に決める |
| `oh_context_inject_particle_get` | [粒子を足す](pic-lifecycle-fortran.md#粒子を足す) |
| `oh_context_remove_injected_particle` / `oh_context_remap_injected_particle` | 足した粒子の数を戻す、数え直す |

動く最小の例が [`sample/v2_context_level2_custom_particle.F90`](../../../sample/v2_context_level2_custom_particle.F90) にあります。

## Level 3

座標から行き先を求める関数と、場の通信が加わります。

| 手続き | すること |
| --- | --- |
| `oh_context_transbound3` | Level 2 と同じ |
| `oh_context_map_particle_to_neighbor` | 座標から行き先を求める。隣まで。周期境界の座標も直す |
| `oh_context_map_particle_to_subdomain` | 座標から行き先を求める。全領域から探す |
| `oh_context_bcast_field` | 場を family に配る |
| `oh_context_reduce_field` / `oh_context_allreduce_field` | 電流・電荷を family の中で合計する |
| `oh_context_exchange_borders` | 隣の領域と境界の面を交換する |

場の配列は `c_loc()` で、領域の原点の格子点を渡します。例は [領域と場の設定](level3-geometry.md) にあります。

## raw init bridge

v1 の初期化の引数を既に持つプログラムは、`oh2_init_raw()` / `oh3_init_raw()` で既定の context を初期化し、
その後は `oh_context_transbound3()` など、`oh_context_*` の手続きを使えます。領域と場の設定は初期化の引数で渡すので、
`oh_context_configure_level3()` と `oh_context_get_level3_geometry()` は使えません。粒子の形は自由で、配列はどれも `type(c_ptr)` で渡します。

```fortran
type(c_ptr) :: pbuf

call oh_particle_adapter_create_byte(adapter, stride, ierr)
call oh_particle_adapter_use_integer_fields(adapter, region_offset, &
                                            region_size, species_offset, &
                                            species_size)
call oh_particle_adapter_use_level3_position_fields(adapter, x_offset, &
                                                    y_offset, z_offset)
call oh_set_particle_adapter(adapter)          ! 既定の context に設定する
call oh_particle_adapter_destroy(adapter)

pbuf = c_loc(particles(1))
pcoord_ptr = c_loc(pcoord(1))
sdoms_ptr = c_loc(sdoms(1))
scoord_ptr = c_loc(scoord(1))
bcond_ptr = c_loc(bcond(1))
bounds_ptr = c_loc(bounds(1))
ftypes_ptr = c_loc(ftypes(1))
cfields_ptr = c_loc(cfields(1))
ctypes_ptr = c_loc(ctypes(1))
fsizes_ptr = c_loc(fsizes(1))
call oh3_init_raw(sdid_ptr, nspec, maxfrac, nphgram_ptr, totalp_ptr, pbuf, &
                  pbase_ptr, maxlocalp, mycomm_ptr, nbor_ptr, pcoord_ptr, &
                  sdoms_ptr, scoord_ptr, nbound, bcond_ptr, bounds_ptr, &
                  ftypes_ptr, cfields_ptr, ctypes_ptr, fsizes_ptr, stats, &
                  repiter, verbose)
ctx = oh_default_context()
```

- `pbuf` は inout pointer slot です。値が `c_null_ptr` なら library が配列を確保します。
  `sdid`、`nphgram`、`totalp`、`pbase`、`pcoord` には、実際の配列を渡します。
- 引数の配列の番号は v1 の Fortran と同じく 1 から数えます。初期化の後に呼ぶ `oh_context_*` の `ftype` と `ctype` は 0 からです。

context を自分で作り、v1 の領域の配列（1 から数える境界の番号と、`sdoms` で等分を指示する印）だけを使いたいときは、
`oh_context_configure_level3_legacy()` があります。

- 境界の番号は 0 からの番号に直されます。場の操作の `ftype` と `ctype` は、この legacy helper では変換されません。
- `cfields`、`ftypes`、`ctypes`、`fsizes` は context の形のまま扱います。v1 の `oh3_init` の形で持っているなら、
  `oh3_init_raw()` を使ってください。

## Level 4p/4s

Level 4p/4s は、粒子を格子点ごとに並べて保つ版です。module `ohhelp4p` / `ohhelp4s` から使います。
1 つだけある既定の context（default-context state bridge）を通すので、`oh_context_handle` は受け取りません。

- `OH_LIB_LEVEL_4P` か `OH_LIB_LEVEL_4S` を定義し、C の側も同じ定義で compile します。Level 4 は粒子の座標も状態に持つので、
  Level 1〜3 向けに作った object は混ぜられません。
- adapter は初期化の前に、`ohhelp_v2` の `oh_set_particle_adapter()` で設定します。
- 重みは初期化の後に、`oh1_set_region_weights()` で設定します。前に呼ぶと止まります。
- 境界の種類は 1 から数えます。C の番号 `1`（端で終わる境界）と同じ計算をするには、`nbound = 2` として `bcond` に `2` を渡します。
- `oh4p_transbound()` / `oh4s_transbound()` の戻り値は Level 1〜3 と同じ 3 つです。次の呼び出しには、前の戻り値を渡します。

SoA で使う手順は [SoA の頁](soa-particles.md#level-4p--4s) にあります。引数の意味は v1 の説明書
（[`../../v1/`](../../v1/)）と同じです。
