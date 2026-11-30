# Lean 4 SDK guide

Write a Tsugumi Card in Lean 4 compiled to native code through the Card ABI.
Lean typechecks and verifies proofs at Nix build time (`nix build`), and links
the compiled module into `lib/main.so`.

## Minimal Card

`default.nix`:

```nix
{ params, inputs }:
let
  pkgs = import <nixpkgs> { };
  sdk = import <tsugumi-kit/sdk/lean> { inherit pkgs; };
  common = {
    inherit params inputs;
    outputs = ./_outputs.fbs;
  };
in
{
  run = sdk.leanCard (common // { src = ./src; });
  api = sdk.leanApi common;
  views = sdk.views;
}
```

`src/Main.lean`:

```lean
import Tsugumi.Runtime
import Tsugumi.Params

open Tsugumi

def run (ports : Lean.Json) : IO Lean.Json := do
  let x ← requireInput Int ports "x"
  pure (Lean.Json.mkObj [
    ("result", Lean.toJson (x + params.offset))
  ])
```

## Options

`sdk.leanCard` accepts:

- `src`: directory containing `.lean` modules (by default compiled from `src/` if present).
- `entry ? "Main"`: module exporting `def run (ports : Lean.Json) : IO Lean.Json`.
- `sourcePrefix ? "src"`: relative directory inside `src`.
- `allowSorry ? false`: fail the build if any module emits `declaration uses 'sorry'`.
- `extraLeanFlags ? [ ]`: extra flags passed to `lean`.
- `tools ? [ ]`: Nix packages placed on `PATH` for subprocess calls.

## Runtime API (`Tsugumi.Runtime`)

- **Inputs and parameters**: `Tsugumi.requireInput`, `Tsugumi.optionalInput`, and generated `Tsugumi.params`.
- **Artifacts**: `Artifact.dir`, `Artifact.upload`, `Artifact.openPath`.
- **Display and views**: `displayText`, `displayMarkdown`, `displayTable`, `displayImage`, `viewOpen`, `viewClose`, `routeRegister`, `routeUnregister`, `send`, `recv`.
- **Cancellation and deadlines**: `cancelled`, `remainingMs`.
- **Structured failure**: `Tsugumi.fail kind message`.
