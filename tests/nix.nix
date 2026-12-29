# Run by nix flake check
pkgs:
let
  akuten = import ../nix/lib.nix pkgs;
  config = akuten.read { file = ../examples/config/config.AKUTEN; schema = ../examples/config/schema.AKUTEN; };
  generated = akuten.read { file = pkgs.writeText "generated.AKUTEN" "!:=a=1=:!"; };
  conditions = akuten.read {
    file = pkgs.writeText "conditions.AKUTEN" "!:? $USER == \"puppy\"\n!:=who=me=:!\n?:!";
    env.USER = "puppy";
  };
  included = akuten.read { file = ./cases/include.AKUTEN; };
in
assert config.options."bar.height" == 28;
assert config.options."bar.opacity" == 0.9;
assert (builtins.head config.blocks.apps.entries).value == "run kitty";
assert generated.vars.a == "1";
assert conditions.vars.who == "me";
assert included.vars.inner == "from inner";
{
  akuma = akuten.mkPackage ../package.AKUTEN;
  hello = akuten.mkPackage ../examples/package/package.AKUTEN;
}
