---
name: bylins-patch-coverage
description: Measure test coverage of the changed C++ lines locally with gcovr and diff-cover, installing them when missing, before a change is called done. Use when editing src/**/*.cpp, src/**/*.h or tests/ in the Bylins MUD repo, when preparing a PR, or when Codecov reports low patch coverage or asks to install its app.
---

# Bylins MUD — patch coverage before the PR

Codecov only displays a report that CI has already computed. The same numbers can be had locally,
before the push, with `gcovr` (coverage report) and `diff-cover` (changed lines only).

**The rule: a C++ change is not done until its patch coverage has been measured.** If `gcovr` or
`diff-cover` is missing, install it — a missing tool is not a reason to skip the step. If the
install or the measurement fails, say plainly that coverage was not measured and why; never quote a
number that was not produced by a run. Changes with no C++ in them (docs, help, configs) are exempt.

## 1. Tools

A permanent venv, no `sudo`, not in `/tmp`. Install before `meson setup`, and export `PATH` in every
new shell:

```bash
export PATH=~/.venvs/mudcov/bin:$PATH
command -v gcovr diff-cover meson || {
  python3 -m venv ~/.venvs/mudcov
  ~/.venvs/mudcov/bin/pip install meson gcovr diff-cover
}
```

`gcov` comes with GCC. No Codecov token, CLI or app is needed for any of this.

## 2. Measure

Use a separate build directory outside the source tree, and tell the user you are switching to it.
The options are the ones the `coverage` job in `.github/workflows/_linux.yml` uses; if they differ,
the workflow wins.

```bash
B=<build_dir>            # e.g. ../build_coverage
git remote -v            # find the remote that points at bylins/mud
git fetch <upstream> master

meson setup $B -Dbuild_profile=debug -Db_coverage=true -Dunity_size=45 -Dbuild_tests=true   # once
ninja -C $B -j$(($(nproc)/2)) tests/tests
ninja -C $B clean-gcda   # drop counters left by earlier runs
meson test -C $B
ninja -C $B coverage     # takes minutes; writes meson-logs/coverage.xml and coveragereport/index.html

diff-cover $B/meson-logs/coverage.xml --compare-branch=<upstream>/master
diff-cover $B/meson-logs/coverage.xml --compare-branch=<upstream>/master --branch-coverage
```

- Compare with `master` of `bylins/mud`. In a clone of a fork that is usually not `origin/master`,
  and a fork's master may lag behind.
- Uncommitted edits to tracked files are counted. A new source file is not, until
  `git add -N <file>`. Do not use `--include-untracked`: it crashes on an untracked directory that
  is a nested git repository (`Is a directory: 'src/third_party_libs/fmt/'`).
- `tests/` is excluded from the report by `gcovr.cfg`, so test files never show up in the result.

## 3. Read the two numbers

- **Plain run**: a line counts once it has been executed. Its `Missing lines` were never run by any
  test. This is the list to work from.
- **`--branch-coverage`**: a line with any branch not taken counts as uncovered. Codecov does not
  count partial lines as covered either, so this is the closer estimate of what the PR will show.
  The gap can be large (96% against 46% on the same patch).

Report both, and do not promise the user an exact Codecov percentage.

## 4. Act on it

- Cover every missing line with a test that checks behaviour. Then look at the partial lines for a
  real case nobody tests.
- Do not write tests only to move the number: no assertion-free calls, no chasing branches that the
  compiler generated for exceptions.
- If a line cannot reasonably be covered, name it (`file:line`) and give the reason.
- Check that a new test can fail: break the code it guards, see it go red, restore the code.

## 5. Boundaries

- Never commit the build directory or the reports.
- "Please install the Codecov app" in the PR comment is not fixable from the repository or a fork.
  Only the owner of the `bylins` GitHub account can install it: https://github.com/apps/codecov
- Do not change `codecov.yml`, `gcovr.cfg` or the workflow to improve the number.
