{
  pkgs,
  kit,
  runtime,
}:
let
  sdk = kit.lean;
  schemas = ../contract;
  common = {
    inputs = schemas + "/_inputs.fbs";
    outputs = schemas + "/_outputs.fbs";
    params = import (schemas + "/params.nix");
  };
  card =
    params:
    sdk.leanCard (
      common
      // {
        inherit params;
        src = ./card/src;
      }
    );
  api = params: sdk.leanApi (common // { inherit params; });
  changed = common.params // {
    offset = 200;
  };
in
assert (card common.params).drvPath != (card changed).drvPath;
assert (api common.params).drvPath == (api changed).drvPath;
(import ../../nix/contract-check.nix { inherit pkgs; }) {
  name = "lean";
  card = card common.params;
  secondCard = card changed;
  api = api common.params;
  inherit runtime;
}
