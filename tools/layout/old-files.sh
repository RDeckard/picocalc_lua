#!/bin/sh
# Prints the card files that releases up to v0.8.0 shipped and the present layout no longer has,
# one path a line: every path this repository ever tracked under sd_files, less the paths that are
# there now and less settings, history and pictures, which belong to the card's owner.
#
#   tools/layout/old-files.sh > sd_files/lua/apps/update/old-files.txt
#
# sd_files/lua/apps/update/migrate.lua deletes the files this lists from a card that still has them.
set -e
repo=$(cd "$(dirname "$0")/../.." && pwd)
cd "$repo"
git log --all --no-renames --pretty=format: --name-only --diff-filter=A -- sd_files | sed -n 's#^sd_files/##p' | sort -u > /tmp/old-files.$$.ever
(cd sd_files && git ls-files -co --exclude-standard) | sort > /tmp/old-files.$$.now
comm -23 /tmp/old-files.$$.ever /tmp/old-files.$$.now \
    | grep -v -E '\.conf$|^lua/shell/\.shell_history$|^lua/shell/screenshots/|^lua/shell/commands\.tar\.gz$|^lua/shell/update_config\.lua$'
rm -f /tmp/old-files.$$.ever /tmp/old-files.$$.now
