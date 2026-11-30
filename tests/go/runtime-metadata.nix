# The Go payload embeds the Go runtime, which a process can hold only once.
# A native export reads that property from the package's runtime metadata.
{
  pkgs,
  kit,
}:
let
  schemas = ../contract;
  card = kit.go.goCard {
    inputs = schemas + "/_inputs.fbs";
    outputs = schemas + "/_outputs.fbs";
    params = import (schemas + "/params.nix");
    src = ./src;
    buildInputs = [ pkgs.zlib ];
  };
in
pkgs.runCommand "tsugumi-go-runtime-metadata-check" { nativeBuildInputs = [ pkgs.jq ]; } ''
  metadata="${card}/share/tsugumi/runtime.json"
  jq -e '.runtimes == [] and .singleInstanceRuntimes == [{name: "go", library: "lib/go-card.so"}]' "$metadata"
  test -s "${card}/$(jq -r '.singleInstanceRuntimes[0].library' "$metadata")"
  touch "$out"
''
