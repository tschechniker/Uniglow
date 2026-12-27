"""PlatformIO hook: name the native executable "uniglow"."""

Import("env")  # noqa: F821 (provided by PlatformIO)

# Tests keep the default name. Otherwise "pio test" would replace the program.
if "test" not in env.GetBuildType():  # noqa: F821
    env.Replace(PROGNAME="uniglow")  # noqa: F821
