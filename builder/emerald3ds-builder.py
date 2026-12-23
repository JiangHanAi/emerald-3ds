"""Entry script for the standalone build (PyInstaller)."""

import multiprocessing
import sys

from emerald3ds_builder.__main__ import main

if __name__ == "__main__":
    multiprocessing.freeze_support()
    sys.exit(main())
