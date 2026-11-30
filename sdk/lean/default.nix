{ pkgs }:
let
  deps = import ../../nix/sdk-dependencies.nix { inherit pkgs; };
in
pkgs.callPackage ../../nix/lean-card.nix {
  inherit (deps)
    portCodegen
    cardInterface
    paramValues
    publishApi
    runtime
    ;
}
// {
  inherit (deps.views) dawnView;
  views = deps.views.common;
}
