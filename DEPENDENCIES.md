# Dependencies

Uniglow has no external dependencies in the shipped program. **There are currently no approved exceptions.**

The following are allowed without approval:

| Component | Used for | Part of the shipped program |
|---|---|---|
| C++17 standard library | everything | yes |
| ESP-IDF and its bundled components | ESP32 code only | yes |
| POSIX and Linux system calls | Linux code only | yes |
| PlatformIO | build tool | no |
| Unity | unit tests | no |
| Official GitHub Actions (`actions/*`), pinned to a commit hash | CI | no |

Everything else needs the maintainer's approval first. This includes `lib_deps`, components from the ESP Component Registry, Git submodules and third-party code copied into this repository. A request explains:

1. which problem the dependency solves
2. why writing our own solution is not reasonable
3. its license, size (flash and RAM) and maintenance status

## Approved exceptions

None.
