"""PlatformIO hook: build the web interface, the skill for AI apps and the library of lights into the program."""

import os
import subprocess
import sys

Import("env")  # noqa: F821 (provided by PlatformIO)

project = env.subst("$PROJECT_DIR")  # noqa: F821
generated = os.path.join(env.subst("$BUILD_DIR"), "generated")  # noqa: F821
result = subprocess.run([sys.executable, os.path.join(project, "scripts", "embed_web.py"),
                         os.path.join(project, "web"),
                         os.path.join(project, "skills", "uniglow-setup"),
                         os.path.join(project, "library", "fixtures.json"),
                         os.path.join(generated, "embedded_web.h")])
if result.returncode != 0:
    env.Exit(1)  # noqa: F821
env.Append(CPPPATH=[generated])  # noqa: F821
