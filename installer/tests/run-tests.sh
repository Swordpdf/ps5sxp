#!/bin/bash
# Host tests: make host, then tests/test_installer.py.
set -euo pipefail
cd "$(dirname "$0")/.."
exec python3 tests/test_installer.py
