{ pkgs ? import <nixpkgs> { } }:
(import ../../nix/lib.nix pkgs).mkPackage ./package.AKUTEN
