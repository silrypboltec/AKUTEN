# AKUTEN files in Nix. SPEC.md, "Nix packages", describes the rules.
#   akuten = import ./nix/lib.nix pkgs;
#   akuten.read { file = ./config.AKUTEN; schema = ./schema.AKUTEN; }  -> attribute set, as akuten --json
#   akuten.mkPackage ./package.AKUTEN                                 -> derivation
# shortcut: evaluation builds a small derivation (import from derivation), which nixpkgs itself
# forbids. A parser in pure Nix would be needed to use this there.
pkgs:
let
  inherit (pkgs) lib;

  # The folder of the file, with nothing but its .AKUTEN files, for include
  folder = file:
    let dir = builtins.dirOf file; in
    if toString dir == builtins.storeDir then builtins.storeDir
    else "${lib.cleanSourceWith {
      src = dir;
      name = "akuten-files";
      filter = path: type: type == "directory" || lib.hasSuffix ".akuten" (lib.toLower path);
    }}";
  # A generated file is alone in the store
  name = file: if folder file == builtins.storeDir then baseNameOf "${file}" else baseNameOf file;

  read = { file, schema ? null }:
    let
      # From inside of the folder, as builtins.fromJSON refuses text with store paths
      json = pkgs.runCommand "akuten.json" { } ''
        cd ${folder file}
        ${pkgs.python3}/bin/python3 ${../akuten.py} --json ${
          lib.optionalString (schema != null) "--schema ${lib.escapeShellArg "${folder schema}/${name schema}"}"
        } -- ${lib.escapeShellArg (name file)} > $out
      '';
    in
    builtins.fromJSON (builtins.readFile json);

  dependencies = [
    "buildInputs" "nativeBuildInputs" "propagatedBuildInputs" "propagatedNativeBuildInputs"
    "checkInputs" "nativeCheckInputs"
  ];

  mkPackage = file:
    let
      data = read { inherit file; };
      find = what: set: name: lib.attrByPath (lib.splitString "." name) (throw "${toString file}: ${what}.${name} not found") set;
      nest = name: lib.setAttrByPath (lib.splitString "." name);
      convert = name: value:
        if name == "src" && lib.hasPrefix "./" value then builtins.dirOf file + "/${lib.removePrefix "./" value}"
        else if name == "meta.license" then find "lib.licenses" lib.licenses value
        else if value == "true" then true
        else if value == "false" then false
        else value;
      phase = name: function:
        if lib.elem function.language [ "sh" "bash" ] then function.body
        else throw "${toString file}: ${name} is written in ${function.language}, but phases have to be sh or bash";
      attrs = lib.foldl' lib.recursiveUpdate { } (
        lib.mapAttrsToList (name: value: nest name (convert name value)) data.vars
        ++ lib.mapAttrsToList (name: list: nest name (if lib.elem name dependencies then map (find "pkgs" pkgs) list else list)) data.lists
        ++ lib.mapAttrsToList (name: function: nest name (phase name function)) data.functions
      );
      # src.url, src.hash and so on are the arguments of a fetcher
      fetched = lib.optionalAttrs (lib.isAttrs (attrs.src or null)) {
        src = find "pkgs" pkgs (attrs.src.fetcher or "fetchurl") (removeAttrs attrs.src [ "fetcher" ]);
      };
    in
    pkgs.stdenv.mkDerivation (attrs // fetched);
in
{ inherit read mkPackage; }
