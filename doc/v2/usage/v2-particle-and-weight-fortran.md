# 粒子の形と重み（Fortran）

C mirror: [v2-particle-and-weight.md](v2-particle-and-weight.md)

粒子の型を OhHelp に伝える **particle adapter** と、領域ごとの**重み**の使い方です。
項目ごとに別の配列を持つなら、adapter の代わりに [SoA](soa-particles.md) を使います。

## particle adapter

OhHelp は粒子の配列を、一定の間隔で並んだ byte の列として扱います。型の名前や項目は決まっていません。
どこに何があるかは adapter で伝えます。

![粒子の構造体と adapter の設定。region と species の位置、stride を伝える](../figures/particle-adapter.svg)

図は C の例です。Fortran では、`bind(C)` を付けた型の位置を `oh_particle_field_offset()` で求めます。

```fortran
use iso_c_binding
use ohhelp_v2

type, bind(C) :: my_particle
  real(c_double) :: x, y, z, vx, vy, vz
  integer(c_int) :: region, species
end type
type(my_particle), target :: sample
type(oh_particle_adapter_handle) :: adapter

call oh_particle_adapter_create_byte(adapter, c_sizeof(sample), ierr)
call oh_particle_adapter_use_integer_fields(adapter, &
  oh_particle_field_offset(c_loc(sample), c_loc(sample%region)), &
  c_sizeof(sample%region), &
  oh_particle_field_offset(c_loc(sample), c_loc(sample%species)), &
  c_sizeof(sample%species))
call oh_context_set_particle_adapter(ctx, adapter)
call oh_particle_adapter_destroy(adapter)
```

`oh_context_set_particle_adapter()` と、既定の context に使う `oh_set_particle_adapter()` は、MPI の型も含めて
adapter の写しを取ります。使い回さないなら、設定した後すぐに adapter を消せます。

| 項目 | 約束 |
| --- | --- |
| `region` | 行き先の領域の番号。0 以上 `N` 未満。数えずに負の値にした粒子は、次の transbound で消える |
| `species` | 1 から数える。0 から数えているなら `oh_particle_adapter_set_species_base(adapter, 0_c_int)` を呼ぶ |
| 整数の幅 | `c_sizeof` で渡す。`c_int` でも `c_long_long` でもよい |

species が 1 種類で、型に `species` が無いときは、`oh_particle_adapter_use_single_species_integer_region()` を使います。

### 座標で行き先を決める（Level 3）

