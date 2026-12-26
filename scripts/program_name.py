"""PlatformIO hook: name the native executable "uniglow"."""

Import("env")  # noqa: F821 (provided by PlatformIO)

env.Replace(PROGNAME="uniglow")  # noqa: F821
