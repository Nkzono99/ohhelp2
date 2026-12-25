# PIC への組み込み（Fortran）

C mirror: [pic-lifecycle.md](pic-lifecycle.md)

PIC のプログラムに OhHelp を入れる手順を、Level 3 の例で順に示します。
primary、secondary、family という言葉は [OhHelp の仕組み](concepts.md) で説明しています。

![context を使う順番。作る、設定する、結び付ける、毎 step transbound を呼ぶ、外して消す](../figures/context-lifecycle.svg)

## 番号の数え方

Fortran から使うときも、OhHelp に渡す番号は C と同じく 0 から数えます。1 から数えるのは、配列の添字と species です。

| 値 | 数え方 | 例 |
| --- | --- | --- |
| 領域の番号、rank | 0 から | `sdid(1) = rank` |
| 場と交換の番号（`ftype`、`ctype`） | 0 から | `oh_context_bcast_field(…, 0_c_int)` |
| primary / secondary の指定（`ps`） | 0 が primary、1 が secondary | `oh_context_map_particle_to_neighbor(…, ps)` |
| 粒子の species | 1 から | `p(i)%species = 1` |
| `nphgram` の添字 | 1 から | 領域 `m` は `nphgram(m+1, s, side)` |
| `pbase` の中身 | 粒子の数で表した位置 | primary は `p(pbase(1)+1 : pbase(2))` |

詳しくは [添字の約束](../design/index-conventions.md) にあります。

## 1. context を作る

```fortran
use iso_c_binding
use mpi
use ohhelp_v2

type(oh_context_handle) :: ctx
integer(c_int) :: ierr

call oh_context_create(ctx, int(MPI_COMM_WORLD, c_int), ierr)
if (ierr /= 0_c_int) error stop "oh_context_create failed"
call oh_context_configure_particles(ctx, nspec, maxfrac)
```

