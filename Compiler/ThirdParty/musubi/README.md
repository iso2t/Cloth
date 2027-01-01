# Musubi

The standalone C core comes from [starwing/musubi at b5a6470](https://github.com/starwing/musubi/tree/b5a64709a79ef2431c7f05644c9c0b209e97af66). Its MIT license is in [LICENSE](LICENSE). The upstream generator derives `unidata.h` from the Unicode Character Database. [Upstream generator](https://github.com/starwing/musubi/blob/b5a64709a79ef2431c7f05644c9c0b209e97af66/misc/parseucd.lua) · [Unicode license](UNICODE-LICENSE)

The vendored header fixes the Windows default charset symbol and includes exact line starts in its byte-to-line search. The multiline and per-line label sorts skip arrays with fewer than two entries. An empty array can be null, for example when the only label appears in the margin.

`mu_lslice` leaves the end pointer equal to the start for empty slices. This avoids pointer arithmetic on the null slices used by `mu_reset` during report cleanup.

The renderer frees each cluster's label array before reusing the clusters for another source line, including lines shown only for context.

The build compiles `src/musubi_impl.c` as C and defines `MU_API` to support static linking on Windows.
