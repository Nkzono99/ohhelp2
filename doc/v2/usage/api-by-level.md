# Level の選び方と API（C）

Fortran mirror: [api-by-level-fortran.md](api-by-level-fortran.md)

OhHelp には 4 つの Level があり、数が大きいほど多くの仕事を任せられます。

![Level ごとの受け持ち。Level 1 は分担と family の通信、Level 2 は粒子の転送、Level 3 は座標から領域を求めることと場の通信、Level 4 は格子点ごとの並べ替えまで受け持つ](../figures/levels.svg)

| 選ぶもの | 向いているプログラム |
| --- | --- |
| **Level 3** | 新しく組み込む PIC の標準。迷ったらこれ |
| Level 2 | 場の通信や、座標から領域を求める処理を既に持っている |
| Level 1 | 粒子の通信まで自分で持っていて、分担だけを決めてほしい |
| Level 4p / 4s | 粒子を格子点ごとに並べた状態に保ちたい |

Level 1〜3 は `oh_context` で使います。1 つの context（heap-owned context）は、adapter、重み、
buffer、領域の設定をそれぞれ別に持つので、1 つの program で複数の計算を動かせます。
Level 4p / 4s だけは、[別の入口](#level-4p4s)から使います。

## 共通の関数

順番と使い方は [PIC への組み込み](pic-lifecycle.md) にあります。

| 関数 | すること |
| --- | --- |
| `oh_context_create` / `oh_context_destroy` | context を作る、消す |
| `oh_context_configure_particles` | species の数と、負荷の上限（`maxfrac`） |
| `oh_context_set_region_weights_n` | [領域の重み](v2-particle-and-weight.md#領域の重み) |
| `oh_context_set_process_loads_n` | [process に固有の負荷](v2-particle-and-weight.md#process-に固有の負荷) |
| `oh_context_configure_level3` | [領域と場の設定](level3-geometry.md)。Level 1・2 でも領域の部分は要る |
| `oh_context_get_level3_geometry` | 領域の範囲と境界を受け取る |
| `oh_context_bind_region_ids` / `oh_context_get_region_ids` | `sdid` を結び付ける、写し取る |
| `oh_context_bind_particle_accounting` | `nphgram`、`totalp`、`pbase` を結び付ける |

`ohhelp_c.h` を include すると、必要な宣言がすべて入ります。必要な分だけなら `oh_context.h`、
`oh_particle_adapter.h`、`oh_particle_storage.h` を使います。

### transbound と mode

```c
mode = oh_context_transbound3(ctx, mode, 0);   /* Level 1、2 では transbound1、transbound2 */
```

引数の `mode` には前の戻り値を渡します（最初は `OH_MODE_NORMAL_PRIMARY`）。戻り値は次の 3 つです。

| 定数 | 値 | 状態 |
| --- | --- | --- |
| `OH_MODE_NORMAL_PRIMARY` | 0 | 手伝いが無い |
| `OH_MODE_NORMAL_SECONDARY` | 1 | 手伝いがあり、相手は前と同じ |
| `OH_MODE_REBALANCE_SECONDARY` | -1 | 手伝う相手を組み直した |

`OH_MODE_ANY_PRIMARY` と `OH_MODE_ANY_SECONDARY` は v1 の符号に合わせた定数で、Level 1〜3 の戻り値には出てきません。
`OH_MODE_NORM_PRI`、`OH_MODE_NORM_SEC`、`OH_MODE_REB_SEC` は短い別名です。

## Level 1

分担を決め、family の communicator を作ります。粒子はアプリケーションが送ります。

| 関数 | すること |
| --- | --- |
| `oh_context_transbound1` | 行き先ごとの数から、分担を決める |
| `oh_context_broadcast` | family の中で配る |
| `oh_context_reduce` / `oh_context_all_reduce` | family の中で合計する |

粒子の buffer は要りません。`oh_context_bind_particles()` を除いた手順で使います。`sdid` と `totalp` は更新されますが、
`pbase` は更新されません。粒子の並びはアプリケーションが決めます。

- どの process へ何個送るかの表（v1 の初期化関数が受け取る `rcounts` / `scounts`）を、context に結び付ける方法はまだありません。
  粒子の通信を持っていないなら、Level 2 を使ってください。
- 引数 `stats` は使われません。0 を渡します。

## Level 2

粒子の転送と、buffer の並べ直しが加わります。粒子の `region` に行き先を書き、数えてから呼びます。

```c
MPI_Datatype particle_type = MPI_DATATYPE_NULL;
oh_particle_adapter_make_byte_type(sizeof(struct my_particle), &particle_type);
oh_particle_adapter adapter = oh_default_particle_adapter(particle_type);
adapter.stride = sizeof(struct my_particle);
oh_particle_adapter_use_integer_fields(
    &adapter, offsetof(struct my_particle, region), sizeof(int),
    offsetof(struct my_particle, species), sizeof(int));
oh_context_set_particle_adapter(ctx, &adapter);

/* 場は任せないので、領域の設定だけを渡す */
oh_context_configure_level3(ctx, pcoord, NULL, &scoord[0][0], nbound,
                            &bcond[0][0], NULL, NULL, NULL, NULL, NULL);

int *nphgram_slot = nphgram, *totalp_slot = totalp, *pbase_slot = pbase;
oh_context_bind_region_ids(ctx, sdid, OH_PARTICLES_BORROWED);
oh_context_bind_particles(ctx, particles, maxlocalp, OH_PARTICLES_BORROWED);
oh_context_bind_particle_accounting(ctx, &nphgram_slot, &totalp_slot,
                                    &pbase_slot, OH_PARTICLES_BORROWED);
mode = oh_context_transbound2(ctx, mode, 0);
```

| 関数 | すること |
| --- | --- |
| `oh_context_transbound2` | 分担を決め、粒子を送り、primary と secondary、species ごとに並べる |
| `oh_context_bind_particles` | 粒子の buffer を結び付ける |
| `oh_context_max_local_particles_for_capacity` | buffer の大きさを見積もる |
| `oh_context_inject_particle_get` | [粒子を足す](pic-lifecycle.md#粒子を足す) |
| `oh_context_remove_injected_particle` / `oh_context_remap_injected_particle` | 足した粒子の数を戻す、数え直す |

動く最小の例が [`sample/v2_context_level2_custom_particle.c`](../../../sample/v2_context_level2_custom_particle.c) にあります。

## Level 3

座標から行き先を求める関数と、場の通信が加わります。

| 関数 | すること |
| --- | --- |
| `oh_context_transbound3` | Level 2 と同じ |
| `oh_context_map_particle_to_neighbor` | 座標から行き先を求める。隣まで。周期境界の座標も直す |
| `oh_context_map_particle_to_subdomain` | 座標から行き先を求める。全領域から探す |
| `oh_context_bcast_field` | 場を family に配る |
| `oh_context_reduce_field` / `oh_context_allreduce_field` | 電流・電荷を family の中で合計する |
| `oh_context_exchange_borders` | 隣の領域と境界の面を交換する |

場の番号と境界の交換の指定は [領域と場の設定](level3-geometry.md) にあります。

## Level 4p/4s

Level 4p/4s は、粒子を格子点ごとに並べて保つ版です。supported v2 API ですが、`oh_context_transbound4*` という関数は
ありません。1 つだけある既定の context（default-context state bridge）を通して、`oh4p_*` / `oh4s_*` を使います。

- build のときに `OH_LIB_LEVEL_4P` か `OH_LIB_LEVEL_4S` を定義して、どちらかを選びます。
- adapter は `oh4p_init()` / `oh4s_init()` の前に、`oh_set_particle_adapter()` で設定します。
- 重みは初期化の後に、`oh_set_region_weights()` で設定します。前に呼ぶと止まります。
- 自分で決めた粒子の形、粒子の注入、重み付きの分担が使えます。
- `oh4p_transbound()` / `oh4s_transbound()` の戻り値は Level 1〜3 と同じ 3 つです。次の呼び出しには、前の戻り値を渡します。

呼び出しの例は、test の [`test_oh4p_runtime_smoke.c`](../../../tests/test_oh4p_runtime_smoke.c) と
[`test_oh4s_runtime_smoke.c`](../../../tests/test_oh4s_runtime_smoke.c) にあります。
SoA で使う手順は [SoA の頁](soa-particles.md#level-4p--4s) にあります。引数の意味は v1 の説明書
（[`../../v1/`](../../v1/)）と同じです。
