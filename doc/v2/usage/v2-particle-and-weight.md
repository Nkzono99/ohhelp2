# 粒子の形と重み（C）

Fortran mirror: [v2-particle-and-weight-fortran.md](v2-particle-and-weight-fortran.md)

粒子の構造体を OhHelp に伝える **particle adapter** と、領域ごとの**重み**の使い方です。
項目ごとに別の配列を持つなら、adapter の代わりに [SoA](soa-particles.md) を使います。

## particle adapter

OhHelp は粒子の配列を、一定の間隔で並んだ byte の列として扱います。構造体の名前や項目は決まっていません。
粒子ポインタを `void *` として結び付け、どこに何があるかは adapter で伝えます。

![粒子の構造体と adapter の設定。region と species の位置、stride を伝える](../figures/particle-adapter.svg)

```c
struct my_particle {
  double x, y, z, vx, vy, vz;
  int region, species;
};

MPI_Datatype particle_type = MPI_DATATYPE_NULL;
oh_particle_adapter_make_byte_type(sizeof(struct my_particle), &particle_type);

oh_particle_adapter adapter = oh_default_particle_adapter(particle_type);
adapter.stride = sizeof(struct my_particle);
oh_particle_adapter_use_integer_fields(
    &adapter, offsetof(struct my_particle, region), sizeof(int),
    offsetof(struct my_particle, species), sizeof(int));
oh_context_set_particle_adapter(ctx, &adapter);
MPI_Type_free(&particle_type);   /* context が写しを持つ */
```

| 項目 | 約束 |
| --- | --- |
| `region` | 行き先の領域の番号。0 以上 `N` 未満。数えずに負の値にした粒子は、次の transbound で消える |
| `species` | 0 から数える。1 から数えているなら `oh_particle_adapter_set_species_base(&adapter, 1)` を呼ぶ |
| 整数の幅 | `sizeof` で渡す。`int` でも `long long` でもよい |

`region` に使う値のうち `-2` は、library の中で別の意味に使うので避けます。
Level 4 を大きな格子で使う build（`OH_BIG_SPACE`）では、`region` に `int` を超える値が入るので、`long long` にします。

species が 1 種類で、構造体に `species` が無いときは、`oh_particle_adapter_use_single_species_integer_region()` を使います。
offset で書けない形には、callback を登録できます（[設計の頁](../design/particle-adapter.md)）。

### 座標で行き先を決める（Level 3）

