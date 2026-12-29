# SPDX-License-Identifier: GPL-3.0-or-later
# Makes code for fish out of the JSON of akuten. akuten.fish uses it.
def literal: "'" + gsub("(?<c>[\\\\'])"; "\\\(.c)") + "'";
# In these quotes, fish still replaces $HOME
def value: "\"" + gsub("(?<c>[\\\\\"])"; "\\\(.c)") + "\"";
def values: map(" " + value) | add // "";
def options($prefix): .options | to_entries[] | select(.key | startswith($prefix)) | .key |= ltrimstr($prefix);

. as $file
| (.options["shell.unset"] // [] | .[] | "set -e \(literal)"),
  (options("universal.") | "set -U \(.key)\(.value | values)"),
  (options("env.") | "set -gx \(.key) \(.value | value)"),
  (options("global.") | "set -g \(.key)\(.value | values)"),
  (.options["shell.path"] // [] | .[] | "fish_add_path -g \(value)"),
  (.functions | to_entries[]
    | .key as $name
    | if .value.language == "fish" then
        ($file.options["describe." + $name] | if . then " --description " + literal else "" end) as $description
        | "function \($name)\($description)\n\(.value.body)end"
      else
        "echo \("akuten: \($name) is written in \(.value.language), but functions of fish have to be fish" | literal) >&2"
      end),
  (.blocks[] | select(.kind == "aliases").entries[] | "alias \(.key | literal) \(.value | literal)"),
  ([.blocks[] | select(.kind | test("^keys(\\.|$)"))
    | (.kind | ltrimstr("keys") | ltrimstr(".")) as $mode
    | .entries[] | "    bind \(if $mode == "" then "" else "-M \($mode) " end)\(.key | literal) \(.value)\n"]
    | if length > 0 then "function fish_user_key_bindings\n\(add)end" else empty end),
  (.blocks[] | select(.kind == "startup").text)
