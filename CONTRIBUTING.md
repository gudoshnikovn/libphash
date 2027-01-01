# Contributing to libphash

Thanks for considering a contribution. This page is what you need to get a change
reviewed: a build, the checks to run and what a pull request contains. The rules for the
code itself are in the
[coding standards](https://gudoshnikovn.github.io/libphash/project/coding-standards/); how the
builds, the tests and CI work is in the
[development guide](https://gudoshnikovn.github.io/libphash/development/). Everyone taking part
follows the [code of conduct](https://gudoshnikovn.github.io/libphash/project/code-of-conduct/).

A question or a bug report is a contribution too:
[Support](https://gudoshnikovn.github.io/libphash/project/support/) says where it goes and what to
attach. Before you write code that adds to or changes the public API, or that changes hash
values, open an issue: the approach is agreed there first, so that no finished work has to
be turned down.

## Getting started

Fork the repository on GitHub, clone your fork and create a branch from `main`:

```bash
git clone https://github.com/<your-account>/libphash.git
cd libphash
git switch -c my-change
git submodule update --init --recursive   # the vendored decoders, for the CMake build only
```

There are two build systems, and they do not build the same library
([comparison](https://gudoshnikovn.github.io/libphash/development/#build-systems-and-their-defaults)):

```bash
# Makefile: portable, no dependencies, stb_image decodes everything
make -j8
make test -j8

# CMake: the vendored SIMD decoders (libjpeg-turbo, libpng, libwebp, zlib-ng)
cmake --preset release
cmake --build --preset release -j
ctest --preset release
```

## Before opening a pull request

Run these on every change to the code:

```bash
make -j8 && make test -j8      # portable build, every tests/src/test_*.c binary
make format                    # clang-format 23; commit whatever it changes
make debug && make test -j8    # the same tests under ASan and UBSan
```

- `make test -j8` runs the tests side by side. Each test's output is in
  `build/make-tests/test_<name>.log`, and is printed when the test fails.
- `make format` refuses to run with any clang-format other than major version **23**, since
  another one formats the same code differently. `pip install clang-format==23.1.1` installs
  the version CI uses.
- `make debug` starts with `make clean`, which deletes all of `build/`, and leaves sanitized
  objects behind: run `make clean` before the next ordinary `make`. `make clean-tests`
  removes only what the tests wrote.

If the change touches `CMakeLists.txt`, a native decoder (`src/loaders/`) or the batch
thread pool (`src/batch.c`), also build and test the `release` preset as above: the
Makefile build has no native decoder.

CI runs more than this: other platforms and compilers, 32-bit, ThreadSanitizer, Valgrind, a
fuzzing session, coverage thresholds and the ABI check. It decides whether a change can be
merged; the commands above find most problems before it does. The
[CI matrix](https://gudoshnikovn.github.io/libphash/development/#ci-matrix-githubworkflowsciyml) says what each
job checks, [Fuzzing](https://gudoshnikovn.github.io/libphash/development/#3-fuzzing-testsfuzzfuzz_loadc) and
[Coverage](https://gudoshnikovn.github.io/libphash/development/#two-coverage-targets-and-why-one-isnt-enough)
how to run those two yourself.

### If `test_golden_hashes` fails on your machine

`test_golden_hashes` compares every hash with a committed value, exactly. If it fails on
a platform or compiler the CI matrix does not cover, and you did not touch an algorithm,
that is a finding about the library, not a mistake on your side: open an issue with the
test's output and the line `test_build_info` prints
(`build/make-tests/test_build_info`, or `build/release/test_build_info` from CMake).
Please do not send a regenerated golden file. The values are the same on every platform
by design, so a different one points at a portability bug to fix.
[Golden hashes](https://gudoshnikovn.github.io/libphash/development/#golden-hashes) has the
procedure for a change that is meant to move them.

## Commit and PR conventions

- Pull requests target `main`, one logical change each. A bug fix does not carry an
  unrelated cleanup along, even in the same file.
- Fill in the pull request template. Its checklist tells the reviewer which checks you
  ran.
- A change that a user of the library can observe has a line in `CHANGELOG.md` under
  `[Unreleased]`; if it breaks existing callers, the line says how to adapt or links to the
  [migration guide](https://gudoshnikovn.github.io/libphash/guide/migration/).
- Commit messages are in English, with a short imperative summary. `Fixes #N` in the
  message closes the issue when the change reaches `main`.

[Commits, pull requests and the changelog](https://gudoshnikovn.github.io/libphash/project/coding-standards/#commits-pull-requests-and-the-changelog)
has the details.

## Public API stability

`include/libphash.h` is the whole public API, and programs compiled against one 2.x release
keep working with every later one. A change that removes or renames a public symbol, or
changes a signature, a struct's layout or an enumerator's value, waits for a major version.
Additions follow the rules for
[the public API and ABI](https://gudoshnikovn.github.io/libphash/project/coding-standards/#public-api-and-abi);
[Compatibility and versioning](https://gudoshnikovn.github.io/libphash/project/compatibility/) says
what each kind of release may change, hash values included. Everything under `src/` is
internal and can change freely. If you are not sure which side your change falls on, ask
in an issue before writing the code.

## Reporting a security issue

Do not open a public issue or pull request for a vulnerability, such as a crash or a
memory error that `ph_load_from_file()` or `ph_load_from_memory()` reaches on a crafted
file. The [security policy](https://gudoshnikovn.github.io/libphash/project/security/) has the private
channel and the response times.

## License

By contributing, you agree that your contribution is licensed under this project's
[MIT license](https://gudoshnikovn.github.io/libphash/project/license/).
