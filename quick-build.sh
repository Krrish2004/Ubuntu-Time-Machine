#!/bin/bash
# Kept for existing instructions; build-package.sh is the one build script.
exec "$(dirname "${BASH_SOURCE[0]}")/build-package.sh" "$@"
