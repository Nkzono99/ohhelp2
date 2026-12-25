# ohhelp2

> Lang: **日本語** | [English](README.en.md)

OhHelp は、MPI の PIC（particle-in-cell）計算で、process ごとの粒子の計算量をそろえるライブラリです。
領域の切り方は変えずに、粒子の少ない process が、混んだ領域の粒子の一部を引き取ります。
Nakashima et al. [^nakashima_2009] の方法で、物体の周りや磁気圏のように粒子が偏り、時間とともに変わるプラズマの計算に使われています。

![4 × 4 領域の粒子の偏りと、process ごとの粒子数。領域 5 に 420 粒子が集まる。OhHelp が分担した後は、どの process も 100 粒子になる](doc/v2/figures/overview.svg)

*棒グラフは、[`balance_example.c`](doc/v2/figures/balance_example.c) を 16 process で動かした結果です。*

この repository は、OhHelp を独立に発展させた v2 です。v1 の API との互換性は保っていません。

## できること

- **自分の粒子の形のまま使えます。** 粒子ごとの構造体（AoS）でも、項目ごとの配列（SoA）でも構いません。
- **領域ごとに重みを付けられます。** 1 粒子の計算時間が違う領域があっても、計算量がそろいます。
- **context が独立しています。** 1 つの program で複数の計算を動かせます。
- **任せる範囲を 4 段階から選べます。** 分担を決めるだけ（Level 1）、粒子の転送まで（Level 2）、座標から領域を求めることと
  場の通信まで（Level 3）、格子点ごとの並べ替えまで（Level 4p / 4s）。
- **C と Fortran から使えます。** Fortran の module は `ohhelp_v2` です。v1 の初期化の引数を持つプログラムには、
  `oh2_init_raw()` / `oh3_init_raw()` があります。

## 導入

[fpm](https://fpm.fortran-lang.org/) の `fpm.toml` に書き足します。

```toml
[dependencies]
ohhelp2 = { git = "https://github.com/Nkzono99/ohhelp2", tag = "v2.7.2" }
```

MPI の compiler wrapper を指定して build します。

```sh
fpm build --compiler mpifort --c-compiler mpicc
```

fpm を使わないときは、source をそのまま compile します。`oh_v2.F90` は Fortran から使うときだけ要ります。

```sh
mpicc -c -Iinclude src/c/*.c
mpifort -c -Iinclude src/fortran/oh_v2.F90
ar rcs libohhelp2.a *.o
```

次の macro は、library と、それを使うプログラムの両方に同じものを渡します。

| macro | 意味 |
| --- | --- |
| `-DOH_DIMENSION=2` | 空間の次元（1〜3、既定は 3） |
| `-DOH_LIB_LEVEL_4P` / `-DOH_LIB_LEVEL_4S` | Level 4p / 4s を使う |

## 文書

はじめての人は、上から順に読んでください。

| 頁 | 内容 |
| --- | --- |
| [OhHelp の仕組み](doc/v2/usage/concepts.md) | process が持つもの、だれがどこを手伝うか、1 step の流れ |
| PIC への組み込み（[C](doc/v2/usage/pic-lifecycle.md)、[Fortran](doc/v2/usage/pic-lifecycle-fortran.md)） | 呼ぶ順番と、止まったときに見るところ |
| [領域と場の設定](doc/v2/usage/level3-geometry.md) | 領域の分け方、境界、場の配列と通信の指定 |
| Level の選び方と API（[C](doc/v2/usage/api-by-level.md)、[Fortran](doc/v2/usage/api-by-level-fortran.md)） | 任せる範囲と関数の一覧 |
| 粒子の形と重み（[C](doc/v2/usage/v2-particle-and-weight.md)、[Fortran](doc/v2/usage/v2-particle-and-weight-fortran.md)） | particle adapter、領域の重み |
| [SoA で粒子を持つ](doc/v2/usage/soa-particles.md) | 項目ごとの配列で持つとき |
| [設計](doc/v2/design/README.md)（英語） | 内部の作りと約束 |
| [v1 の説明書](doc/v1/) | 元の OhHelp の資料 |

## 開発時の検査

repository の一番上で、標準の検査を動かします。

```sh
bash scripts/test.sh
```

| 要るもの | 環境変数 |
| --- | --- |
| MPI の compiler wrapper | `MPICC`（既定 `mpicc`）、`MPIFC`（`mpifort`）、`MPICXX`（`mpic++`） |
| MPI の実行 command | `MPIRUN`（`mpirun`）、`MPIRUN_FLAGS`（slot が足りないと言われたら `--oversubscribe`） |
| fpm | 無い環境だけ `OH_CHECK_FPM=0` で省く |
| `timeout` | `TEST_TIMEOUT`（1 つの test の上限、既定 `60s`） |

fpm の検査は package の build だけです。実行の test は `scripts/docker-build-test.sh` が行います（名前に反して Docker は使いません）。

### coverage

C と Fortran の coverage は、GCC / GFortran を使う MPI の wrapper で測ります。

```sh
bash scripts/coverage.sh
```

中では `COVERAGE=1 bash scripts/docker-build-test.sh` を動かし、`gcovr` の報告を 2 つ作ります。

| 報告 | 範囲 |
| --- | --- |
| `build/coverage/full/` | v1 から引き継いだ部分を含む `src/` と `include/` の全体 |
| `build/coverage/index.html`、`coverage.xml` | v2 で書き直した部分。context、particle adapter、負荷分散の補助、Fortran の v2 module。行 coverage 85% 以上を合格とする |

合格の値は `COVERAGE_MIN_LINE` で変えられます。wrapper が OpenMPI の `-showme:compile` に対応していないときは、
`FC_MPI_COMPILE_FLAGS` に Fortran の MPI module の include の指定を渡します。

### v1 の Markdown と図

`doc/v1/markdown/` は PDF から作ります。作り直しても同じになるかは、Python 3.10 以上に `requirements-doc.txt` を入れて確かめます。

```sh
PYTHON=python3.11 bash scripts/check-v1-markdown.sh
```

`doc/v2/figures/` の SVG は script が描きます。図を直すときは script を直して作り直します。

```sh
python3 doc/v2/figures/make_figures.py           # 作り直す
python3 doc/v2/figures/make_figures.py --check   # SVG が script と合っているか
```

## License

元の OhHelp に由来する code を含み、その一部の file には非商用に限る条件が付いています。全体のまとめは
[LICENSE.md](LICENSE.md) にあります。

- 元の OhHelp の条件: [`LICENSES/OhHelp-NonCommercial.txt`](LICENSES/OhHelp-NonCommercial.txt)
- Jin Nakazono が書いた部分の MIT License: [`LICENSES/MIT.txt`](LICENSES/MIT.txt)

MIT License は、特に断りのない限り Jin Nakazono が書いた file と部分だけに適用され、元の OhHelp の条件を置き換えません。
repository 全体の商用利用の可否は確認できていません。商用で使う前に、権利者に問い合わせてください。

## 文献

[^nakashima_2009]: Nakashima, H., Y. Miyake, H. Usui, and Y. Omura (2009), OhHelp: A Scalable Domain-Decomposing Dynamic Load Balancing for Particle-in-Cell Simulations, *Proceedings of the 23rd International Conference on Supercomputing (ICS '09)*, 90–99, [doi:10.1145/1542275.1542293](https://doi.org/10.1145/1542275.1542293).
