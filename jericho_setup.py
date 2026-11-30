#!/usr/bin/env python3
"""JERICHO game setup. Run with no arguments for the guided prompt."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
for cand in (os.path.join(HERE, "tools"), os.path.join(HERE, "..", "..", "..", "tools")):
    if os.path.isdir(os.path.join(cand, "jericho_setup")):
        sys.path.insert(0, cand)
        break

from jericho_setup.cli import main  # noqa: E402

if __name__ == "__main__":
    sys.exit(main())