`nspec` は species の数、`maxfrac` は平均より何 % 多い負荷まで許すかです（20 なら平均の 1.2 倍まで）。
この後の例に出る `pcoord`、`ftypes`、`ctypes` などの設定と、場と交換の番号は、[領域と場の設定](level3-geometry.md#fortran-での指定) で決めます。
領域ごとに 1 粒子の計算時間が違うときは、ここで[重み](v2-particle-and-weight-fortran.md#領域の重み)を付けます。

## 2. 粒子の形を伝える

粒子の型は自由に決められます。どこに行き先の領域と species があるかを、**particle adapter** で伝えます。

```fortran
type, bind(C) :: my_particle
  real(c_double) :: x, y, z, vx, vy, vz
  integer(c_int) :: region, species        ! species は 1 から
end type

type(oh_particle_adapter_handle) :: adapter
type(my_particle), target :: sample

call oh_particle_adapter_create_byte(adapter, c_sizeof(sample), ierr)
call oh_particle_adapter_use_integer_fields(adapter, &
  oh_particle_field_offset(c_loc(sample), c_loc(sample%region)), &
  c_sizeof(sample%region), &
  oh_particle_field_offset(c_loc(sample), c_loc(sample%species)), &
  c_sizeof(sample%species))
call oh_context_set_particle_adapter(ctx, adapter)
call oh_particle_adapter_destroy(adapter)   ! context が写しを持つ
```

![粒子の構造体と adapter の設定。region と species の位置、stride を伝える](../figures/particle-adapter.svg)

図は C の例です。Fortran では、位置を `oh_particle_field_offset()` で求めます。
項目ごとに別の配列を持つプログラムでは、代わりに [SoA](soa-particles.md) を使います。

## 3. 領域と場を設定する

```fortran
call oh_context_configure_level3(ctx, c_loc(pcoord(1)), c_null_ptr, &
  c_loc(scoord(1,1)), nbound, c_loc(bcond(1,1)), c_null_ptr, &
  c_loc(ftypes(1,1)), c_loc(cfields(1)), c_loc(ctypes(1,1,1,1)), &
  c_loc(fsizes(1,1,1)))
```

引数の書き方は [領域と場の設定](level3-geometry.md) にあります。Fortran の宣言と値の例も載せています。

領域の範囲は `sdoms(1,d,m)` 以上 `sdoms(2,d,m)` 未満です。library が決めた値は次で受け取ります。

```fortran
integer(c_int), allocatable, target :: sdoms(:,:,:)

allocate(sdoms(2, 3, 0:nranks-1))     ! 領域の番号をそのまま使う
call oh_context_get_level3_geometry(ctx, c_loc(sdoms(1,1,0)), c_null_ptr, &
                                    0_c_int, c_null_ptr, ierr)
```

> **Level 1・2 でも、領域の隣接関係は要ります。** この設定を省くと、粒子を分担する段で
> `PARTICLE TRANSFER SCHEDULING ERROR` で止まります。場を任せないときは、`ftypes` から後ろに
> `c_null_ptr` を渡します。

## 4. 粒子と、数を入れる配列を結び付ける

```fortran
type(my_particle), allocatable, target :: particles(:)
integer(c_int), allocatable, target :: nphgram(:,:,:), totalp(:,:)
integer(c_int), target :: sdid(2), pbase(3)
type(c_ptr) :: particles_ptr, sdid_ptr, nphgram_ptr, totalp_ptr, pbase_ptr

maxlocalp = oh_context_max_local_particles_for_capacity( &
  ctx, global_particle_limit, capacity_percent, min_margin)
allocate(particles(maxlocalp), nphgram(nranks, nspec, 2), totalp(nspec, 2))
nphgram = 0
pbase = 0
sdid = [rank, -1]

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
```

`OH_PARTICLES_BORROWED` は、配列の持ち主がアプリケーションのままという意味です。OhHelp は中身を書き換えますが、
解放はしません。配列は `target` を付けて宣言し、結び付けを外すまで残しておきます。
`oh_context_bind_particle_accounting()` の 3 つの pointer は書き換えられる引数なので、`c_loc()` を直接書かず、
`type(c_ptr)` の変数で渡します。

| 配列 | 書く側 | 中身 |
| --- | --- | --- |
| `sdid(2)` | OhHelp | 受け持っている領域の番号。手伝う領域が無ければ `sdid(2)` は `-1` |
| `nphgram` | アプリケーション | 粒子の行き先ごとの数。transbound が終わると 0 に戻る |
| `totalp` | OhHelp | transbound の後の、species と primary / secondary ごとの粒子数 |
| `pbase(3)` | OhHelp | transbound の後の、primary と secondary の区切り。`pbase(1)` はアプリケーションが 0 にしておく |

`maxlocalp` は 1 process が持てる粒子の数です。`maxfrac` とは別に、粒子を一度に多く足す step の余裕も見込んで決めます。
初期配置で一部の process に偏る粒子も、この中に収めます。

> **`maxlocalp` は余裕を持たせてください。** transbound の後の粒子数が `maxlocalp` を超えても、派生型の配列（AoS）では
> 検査が無く、表示なしで配列の後ろに書き込みます。重みを付けると、軽い領域を持つ process の粒子数は平均より多くなります。

## 5. 初期配置をならす

粒子を配列の先頭から species ごとにまとめて置き、数えてから最初の transbound を呼びます。
次の例は、どの process も自分の領域の粒子だけを置いたときです。

```fortran
! particles(1:n) に、species 1, 2, … の順に粒子を置いた後
do i = 1, n
  particles(i)%region = rank
  s = particles(i)%species
  nphgram(rank+1, s, 1) = nphgram(rank+1, s, 1) + 1
end do
call oh_context_set_total_particles(ctx)
mode = oh_context_transbound3(ctx, OH_MODE_NORMAL_PRIMARY, 0_c_int)
```

粒子が自分の領域の外にもあるときは、`region` を次の値 `m` にして、`nphgram(m+1, s, 1)` で数えます。
最初の transbound が持ち主へ送ります。

```fortran
m = oh_context_map_particle_to_subdomain(ctx, particles(i)%x, &
                                         particles(i)%y, particles(i)%z)
```

`oh_context_set_total_particles()` は、最初の transbound と、最初の粒子の注入の前に呼びます。
transbound の最後の引数 `stats` には 0 を渡します。

初期の場があるときは、ここで `oh_context_bcast_field()` を呼び、手伝う process に配ります。

## 6. 毎 step の処理

transbound が終わると、粒子は primary、secondary の順に、species ごとに並んでいます。

![transbound の後の粒子の buffer。primary が pbase[0] から pbase[1]、secondary が pbase[1] から pbase[2]](../figures/buffer-layout.svg)

Fortran では、primary が `particles(pbase(1)+1 : pbase(2))`、secondary が `particles(pbase(2)+1 : pbase(3))` です。

```fortran
do step = 1, nsteps
  ! (1) 粒子を動かし、(2) 行き先を書いて数える
  do side = 1, 2
    if (sdid(side) < 0) cycle
    do i = pbase(side) + 1, pbase(side+1)
      call push(particles(i), side)
      dst = oh_context_map_particle_to_neighbor(ctx, particles(i)%x, &
              particles(i)%y, particles(i)%z, int(side-1, c_int))
      particles(i)%region = dst
      if (dst >= 0) then
        s = particles(i)%species
        nphgram(dst+1, s, side) = nphgram(dst+1, s, side) + 1
      end if
    end do
  end do

  ! (3) 粒子を送る。前の戻り値を渡す
  mode = oh_context_transbound3(ctx, mode, 0_c_int)

  ! (4) 電荷を足す。0 で始め、primary と secondary を別々の配列に
  rho = 0
  do side = 1, 2
    if (sdid(side) < 0) cycle
    do i = pbase(side) + 1, pbase(side+1)
      call deposit(particles(i), side)
    end do
  end do

  ! (5) family の中で合計し、(6) 隣の領域と境界の面を交換する
  call oh_context_reduce_field(ctx, c_loc(rho(1,0,0,0,1)), &
                               c_loc(rho(1,0,0,0,2)), field_rho)
  call oh_context_exchange_borders(ctx, c_loc(rho(1,0,0,0,1)), &
                                   c_loc(rho(1,0,0,0,2)), exchange_rho, 0_c_int)
  call add_received_planes()

  ! (7) 自分の領域の場を解き、(8) 境界を交換して family に配る
  call solve_field()
  call oh_context_exchange_borders(ctx, c_loc(ef(1,0,0,0,1)), &
                                   c_loc(ef(1,0,0,0,2)), exchange_e, 0_c_int)
  call oh_context_bcast_field(ctx, c_loc(ef(1,0,0,0,1)), &
                              c_loc(ef(1,0,0,0,2)), field_e)
end do
```

番号は [1 step の流れの図](concepts.md#1-step-の流れ) と同じです。`push`、`deposit`、`add_received_planes`、
`solve_field` は、アプリケーションが用意する手続きです。場の配列は、最後の次元が 1 なら primary、2 なら secondary です
（[場の配列の用意](level3-geometry.md#場の配列を用意する)）。

### 行き先を数える

`nphgram` には、自分が持つ粒子を、行き先の領域、species、いまの側（primary / secondary）で分けて数えます。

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
  transbound の直後に `oh_context_bcast_field()` で場を配り直します。

`sdid` を結び付けていないときは、`oh_context_get_region_ids(ctx, c_loc(ids(1)))` で同じ値を写し取れます。

## 粒子を足す

step の途中で粒子を足すには、粒子を 1 つ用意して渡します。OhHelp が配列の後ろに写し、行き先を数えます。

```fortran
type(my_particle), target :: new_particle
type(my_particle), pointer :: copy
type(c_ptr) :: copy_ptr

copy_ptr = oh_context_inject_particle_get(ctx, c_loc(new_particle))
```

足した粒子は、次の transbound で primary か secondary の並びに入ります。戻り値は、配列の中の写しを指す
`type(c_ptr)` です。

足した粒子を取り消すときや、行き先を変えるときは、数も合わせます。

```fortran
call oh_context_remove_injected_particle(ctx, copy_ptr)   ! 数を戻す
call c_f_pointer(copy_ptr, copy)
copy%region = new_region                                  ! 座標も直す
call oh_context_remap_injected_particle(ctx, copy_ptr)    ! 新しい行き先で数える
```

![粒子を足す関数と、行き先ごとの数の変化。remove を呼ばずに remap すると二重に数えられる](../figures/injection.svg)

- `oh_context_remap_injected_particle()` は加算だけをします。先に remove を呼ばないと、前の数が残ります。
- `region` を負にするだけでは、数は戻りません。
- 行き先を[座標で決める](v2-particle-and-weight-fortran.md#座標で行き先を決めるlevel-3) adapter では、取り消しに座標の変更も要ります。
- 粒子を足した後に `oh_context_set_total_particles()` を呼ぶと、その粒子はふつうの粒子として確定し、
  remove と remap は使えなくなります。

## 終わり

```fortran
call oh_context_unbind_particle_accounting(ctx)
call oh_context_unbind_particles(ctx)
call oh_context_unbind_region_ids(ctx)
call oh_context_destroy(ctx)     ! MPI_Finalize より前に
```

止まったときに見るところは [C の頁の表](pic-lifecycle.md#止まったとき) と同じです。

## v1 の初期化の引数を持つプログラム

v1 の `oh3_init` に渡す配列を既に持つ Fortran のプログラムでは、`oh3_init_raw()` で初期化する移行のしかたを勧めます。
配列の形と番号は v1 のまま使え、v1 の module は要りません。使い方は
[Level ごとの API の「raw init bridge」](api-by-level-fortran.md#raw-init-bridge) にあります。
