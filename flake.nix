{
  description = "Akuma Tenshi (.AKUTEN): a language for documents, configs and packages";

  inputs.nixpkgs.url = "github:nixos/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      each = f: nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" "x86_64-darwin" "aarch64-darwin" ]
        (system: f nixpkgs.legacyPackages.${system});
    in
    {
      # akuma.lib pkgs: { read, mkPackage }
      lib = import ./nix/lib.nix;
      packages = each (pkgs: { default = import ./default.nix { inherit pkgs; }; });
      checks = each (pkgs: import ./tests/nix.nix pkgs);
    };
}