ふつうは、行き先を自分で `region` に書きます。座標の位置を伝えると、OhHelp が転送のときに、座標から行き先を求めます。
[足した粒子](pic-lifecycle-fortran.md#粒子を足す)も同じです。`nphgram` は、どちらの場合もアプリケーションが数えます。

| 手続き | すること |
| --- | --- |
| `oh_particle_adapter_use_level3_subdomain_position_fields()` | 行き先を `region` ではなく座標で決める |
| `oh_particle_adapter_use_level3_position_fields()` | 行き先の決め方が未設定のときだけ、座標で決める。`oh_particle_adapter_use_integer_fields()` を先に呼んでいれば、`region` のまま |
| `oh_particle_adapter_use_position_fields()` | 座標の位置を記録するだけで、行き先の決め方は変えない |

行き先を `region` ではなく座標で決める adapter では、`region` を負にしても粒子は消えません。
手元の粒子を消すときは、数えないことに加えて、座標を計算領域の外の値にします。

```fortran
particles(i)%x = -1.0e30_c_double
particles(i)%y = -1.0e30_c_double
particles(i)%z = -1.0e30_c_double
```

足した粒子は `oh_context_remove_injected_particle()` だけで消えます。v2.7.1 までは、この後に写しの座標も外へ出してください。
そのままだと、分担を組み直す step でその粒子が残り、代わりに別の粒子が失われることがあります。

座標は、計算領域全体の中の位置です。単位は格子の幅で、ほかの単位を使うなら [格子の幅](level3-geometry.md#座標の単位) を設定します。

`oh_particle_adapter_use_level3_neighbor_position_fields()` は、隣への行き先を求める callback を登録します。
いまの版の transbound はこの callback を呼ばないので、転送の結果は変わりません。

### callback adapter

位置と幅で書けない形には、`bind(C)` の関数を登録します。関数の interface は `ohhelp_v2` にあります。

```fortran
call oh_particle_adapter_set_callbacks(adapter, c_funloc(get_region), &
    c_funloc(set_region), c_funloc(get_species), c_funloc(map_neighbor), &
    c_funloc(map_subdomain))
```

`get_species` が 1 から数えた番号を返すなら、`oh_particle_adapter_set_species_base(adapter, 1_c_int)` も呼びます。

### adapter を変えるとき

adapter は、粒子の配列を結び付ける前に設定します。後から変えるときは、`oh_context_unbind_particles()` で外し、
新しい adapter を設定してから、配列を結び付け直します。

## 結び付ける配列の持ち主

粒子の配列と、粒子の数を入れる配列には、2 つの持ち方があります。

| 指定 | 確保と解放 | 渡し方 |
| --- | --- | --- |
| `OH_PARTICLES_BORROWED` | アプリケーション | `target` を付けて確保した配列の `c_loc()` を渡す |
| `OH_PARTICLES_OWNED` | OhHelp | `c_null_ptr` を渡し、返された pointer を `c_f_pointer()` で配列にする |

どちらでも、中身は transbound が並べ替え、書き換えます。渡した配列は、結び付けを外すか context を消すまで残しておきます。

raw init（`oh2_init_raw()`、`oh3_init_raw()`）に渡す配列も同じです。確保と解放はアプリケーションが行い、
既定の context を使い終わるまで残しておきます。使い方は [raw init bridge](api-by-level-fortran.md#raw-init-bridge) にあります。

## 足した粒子の型

`oh_context_inject_particle_get()` が返すのは `type(c_ptr)` です。項目を読み書きするには、`c_f_pointer()` で型の付いた
pointer に直します。

```fortran
type(c_ptr) :: copy_ptr
type(my_particle), pointer :: copy

copy_ptr = oh_context_inject_particle_get(ctx, c_loc(new_particle))
call c_f_pointer(copy_ptr, copy)
```

行き先を変えるときに、前の数を戻さず数え直すと、二重計上になります（[粒子を足す](pic-lifecycle-fortran.md#粒子を足す)）。

## 領域の重み

既定では、粒子の数がそろうように分担します。1 粒子の計算時間が領域によって違うときは、領域ごとに重みを付けると、
「粒子数 × 重み」がそろうようになります。

![領域 2 の重みを 3 にすると、process 2 の粒子は 120 個から 60 個に減り、粒子数 × 重みが全 process で 180 にそろう](../figures/weighted-load.svg)

```fortran
real(c_double), allocatable :: weights(:)

allocate(weights(oh_context_region_count(ctx)))
weights = 1.0_c_double
weights(m+1) = 3.0_c_double        ! 領域 m
call oh_context_set_region_weights(ctx, weights)
```

- 重みは領域に付きます。手伝う process も、その領域の重みで数えます。
- `size(weights)` は領域の数と同じにします。
- 値は 0 より大きい有限の数です。単位は何でもよく、領域の間の比が分担を決めます。
- **全 process が、同じ transbound の前に、同じ値を渡します。** 違う値を渡すと、process ごとに別の分担を計算してしまいます。
- `weights` を省くと、すべて `1.0_c_double` に戻ります。
- `oh_context_configure_particles()` の後なら、いつでも変えられます。次の transbound から効きます。

重みには、領域ごとに測った 1 粒子あたりの計算時間を使います。分担の計算は
[Weighted Load Balancing](../design/load-balancing.md) にあります。

## process に固有の負荷

粒子の計算のほかに、特定の process だけが受け持つ仕事（粒子の注入、一部の process だけの出力や通信など）があるときは、
その分を負荷として渡します。OhHelp は、その process が持つ粒子を減らして、合計の負荷をそろえます。

```fortran
real(c_double), allocatable :: loads(:)

allocate(loads(nranks))
loads = 0.0_c_double
loads(1) = 0.02_c_double           ! process 0 だけが、1 step に 20 ms の仕事をする
call oh_context_set_process_loads(ctx, loads)
```

- 負荷は process に付きます。粒子がどの process へ動いても、その process に残る仕事だけを入れます。
  粒子と一緒に動く仕事は、領域の重みに入れます。
- 単位は「粒子数 × 重み」と同じです。重みが 1 粒子あたりの秒なら、負荷は 1 step あたりの秒です。
- ほかの process を待つ時間は入れません。待ち時間は、粒子を減らしても短くなりません。
- 負の値も渡せます。粒子の数と重みから見積もるより速い process を表します。
- **全 process が、同じ transbound の前に、同じ値を渡します。**
- `size(loads)` は process の数と同じにします。`loads` を省くか、すべて 0 にすると、固有の負荷は無くなります。
- 固有の負荷だけで全体の平均を超える process は、粒子をほかの process に渡しきっても、いちばん遅いまま残ります。
- process は 1 つの領域しか手伝えないので、そろいきらないことがあります。そのときも、毎 step 組み直すことはありません。
