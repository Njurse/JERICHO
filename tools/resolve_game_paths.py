#!/usr/bin/env python3
"""Resolve Driver 1 / Driver 2 / Euro 43 folders for BAKE_D1_CARS.

Prefers GAMES/<GAME>/ over a root DRIVER2/ junction. See jericho_setup.paths.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from jericho_setup.paths import main  # noqa: E402

if __name__ == "__main__":
    sys.exit(main())
