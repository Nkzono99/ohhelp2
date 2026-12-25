# SoA で粒子を持つ（C / Fortran）

粒子を項目ごとの配列（SoA、structure of arrays）で持つプログラムの使い方です。Level 2・3 の context と、
Level 4p / 4s の既定の context で使えます。既定は、粒子ごとに 1 つの record を並べる AoS です。

![AoS は粒子ごとに 1 つの record、SoA は項目ごとに 1 本の配列。同じ番号の要素が 1 つの粒子](../figures/aos-soa.svg)

transbound が動かすのは、**登録した列だけ**です。速度、電荷、粒子の番号など、粒子と一緒に動くものはすべて登録します。

## 1. 列を登録する

列ごとに、番号（key）、型、役割、1 要素の大きさを書きます。

```c
#include "ohhelp_c.h"
#include "oh_particle_ownership.h"

enum { KEY_REGION, KEY_X, KEY_Y, KEY_Z, KEY_VX, NCOLUMNS };
oh_particle_field schema[NCOLUMNS] = {
  {KEY_REGION, OH_PARTICLE_FIELD_LONG_LONG, OH_PARTICLE_ROLE_REGION, sizeof(long long)},
  {KEY_X, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_X, sizeof(double)},
  {KEY_Y, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Y, sizeof(double)},
  {KEY_Z, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Z, sizeof(double)},
  {KEY_VX, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_PAYLOAD, sizeof(double)}
};

oh_context_create(MPI_COMM_WORLD, &ctx);
oh_context_configure_particles(ctx, nspec, maxfrac);
oh_context_set_particle_storage(ctx, OH_PARTICLE_STORAGE_SOA);
oh_context_configure_soa(ctx, schema, NCOLUMNS, 0);   /* 最後は species の始まりの番号 */
```

