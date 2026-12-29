# AKUTEN files in Nix. SPEC.md, "Nix packages", describes the rules.
#   akuten = import ./nix/lib.nix pkgs;
#   akuten.read { file = ./config.AKUTEN; schema = ./schema.AKUTEN; }  -> attribute set, as akuten --json
#   akuten.mkPackage ./package.AKUTEN                                 -> derivation
# shortcut: evaluation builds a small derivation (import from derivation), which nixpkgs itself
# forbids. A parser in pure Nix would be needed to use this there.
pkgs:
let
  inherit (pkgs) lib;

  # Only the command, so that it can be built before everything else in this project
  akuten = pkgs.runCommandCC "akuten-reader" { } ''
    mkdir -p $out/bin
    $CC -std=c11 -O2 -o $out/bin/akuten ${../src}/*.c -lm
  '';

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

  # env: variables for conditions, as $USER and so on are not those of the user during a build
  read = { file, schema ? null, env ? { } }:
    let
      # From inside of the folder, as builtins.fromJSON refuses text with store paths
      json = pkgs.runCommand "akuten.json" { inherit env; } ''
        cd ${folder file}
        ${akuten}/bin/akuten --json ${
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
      # !:{ meta = and !:=meta.description= are the same
      inMaps = lib.concatMapAttrs (map: lib.mapAttrs' (key: lib.nameValuePair "${map}.${key}")) data.maps;
      give = name: value:
        if !lib.isList value then convert name value
        else if lib.elem name dependencies then map (find "pkgs" pkgs) value
        else value;
      attrs = lib.foldl' lib.recursiveUpdate { } (
        lib.mapAttrsToList (name: value: nest name (give name value)) (data.vars // data.lists // inMaps)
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