ふつうは、行き先を自分で `region` に書きます。座標の位置を伝えると、OhHelp が転送のときに、座標から行き先を求めます。
[足した粒子](pic-lifecycle.md#粒子を足す)も同じです。`nphgram` は、どちらの場合もアプリケーションが数えます。

| 関数 | すること |
| --- | --- |
| `oh3_particle_adapter_use_subdomain_position_fields()` | 行き先を `region` ではなく座標で決める |
| `oh3_particle_adapter_use_position_fields()` | 行き先の決め方が未設定のときだけ、座標で決める。`oh_particle_adapter_use_integer_fields()` を先に呼んでいれば、`region` のまま |
| `oh_particle_adapter_use_position_fields()` | 座標の位置を記録するだけで、行き先の決め方は変えない |

行き先を `region` ではなく座標で決める adapter では、`region` を負にしても粒子は消えません。
手元の粒子を消すときは、数えないことに加えて、座標を計算領域の外の値にします。

```c
particles[i].x = particles[i].y = particles[i].z = -1e30;
```

足した粒子は `oh_context_remove_injected_particle()` だけで消えます。v2.7.1 までは、この後に写しの座標も外へ出してください。
そのままだと、分担を組み直す step でその粒子が残り、代わりに別の粒子が失われることがあります。

座標は、計算領域全体の中の位置です。単位は格子の幅で、ほかの単位を使うなら [格子の幅](level3-geometry.md#座標の単位) を設定します。

`oh3_particle_adapter_use_neighbor_position_fields()` は、隣への行き先を求める callback（`map_to_neighbor`）を登録します。
いまの版の transbound はこの callback を呼ばないので、転送の結果は変わりません。

### adapter を変えるとき

adapter は、粒子の buffer を結び付ける前に設定します。後から変えるときは、`oh_context_unbind_particles()` で外し、
新しい adapter を設定してから、buffer を結び付け直します。

## 結び付ける配列の持ち主

粒子の buffer と、粒子の数を入れる配列には、2 つの持ち方があります。

| 指定 | 確保と解放 | 渡し方 |
| --- | --- | --- |
| `OH_PARTICLES_BORROWED`（borrowed buffer） | アプリケーション | 確保した配列を渡す |
| `OH_PARTICLES_OWNED` | OhHelp | `NULL` を渡し、返された配列を使う |

どちらでも、中身は transbound が並べ替え、書き換えます。

粒子の数を入れる配列（accounting arrays）は、pointer の番地を渡します。

```c
int *nphgram_slot = nphgram, *totalp_slot = totalp, *pbase_slot = pbase;
oh_context_bind_particle_accounting(ctx, &nphgram_slot, &totalp_slot,
                                    &pbase_slot, OH_PARTICLES_BORROWED);
```

species と領域の数え方は adapter とそろえます。足した粒子の行き先を変えるときに、前の数を戻さず数え直すと、
二重計上になります（[粒子を足す](pic-lifecycle.md#粒子を足す)）。

## 領域の重み

既定では、粒子の数がそろうように分担します。1 粒子の計算時間が領域によって違うときは、領域ごとに重みを付けると、
「粒子数 × 重み」がそろうようになります。

![領域 2 の重みを 3 にすると、process 2 の粒子は 120 個から 60 個に減り、粒子数 × 重みが全 process で 180 にそろう](../figures/weighted-load.svg)

```c
double *weights = malloc(sizeof(double) * nranks);
for (int m = 0; m < nranks; m++) weights[m] = has_object(m) ? 3.0 : 1.0;
oh_context_set_region_weights_n(ctx, weights, nranks);
```

- 重みは領域に付きます。手伝う process も、その領域の重みで数えます。
- 値は 0 より大きい有限の数です。単位は何でもよく、領域の間の比が分担を決めます。
- **全 process が、同じ transbound の前に、同じ値を渡します。** 違う値を渡すと、process ごとに別の分担を計算してしまいます。
- 最後の引数は配列の長さで、領域の数と違えば止まります。長さを渡さない `oh_context_set_region_weights()` もあります。
- 配列の代わりに `NULL` を渡すと、すべて `1.0` に戻ります。
- `oh_context_configure_particles()` の後なら、いつでも変えられます。次の transbound から効きます。

重みには、領域ごとに測った 1 粒子あたりの計算時間を使います。分担の計算は
[Weighted Load Balancing](../design/load-balancing.md) にあります。

## process に固有の負荷

粒子の計算のほかに、特定の process だけが受け持つ仕事（粒子の注入、一部の process だけの出力や通信など）があるときは、
その分を負荷として渡します。OhHelp は、その process が持つ粒子を減らして、合計の負荷をそろえます。

```c
double *loads = calloc(nranks, sizeof(double));
loads[0] = 0.02;                          /* process 0 だけが、1 step に 20 ms の仕事をする */
oh_context_set_process_loads_n(ctx, loads, nranks);
```

- 負荷は process に付きます。粒子がどの process へ動いても、その process に残る仕事だけを入れます。
  粒子と一緒に動く仕事は、領域の重みに入れます。
- 単位は「粒子数 × 重み」と同じです。重みが 1 粒子あたりの秒なら、負荷は 1 step あたりの秒です。
- ほかの process を待つ時間は入れません。待ち時間は、粒子を減らしても短くなりません。
- 負の値も渡せます。粒子の数と重みから見積もるより速い process を表します。
- **全 process が、同じ transbound の前に、同じ値を渡します。**
- 最後の引数は配列の長さで、process の数と違えば止まります。配列の代わりに `NULL` を渡すか、すべて 0 にすると、固有の負荷は無くなります。
- 固有の負荷だけで全体の平均を超える process は、粒子をほかの process に渡しきっても、いちばん遅いまま残ります。
- process は 1 つの領域しか手伝えないので、そろいきらないことがあります。そのときも、毎 step 組み直すことはありません。