| 役割 | 型 | 要るとき |
| --- | --- | --- |
| `OH_PARTICLE_ROLE_REGION` | 整数 | 必ず 1 列。領域の番号（0 から）。負の値の粒子は消える |
| `OH_PARTICLE_ROLE_SPECIES` | 整数 | species が 2 つ以上のとき。1 つなら書かない |
| `OH_PARTICLE_ROLE_X` / `_Y` / `_Z` | `double` | Level 3・4 では、計算の軸の数だけ必ず。Level 2 でも、[粒子を足す](#4-粒子を足す)なら要る |
| `OH_PARTICLE_ROLE_PAYLOAD` | どれでも | 速度など、ほかのすべて |

| 型 | 1 要素の大きさ |
| --- | --- |
| `OH_PARTICLE_FIELD_INT` | `sizeof(int)` |
| `OH_PARTICLE_FIELD_LONG_LONG` | `sizeof(long long)` |
| `OH_PARTICLE_FIELD_DOUBLE` | `sizeof(double)` |
| `OH_PARTICLE_FIELD_BYTES` | 0 より大きい固定の大きさ |

- key は 0 以上の番号で、重ならなければ自由に付けられます。
- 別の process で意味を持たない pointer や、長さが変わるデータは列にできません。
- **全 process で同じ登録にします**（順番、key、型、役割、大きさ、species の始まりの番号）。`capacity` は違っていても構いません。

SoA の関数は MPI の error code を返します。例では省いていますが、`MPI_SUCCESS` かどうかを毎回確かめてください。

## 2. 列を結び付ける

登録した順に、配列の pointer を並べます。

```c
void *columns[NCOLUMNS] = {region, x, y, z, vx};   /* それぞれ capacity 要素の配列 */
oh_context_bind_soa_particles(ctx, columns, NCOLUMNS, capacity,
                              OH_PARTICLES_BORROWED);

int *hist = NULL, *total = NULL, *pbase = NULL;
oh_context_bind_particle_accounting(ctx, &hist, &total, &pbase,
                                    OH_PARTICLES_OWNED);
```

- 配列はそれぞれ `capacity` 要素以上の連続した領域で、互いに重ならないようにします。外すまで、番地も変えません。
- `capacity` には、足した粒子の分も含めます。結び付けている間は増やせません。
- 列を OhHelp に確保させるときは `oh_context_bind_soa_particles(ctx, NULL, 0, capacity, OH_PARTICLES_OWNED)` と書き、
  `oh_context_soa_field(ctx, key)` で配列を受け取ります。この配列は、`oh_context_unbind_particles()` か context を消すまで使えます。
- 結び付けを外しても登録は残ります。粒子の値と数は残りません。登録や AoS / SoA を変えるのは、外している間だけできます。

## 3. 毎 step の処理

流れは [AoS と同じ](pic-lifecycle.md#6-毎-step-の処理) です。粒子は pointer ではなく、列の番号 `i` で指します。

```c
/* 座標を動かした後。領域は oh_context_configure_level3() で設定しておく */
int dst = oh_context_map_soa_particle_to_neighbor(ctx, i, side);
if (dst >= 0) hist[dst + nranks * (species + nspec * side)]++;

mode = oh_context_transbound3(ctx, mode, 0);
/* region[0 .. pbase[2]-1]、x[0 .. pbase[2]-1] が手元の粒子 */
```

- `oh_context_map_soa_particle_to_neighbor()` は、周期境界の座標を直し、行き先を `region` の列に書きます。数えるのは
  アプリケーションです。
- `oh_context_map_soa_particle_to_subdomain(ctx, i)` は全領域から探します。計算領域の外なら `-1` です。周期境界は直しません。
- 最初の transbound の前に、`region` と `hist` を書き、`oh_context_set_total_particles()` を呼びます。
- 粒子の転送は `region` の列を見ます。座標を変えたら、必ず行き先を求め直します。

Level 2 では、`region` を自分で書きます。

## 4. 粒子を足す

列ごとに 1 要素の値を、登録した順に渡します。足した粒子は、pointer の代わりに `oh_particle_ref` で指します。

```c
long long destination = rank;
double position[3] = {0.5, 0.5, 0.5}, velocity = 0.0;
const void *values[NCOLUMNS] = {&destination, &position[0], &position[1],
                                &position[2], &velocity};
oh_particle_ref ref;
oh_context_inject_soa_particle(ctx, values, NCOLUMNS, &ref);
/* 写しは、どの列でも ref.index 番目 */

oh_context_remove_injected_particle_ref(ctx, ref);    /* 数を戻す */
x[ref.index] = new_x;
oh_context_remap_injected_particle_ref(ctx, ref);     /* 行き先を求め直して数える */
```

- 最初に足す前に、`oh_context_set_total_particles()` を呼びます。
- 数え直しは加算だけをします。先に数を戻さないと[二重に数えます](pic-lifecycle.md#粒子を足す)。`region` を負にするだけでは、数は戻りません。
- **領域の設定をした context では、行き先は座標から決まります。** 足すときも数え直すときも、OhHelp が座標から領域を求めて
  `region` の列に書きます。渡した `region` の値は使われません。計算領域の外の座標なら `-1` になり、数えられません。
- `ref` は、次の transbound、`oh_context_set_total_particles()`、結び付けの変更で無効になります。古い `ref` や、別の context の
  `ref` を渡すと拒まれます。粒子をずっと追うなら、番号の列を登録してください。

AoS 用の pointer を渡す関数（`oh_context_bind_particles()`、`oh_context_inject_particle_get()` など）は、SoA の context では使えません。

## 届いた粒子の範囲と、詰め方

transbound の後、届いた粒子（ほかの process から来た粒子と、足した粒子）は、領域と species ごとの並びの後ろに
まとまっています。

![1 つの領域と species の並び。粒子 B が出て X と Y が届くとき、並びを保つ詰め方では 6 個、保たない詰め方では 1 個を写す](../figures/compaction.svg)

```c
int start, count;
oh_context_get_fresh_particle_range(ctx, side, species, &start, &count);
/* [start, start + count) が届いた粒子。その前は、もとからいた粒子 */
```

範囲が分からないときは `MPI_ERR_OTHER` を返します。最初の transbound の前、`oh_context_set_total_particles()` や結び付けを外した後、
Level 4 の transbound の後がそうです。

既定では、残った粒子の並び順を保ちます。前の方の粒子が 1 つ出ると、後ろの粒子を 1 つずつずらすので、その species の
ほとんどを写します。並び順が要らないなら、次の設定で、空いた所を末尾の粒子で埋めます。

```c
oh_context_set_stable_compaction(ctx, 0);
```

写す数が、空いた所の数だけになります。粒子の中身、species ごとの数、届いた粒子の範囲は変わりません。設定は process ごとで、
transbound の間にいつでも変えられます。効くのは、`region` の列が `int` の Level 2・3 の SoA だけです。

## 登録の一致の検査

transbound は粒子を送る前に、全 process の登録が一致しているかを通信で調べます。

```c
oh_context_set_preflight_verify(ctx, 0);
```

全 process でこう呼ぶと、1 度確かめた後の検査を省けます。省いている間に登録、AoS / SoA、species の数を変えるなら、
次の transbound の前に、全 process で 1 に戻します。一部の process だけで列を結び付け直す（`capacity` を増やすなど）のは、
省いたままでも構いません。

## Fortran での書き方

`ohhelp_v2` に同じ定数と、`type(oh_particle_field)`、`type(oh_particle_ref)` があります。

```fortran
use iso_c_binding
use ohhelp_v2

integer(c_long_long), target :: region(32)
real(c_double), target :: position(32, 3)
integer(c_long_long), pointer :: region_view(:)
real(c_double), pointer :: x(:), y(:), z(:)
type(c_ptr) :: columns(4)
type(oh_particle_field) :: schema(4)

schema(1) = oh_particle_field(0, OH_PARTICLE_FIELD_LONG_LONG, &
                              OH_PARTICLE_ROLE_REGION, c_sizeof(region(1)))
schema(2) = oh_particle_field(1, OH_PARTICLE_FIELD_DOUBLE, &
                              OH_PARTICLE_ROLE_X, c_sizeof(position(1,1)))
schema(3) = oh_particle_field(2, OH_PARTICLE_FIELD_DOUBLE, &
                              OH_PARTICLE_ROLE_Y, c_sizeof(position(1,1)))
schema(4) = oh_particle_field(3, OH_PARTICLE_FIELD_DOUBLE, &
                              OH_PARTICLE_ROLE_Z, c_sizeof(position(1,1)))
call oh_context_set_particle_storage(ctx, OH_PARTICLE_STORAGE_SOA, ierr)
call oh_context_configure_soa(ctx, schema, ierr)

region_view => region
x => position(:, 1)
y => position(:, 2)
z => position(:, 3)
columns = [oh_soa_column(region_view), oh_soa_column(x), oh_soa_column(y), &
           oh_soa_column(z)]
call oh_context_bind_soa_particles(ctx, 32_c_int, OH_PARTICLES_BORROWED, &
                                   ierr, columns)
```

- species は 1 から数えます。変えるときは `oh_context_configure_soa` に `species_base` を渡します。
- 粒子の番号は Fortran でも 0 からです。`ref%index` や `start` が `i` なら、配列の要素は `x(i+1)` です。
- `oh_soa_column()` は、連続した配列を指す pointer（`c_int`、`c_long_long`、`real(c_double)`）を受け取ります。
  飛び飛びの配列には `c_null_ptr` を返し、結び付けで拒まれます。`position(capacity, 3)` の各列は使えますが、
  `position(3, capacity)` の各座標は使えません。
- 渡すのは `target` を付けた実際の配列です。式や一時的な写しは渡せません。
- 列を OhHelp に確保させるときは `columns` を省き、`c_f_pointer(oh_context_soa_field(ctx, key), a, [capacity])` で
  受け取ります。この配列は `deallocate` しません。
- `oh_context_particle_ref_valid()` は `logical` を返します。

## Level 4p / 4s

Level 4 は既定の context で動くので、SoA の設定も `oh_default_context()` に対して行います。

1. `oh4p_init()` / `oh4s_init()` の**前**に、SoA を選び、列を登録します。使う軸の座標がすべて要ります。
2. 初期化して、列を結び付けます。
   - **4p**: `oh4p_max_local_particles()` で大きさを求め、粒子の pointer を `NULL` にして `oh4p_init()` を呼びます。列は
     library が確保します。自分の列を使うなら、先に同じ `capacity` で `oh_context_bind_soa_particles()` を呼びます。
   - **4s**: `oh4s_init()` が大きさを返します。自分の列を使うならここで結び付け、
     `buffer = NULL` として `oh4s_particle_buffer(capacity, &buffer)` を呼びます。
3. 列を `oh_context_soa_field()` で受け取り、格子点ごとの粒子数の配列は、これまでの Level 4 の関数で用意します。
4. 粒子ごとに行き先を求め、`oh4p_transbound()` / `oh4s_transbound()` を呼びます。並べ替えても、列の番地は変わりません。

行き先を求める関数は、`(index, ps, species)` を受け取ります。どれも 0 から数え、species は登録した始まりの番号によらず 0 からです。

| 関数（4s では `oh4s_…`） | すること |
| --- | --- |
| `oh4p_map_soa_particle_to_neighbor` / `…_to_subdomain` | 行き先を求め、**数える** |
| `oh4p_remap_soa_particle_to_neighbor` / `…_to_subdomain` | **前の数を戻してから**、求め直して数える |
| `oh4p_remove_mapped_soa_particle` | 数を戻す |
| `oh4p_inject_soa_particle(values, nfields, ps, &ref, &destination)` | 粒子を足し、行き先を求める |

- Level 2・3 と違い、Level 4 の関数は自分で数えます。数えた粒子をもう一度 `map` しないでください。
- 足した粒子が吸収する境界から出ると、`destination` は `-1` になり、`ref` は使えません。
- `ref` を後で使うときは、`oh_context_particle_ref_valid(ctx, ref)` で有効か確かめます。
- 4s で `region` が `-2` の粒子は、境界の写しです。粒子の loop では飛ばします。
- 大きな格子（`OH_BIG_SPACE`）では、`region` の列を `long long` にします。library 全体を、Level 4 の種類と
  この定義をそろえて compile します。

Fortran では、`oh4p_init_raw`、`oh4s_init_raw`、`oh4p_transbound_raw` など、名前が `_raw` で終わる手続きを使います。
引数は C と同じ形、同じ番号で、v1 の 1 から数える番号への変換は行いません。

## 通信とメモリ

- Level 2・3 では、1 粒子の全列を隙間なくつないだ byte の列として送ります。process の間で、数値の表し方と byte の順が
  同じである必要があります。
- Level 2・3 は、`capacity` と同じ大きさの送信用と受信用の作業領域を持ちます。
- Level 4 は、列ごとに並べ替えと送信の作業領域を持ち、並べ替えの結果を元の列に書き戻します。
- 登録の不一致や、粒子が `capacity` を超えたときは、表示を出して全体が止まります。

内部の作りは [設計の頁](../design/particle-storage-backends.md) にあります。

## 動く例

| 言語 | Level 2・3 | Level 4 |
| --- | --- | --- |
| C | [`test_oh_soa_runtime.c`](../../../tests/test_oh_soa_runtime.c) | [`test_oh_soa_level4.c`](../../../tests/test_oh_soa_level4.c) |
| Fortran | [`test_oh_soa_fortran.F90`](../../../tests/test_oh_soa_fortran.F90) | [`test_oh_soa_level34_fortran.F90`](../../../tests/test_oh_soa_level34_fortran.F90) |

`backend/species mismatch or unsupported SoA level/binding` と表示して止まるときは、process ごとの AoS / SoA や species の数の
違い、足りない座標の列、列や粒子の数の結び付け忘れを確かめます。Level 3 では、領域の設定の忘れでも同じ表示になります。
