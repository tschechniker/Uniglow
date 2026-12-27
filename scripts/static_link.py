"""PlatformIO hook: link statically, so the program runs on any distribution."""

Import("env")  # noqa: F821 (provided by PlatformIO)

env.Append(CCFLAGS=["-fPIE"], LINKFLAGS=["-static-pie"])  # noqa: F821
