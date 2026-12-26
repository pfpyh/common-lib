# Submodule Policy

common-lib vendors its third-party dependencies as git submodules under
`extern/`. Each submodule points at a personal fork so that a pinned
revision stays available even if upstream moves or disappears.

| Submodule | Fork | Upstream | Local patches |
|---|---|---|---|
| `extern/googletest` | `pfpyh/common-ext-googletest` | google/googletest | none |
| `extern/flatbuffers` | `pfpyh/common-ext-flatbuffers` | google/flatbuffers | yes |
| `extern/asio` | `pfpyh/common-ext-asio` | chriskohlhoff/asio | none |

Only flatbuffers carries local patches. googletest and asio are
unmodified, so they can track upstream directly; the forks exist only to
pin revisions. Any new local patch to a submodule must be recorded in
this table in the same pull request that introduces it.

## Pinned revisions

The pinned revision is the submodule commit recorded in this
repository. As of 2026-12-24 (`release/0.1.0`, `2ecf669`):

- googletest: `52eb8108c5bdec04579160ae17225d66034bd723`
- flatbuffers: `af8654d231eb715d349e5ce06319b01816c49cdd`
- asio: `55684d42ac00021b4c31ba8571aca414c863ead5`

Update this list whenever a pin moves.

## Update policy

- Check for upstream updates before cutting each `release/*` branch,
  and whenever a security fix is announced for a vendored library.
  There is no automatic bump; every update is a deliberate change.
- Update one submodule per pull request, so a failure is attributable
  to a single dependency.
- For flatbuffers, rebase the local patches onto the new upstream
  revision in the fork first, then move the pin. If a patch is no
  longer needed, drop it and update the table above.
- Compatibility checks required before merge:
  - all blocking (required check) CI jobs pass, including the
    sanitizer and coverage jobs, with no failure hidden by
    `continue-on-error`; non-blocking/report-only jobs (for example
    clang-tidy until COMMO-68 lands) are advisory and do not gate
    the merge;
  - the new revision still builds as C++17 on Linux and Windows;
  - public headers still compile standalone (the
    `test-standalone-headers` target);
  - the upstream license is unchanged, or the change is called out in
    the pull request.
- A submodule update that changes public headers or serialized formats
  (flatbuffers) is a breaking-change candidate: note it in the release
  note for the version that first contains it.

## Clone setup

```bash
git submodule update --init --recursive
```
