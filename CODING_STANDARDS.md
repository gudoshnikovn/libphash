# Coding standards

The rules the code, the tests and the documentation of libphash follow. Each one has its
reason and, in *italics*, what enforces it: a compiler flag, a script, a CI job, or
*review* where no tool can tell.
[Contributing](https://gudoshnikovn.github.io/libphash/project/contributing/) is the way from a fork
to a merged change, and the [development guide](https://gudoshnikovn.github.io/libphash/development/)
describes the builds, the scripts and the CI jobs named here.

## Language and warnings

- **The code is strict ISO C that compiles as C11, C17 and C23.** The build uses C17
  without extensions. Under a strict dialect glibc hides everything that is not ISO C, so
  a file that relies on `M_PI` or a POSIX function compiles on macOS and fails on Linux.
  *`scripts/lint/check_strict_iso.sh` and the `c-standard-matrix` job.*
- **The library compiles without a warning** under the set in `CMakeLists.txt`
  (`PHASH_LIBRARY_WARNING_CANDIDATES`), on GCC and Clang. The set rules out, among others,
  variable-length arrays, implicit conversions that can change a value, a `switch` that
  misses an enumerator and `==` between floats. Sources with no warnings make every new one
  a finding. *The `strict-warnings` job.*
- **The layout is clang-format's.** Nobody argues about it in review, and a diff shows only
  what changed. The choices and their reasons are under
  [Formatting](https://gudoshnikovn.github.io/libphash/development/#formatting).
  *`scripts/build/format.sh --check`.*

## Naming

- **External linkage means `ph_`.** Every function and variable that is not `static` is
  named `ph_*`, public or internal: the library shares one C namespace with whatever links
  it. *`scripts/abi/check_exported_symbols.sh`, the vendored `stbi_*` and `stbir_*`
  excepted.*
- **A `static` function may go without the prefix.** It is invisible outside its file; both
  forms are in use, and neither is renamed to match the other.
- **Types are `ph_*_t`** (`ph_context_t`), **macros and constants `PH_*`** in upper case
  (`PH_DIGEST_MAX_BYTES`), **files lower case with underscores** (`color_moments.c`), so a
  name says what it is. *Review.*
- **An include guard is `PH_<PATH>_H`**, for the file's path from `include/` or `src/`:
  `PH_HASHES_HASHES_H` for `src/hashes/hashes.h`. Two headers then cannot share a guard.
  *Review.*

## Headers and includes

- **`include/libphash.h` is the whole public API.** Everything under `src/` is internal and
  has one header per subsystem
  ([Source map](https://gudoshnikovn.github.io/libphash/development/#source-map)).
  The public header compiles on its own, without a warning, in a program that includes
  nothing else. *`scripts/lint/check_public_header.sh`.*
- **A file includes the headers whose names it uses**, spelled by their path from `src/`
  (`#include "image/image.h"`), not through another header's includes and not with `../`. A
  header can then drop an include without breaking its users. *Review.*
- **The stb headers are the one exception**: they are included by their path relative to
  the including file (`#include "../vendor/stb_image.h"`), so that `vendor/` is not an
  include directory and no other vendored header can be picked up by a bare name. *Review.*

## Conversions and casts

An implicit conversion that can change a value, such as a signed int turning into a huge
`size_t` or a `double` narrowing into a byte, is a warning
(`-Wconversion -Wsign-conversion`). A cast is not the way to silence one. In order of
preference:

1. **The right type from the start.** A size, count, offset or loop index over a buffer
   is `size_t`; a value that is naturally small and signed (a pixel, a weight, a clamped
   coordinate) stays `int` and is never mixed with unsigned arithmetic.
2. **One conversion at the boundary.** Dimensions arrive as `int` from the public API and
   the configuration and are validated there. Where such a value enters size or address
   arithmetic, it goes through `ph_size()` (`src/safety.h`) once, into a `size_t` local.
   The function names the precondition and asserts it.
3. **A cast only with its reason.** A cast is right when the code knows something the
   type system does not: a value already range-checked, a narrowing that rounding makes
   exact, a type a third-party API insists on. The reason is stated next to it or is
   evident from the check directly above it. A cast whose only purpose is to make a
   warning go away is a defect: it hides exactly the value the warning is about.

Compilers warn about implicit conversions, not explicit ones, so two checks watch the
casts. *`scripts/lint/check_casts.py`* counts the explicit casts in each file under `src/`
(the stb instantiations and `(void)` discards aside) against
`scripts/lint/explicit_casts.txt` and fails on any difference, until
`scripts/lint/check_casts.py --update` records it in the same change: an added cast is
always in the diff for review. *clang-tidy's `bugprone-misplaced-widening-cast`*, in the
`strict-warnings` job, catches a cast that widens the result of an arithmetic which has
already overflowed in the narrower type, such as `(uint64_t)(a * b)` on two ints.

## Errors and memory

- **A public function checks its arguments and reports a failure to the caller**: a
  `ph_error_t`, or -1 from the comparison functions that return a number. The library does
  not print and does not exit, because it runs inside someone else's process. *Review; the
  codes and their texts are held by `test_error_diagnostics`.*
- **`assert()` states what the code around it has already ensured.** It never checks input:
  a build with `NDEBUG` has no asserts. *Review.*
- **A function that loads or computes is declared `PH_NODISCARD`**, since its output means
  nothing without its error code. *Review; `scripts/lint/check_public_header.sh` checks that
  the attribute works.*
- **A size computed from an image's dimensions or a caller's count is checked for overflow
  before it is allocated**, with `ph_safe_image_alloc_size()` or against `SIZE_MAX / n`. A
  file chooses its dimensions, and a product that wraps allocates too little.
  *`test_pixel_count_overflow`, the `build-and-test-32bit` and `fuzz` jobs, and review.*
- **Every allocation is checked, and everything is released on every path.** Running out of
  memory is `PH_ERR_ALLOCATION_FAILED`, never a crash or a verdict on the file.
  *`test_alloc_failure`, also under Valgrind, and the `sanitizers` job, which reports
  leaks.*
- **A multi-byte field of a file is read with the functions of `src/bytes.h`**, not through
  a cast pointer: they state the byte order and do not need alignment. *`-Wcast-align`,
  UBSan, and review.*

## Threads and reproducible results

- **No mutable global state**, except a table filled once behind an atomic flag. One
  context per thread is then all a caller has to know. *The `tsan` job, and review.*
- **The same pixels and settings give the same hash on every platform.** Stored hashes are
  compared across machines. So hash code takes `cos`, `sin`, `exp`, `log` and `cbrt` from
  `src/detmath.h` and not from the platform's libm, whose results differ in the last bit,
  and the builds turn floating-point contraction off. *`test_golden_hashes`, in every CI
  job that runs the tests.*
- **A change to the values an algorithm computes raises its revision**, so that a stored
  hash can be told from a new one. It comes with the regenerated golden files, a row in
  `docs/hash-revisions.tsv` and a changelog entry
  ([Golden hashes](https://gudoshnikovn.github.io/libphash/development/#golden-hashes)).
  *`test_golden_hashes`, and `make docs` for the row.*

## Public API and ABI

[Compatibility and versioning](https://gudoshnikovn.github.io/libphash/project/compatibility/) is the
promise to users; these rules keep it. The `abi-compat` job compares every change with the
latest release.

- **Nothing public is removed, renamed or given another signature or layout within a major
  version.** The shared library's soname carries only the major version, so a compiled
  program loads any later 2.x. A function that has a better replacement is deprecated and
  keeps working. *The `abi-compat` job, and `test_abi` for the struct layouts.*
- **Error codes are append-only.** Bindings map the integers to their own exceptions. A new
  code takes the next free negative value at the end of the enumeration, and no value is
  renumbered or reused: -2 and -4 stay reserved. *The `abi-compat` job and
  `test_error_diagnostics`.*
- **A public enum ends in a `*_FORCE_INT32_` enumerator**, and new enumerators go before it.
  It keeps the enum 32 bits wide under `-fshort-enums`, the default on some Arm ABIs, where
  the compiler would pick the smallest type that fits. *`test_abi`, built a second time with
  `-fshort-enums`.*
- **A struct gains fields only at its end, and only if it starts with `struct_size`.** An
  older caller has allocated the smaller struct; `struct_size` says which one it has.
  *`scripts/abi/check_abi_layout.py`.*
- **Every public declaration has a doc comment**, with `@since X.Y.Z` and a line in
  `docs/symbols-in-versions.txt` if it was added after 2.0.0. The API reference is generated
  from them ([Adding new features](https://gudoshnikovn.github.io/libphash/development/#adding-new-features)).
  *`make docs`.*
- **The shared library exports the functions of `libphash.h` and nothing else**, so that an
  internal helper or a bundled decoder cannot clash with the program's own.
  *`scripts/abi/check_exported_symbols.sh`.*

## Tests

- **A fix or a new behavior comes with a test that fails without it.** *Review, and the
  coverage thresholds of the `coverage-cmake` job.*
- **A test is a file `tests/src/test_<name>.c`** that builds into a program of its own. Both
  build systems find it by its name. *Review.*
- **A test does not depend on timing or on another test**, because the tests run side by
  side. It writes its scratch files under names of its own, relative to the working
  directory, removes them before it exits, and reads fixtures through `TEST_DATA_DIR`.
  *Review.*
- **Pseudo-random input comes from a fixed generator** (`ph_test_rng()` in
  `test_macros.h`), not from `rand()`, whose sequence differs between C libraries: a failure
  would reproduce on one platform only. *Review.*
- **An input the fuzzer crashed on is minimized and added to `tests/fuzz/seeds/`** in the
  commit that fixes it, so that every later fuzzing run starts with it. *Review.*

## Comments and documentation

- **Text describes the library as it is, in the present tense.** A comment says what holds
  and why; how the code got there is in the commit message. Only `CHANGELOG.md` and
  `MIGRATION.md` compare versions. A reader of the current code has not seen the earlier
  one, and "recently" is out of date the next day.
  *`scripts/lint/check_final_state_voice.sh` for the clear cases, and review.*
- **A comment gives the reason the code cannot show**, and a test's comment states the
  contract the test holds. *Review.*
- **The spelling is American** (color, behavior, normalize, gray) in documentation, doc
  comments and commit messages. Text quoted from a source keeps the source's spelling.
  *`scripts/lint/check_spelling.py`, for the Markdown files and the public header.*
- **The documentation names every public function, CMake option, setter and error code.**
  *`scripts/lint/check_docs_coverage.sh`.*
- **Code on a page of the site is included from a file that CI compiles**, and figures and
  measured tables are generated by the build, so neither can drift from the library
  ([Documentation site](https://gudoshnikovn.github.io/libphash/development/#documentation-site)).
  *`scripts/docs/build_examples.sh`, the strict site build, and review.*
- **Shell scripts pass shellcheck** at the `warning` level. *The `format-check` job.*

## Commits, pull requests and the changelog

- **A commit message has a short imperative summary in English**, and a body when the diff
  does not show the reason. The summary starts with `fix:`, `feat:`, `docs:`, `test:`,
  `build:`, `ci:`, `perf:` or `refactor:`, which makes the history easy to scan. *Review.*
- **`Fixes #N` closes an issue, `Refs #N` mentions one.** GitHub closes the issue when the
  commit reaches `main`, and the history keeps the link to the discussion. *Review.*
- **A pull request is one logical change.** It can then be reviewed, and reverted, on its
  own. *Review.*
- **A change that a user can observe has an entry under `[Unreleased]` in `CHANGELOG.md`**,
  with its issue number: `Added`, `Changed`, `Deprecated`, `Fixed` or `Security`, `Hash
  changes` for new hash values, `BREAKING CHANGES` for what breaks a caller, with the way to
  adapt or a link to the migration guide. An internal refactoring, a test, a CI change or a
  correction to a comment needs none. *Review.*
