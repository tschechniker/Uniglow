# Dependencies

Uniglow has no external dependencies in the shipped program. The approved exceptions below are used only in the CI.

The following are allowed without approval:

| Component | Used for | Part of the shipped program |
|---|---|---|
| C++17 standard library | everything | yes |
| ESP-IDF and its bundled components | ESP32 code only | yes |
| POSIX and Linux system calls | Linux code only | yes |
| PlatformIO | build tool | no |
| Unity | unit tests | no |
| GitHub runner images with their tools, such as `gh` | CI | no |
| Official GitHub Actions (`actions/*`), pinned to a commit hash | CI | no |

Everything else needs the maintainer's approval first. This includes `lib_deps`, components from the ESP Component Registry, Git submodules and third-party code copied into this repository. A request explains:

1. which problem the dependency solves
2. why writing our own solution is not reasonable
3. its license, size (flash and RAM) and maintenance status

## Approved exceptions

| Component | Version | License | Used for | Reason | Part of the shipped program |
|---|---|---|---|---|---|
| [git-cliff](https://github.com/orhun/git-cliff) | 2.14.2, pinned by hash | MIT or Apache-2.0 | next version and changelog | chosen by the maintainer instead of our own script | no |
| [esp-idf-sbom](https://github.com/espressif/esp-idf-sbom) | 1.5.0 | Apache-2.0 | CVE check of the firmware | matching ESP-IDF components to CVEs needs constantly maintained data | no |
| [codeql-action](https://github.com/github/codeql-action) | 4.39.7, pinned by hash | MIT, CodeQL itself is proprietary and free for public repositories | static analysis of our own code | a comparable analysis cannot be written ourselves | no |
