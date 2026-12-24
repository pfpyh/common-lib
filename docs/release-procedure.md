# Release Procedure

Releases are cut from a `release/<version>` branch and merged into
`main`. `main` always points at the latest release.

## Branch model

- `release/<version>` is the development base for that version. It is
  created from `main` after the previous release and is protected:
  changes land only through pull requests with all required status
  checks green.
- Work branches are named `dev/<topic>` and target the current
  `release/<version>` branch.
- Individual changes are squash-merged, keeping the `task: COMMO-xx`
  footer in the squash commit message.

## Cutting a release

1. Confirm every task planned for the version is Integrated, and no
   open pull request targets the release branch.
2. Set the version in `CMakeLists.txt` (`project(common-lib VERSION
   <version>)`) in a release-preparation pull request, if it is not
   already set. The CMake version, the branch name, the tag, and the
   release note must all agree.
3. Write the release note (English, vault `00. Note/common-lib/Release/`)
   following the release note template: gate results, change log in
   merge order with breaking changes called out, and open issues with
   their closing conditions.
4. Open a pull request from `release/<version>` into `main` and merge
   it as a merge commit (not squash), so the release history stays
   visible. Precedent: 0.0.3, PR #21, merge commit `2f73abe`.
5. Verify the `main` CI run: all blocking (required check) CI jobs
   must succeed, including any whose failure would be masked by
   `continue-on-error`. A masked blocking failure is a failure; do
   not tag until `main` is clean. Non-blocking/report-only jobs
   (for example clang-tidy until COMMO-68 lands) are advisory and
   do not gate the tag.
6. Tag the `main` merge commit as `v<version>` and push the tag.
   Tags are immutable: never move or delete a published tag. If a
   release is broken, ship a new patch version instead.
7. Move the version's Integrated tasks to Released and record the
   release pull request link on the release task and in the release
   note.
8. Create the next `release/<next-version>` branch from `main`, make
   it the default branch, and confirm branch protection covers it
   (`release/*` ruleset) before new work targets it.
9. Delete merged `dev/*` work branches. The previous release branch
   is deleted once its successor exists and the tag is in place.

## Retroactive tags

Releases before this procedure had no tags. `v0.0.3` is tagged
retroactively on the 0.0.3 `main` merge commit `2f73abe`
(2026-12-22). Earlier versions are not tagged; their merge commits
remain the reference.

## Versioning

- The version is `MAJOR.MINOR.PATCH`. Until 1.0.0, a minor bump may
  contain breaking changes; each one must be called out in the
  release note.
- From 1.0.0, breaking changes require a major bump.
