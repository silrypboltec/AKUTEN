# SPDX-License-Identifier: GPL-3.0-or-later
# An AKUTEN file as the config of fish. SPEC.md, "Fish", describes the rules. In config.fish:
#   source /path/to/akuten.fish ~/.config/fish/fish.AKUTEN
# It needs akuten and jq.
set -l here (status dirname)
set -l interactive no
status is-interactive; and set interactive yes

# Mistakes are shown by akuten, and everything else counts anyway
interactive=$interactive command akuten --json --schema $here/schema.AKUTEN -- $argv[1] | command jq -rf $here/config.jq | source
