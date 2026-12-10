#!/bin/sh
# Thin wrapper so an agent can call ./search.sh with the exact same
# arguments as search.py (see search.py --help / README.md).
# Requires python3 (stdlib only) -- present on Marcus's Bazzite box and
# in every agent sandbox this pack has been handed to so far.
exec python3 "$(dirname "$0")/search.py" "$@"
