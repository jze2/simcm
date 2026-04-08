# third_party

This directory contains vendored third-party libraries used by simcm.

---

## csv.hpp — CSV for C++

| Field        | Value                                            |
|--------------|--------------------------------------------------|
| Library      | CSV for C++                                      |
| Version      | 2.5.0                                            |
| Upstream URL | https://github.com/vincentlaucsb/csv-parser      |
| License      | MIT (full text embedded at the top of csv.hpp)   |
| Vendored on  | 2026-03-26                                       |
| File         | `third_party/csv.hpp`                            |

### Why vendored?

`csv.hpp` is a single-header library with no external dependencies.
Vendoring it pins the exact version used, avoids a CMake `FetchContent`
network hit during offline builds, and keeps the build fully reproducible.

### How to update

1. Download the new single-header amalgamation from the upstream release page:
   ```
   https://github.com/vincentlaucsb/csv-parser/releases
   ```
2. Replace `third_party/csv.hpp` with the downloaded file.
3. Update the **Version** and **Vendored on** fields in this README.
4. Rebuild and re-run the test suite (`make tests`) to verify compatibility.
