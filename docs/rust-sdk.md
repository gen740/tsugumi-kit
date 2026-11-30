# Rust Card SDK

The Rust builder takes the Card's Cargo package and the current wiring schemas.

```nix
{ params, inputs }:
let
  pkgs = import <nixpkgs> { };
  sdk = import <tsugumi-kit/sdk/rust> { inherit pkgs; };
  common = {
    inherit params;
    inputs = ./_inputs.fbs;
    outputs = ./_outputs.fbs;
  };
in
{
  run = sdk.rustCard (common // { src = ./src; sourcePrefix = "src"; });
  api = sdk.rustApi common;
  views = sdk.views;
}
```

`rustApi` publishes the generated Rust API and a typed README under
`share/tsugumi/api/`. The run output contains `lib/card.so` and, unless the
Card declares `tools`, `lib/card.inprocess.so`
([in-process library](sdk-contract.md#in-process-library)).

Use a Cargo library package with `crate-type = ["staticlib"]` and
`tsugumi = { path = "tsugumi" }` in `[dependencies]`. The builder places a
generated SDK crate at that path and exposes it as the derivation's `sdk`
attribute for use outside the build. The built-in lock covers the SDK's
dependencies. For other registry dependencies, generate a Cargo lockfile
with the generated SDK in place and pass it as `lock`. The builder then
uses that lockfile for the offline build.
Supply system libraries needed by Cargo dependencies in `buildInputs`.
The builder uses Cargo and rustc's native link requirements when linking
`card.so`.

```rust
use tsugumi::{Failure, FailureKind, Inputs, Output, cancelled, send_value};

fn run(input: Inputs<'_>) -> Result<Output, Failure> {
    if cancelled() {
        return Err(Failure::new(FailureKind::cancelled, "Processing stopped"));
    }
    let value = input.measurement.value();
    send_value(value)?;
    let mut measurement = tsugumi::outputs::Measurement::default();
    measurement.value = value * 2.0;
    Ok(Output { measurement: Some(measurement) })
}

tsugumi::export!(run);
```

The example uses a connected input and a required output named `measurement`
with a `value:double` field. Inputs borrow verified FlatBuffers for the
duration of `run`. A mixed Merge is an enum in `tsugumi::inputs` whose variants
contain the borrowed table selected by the envelope's schema ID. A Collect
port borrows the fixed `Collected` table of opaque envelope items. Outputs
use owned FlatBuffers objects in `Option` fields. Missing required outputs
and invalid output objects produce `output_invalid`.

`tsugumi::PARAMS` is a typed build-time constant. A parameter value change
affects the run build and preserves the generated API when its type is
unchanged.

`tsugumi::view_open(name, mode, flags, width, height)` returns `(Route, ViewSession)`.
`tsugumi::send(&session, bytes)` sends one raw byte slice.
Use `route_register(&session)` and `route_unregister(&route)` to manage
routes. `tsugumi::send_value(value)` opens a panel and supports text, `f64`, `Scalar`, `Markdown`,
`Table`, `Image`, `Points`, `LineChart`, `Plotly`, and `VegaLite` values.
Both functions return `tsugumi::Result<()>`. Local argument and encoding
errors return a `Failure` with kind `invalid_request` before calling the host.
A nonzero host status returns `worker_failed` and includes the transport status.

Pass `0` for default pointer behavior or combine `tsugumi::VIEW_HIDE_CURSOR`,
`tsugumi::VIEW_LOCK_POINTER`, `tsugumi::VIEW_UNDECORATED` and
`tsugumi::VIEW_PLACE` with `|`. `view_open_at(name, mode, flags, width,
height, x, y)` also places a window ([contract](sdk-contract.md)).

The SDK bundles the `line-chart` and `points` HTML views.
Declare the matching views in your Card's `default.nix` with
`views = sdk.views ++ [ ... ];`.
The bundled `markdown` view displays scalar values.
See the [view protocol](sdk-contract.md#display-and-effects).

The SDK frames typed values. `tsugumi::recv(timeout_ms)` returns
`Received::Message { route, session, data }`, `Received::Close { route, session }`,
`Received::Timeout`, or `Received::Cancelled`. A negative timeout waits
without a deadline. A Card-owned thread can send and receive after `run`
returns. Between calls
`cancelled()` returns `true` and `remaining_ms()` returns `0`.

`Failure::new` captures its call site, and `with_cell` adds an optional
notebook cell. Set `sourcePrefix` to the Cargo package directory's path
relative to the Card definition when they differ. For example,
`sourcePrefix = "src"` reports `src/src/lib.rs` for a package in `src/`.

Use `Artifact::dir()` for an Artifact and its writable directory or
`Artifact::upload(source)` to copy a file or directory into a new Artifact.
Both keep the Artifact after its run. `Artifact::dir_with_keep(false)` and
`Artifact::upload_with_keep(source, false)` create one that exists only while
its run runs: later Cards of the same run can open it, and it is removed with
its record when the run ends. To let the person running choose per run, read
keep from a param:

```nix
# params.nix
{ keep_scratch = false; }
```

```rust
let (scratch, directory) = Artifact::dir_with_keep(PARAMS.keep_scratch)?;
```

Call `artifact.open()` during the invocation to get the read-only directory
of any sealed Artifact of the project whose ID the Card knows. Opening fails
with a message naming the ID when it was not kept after its run, was deleted,
or is not in this project. To forward a borrowed Artifact, return
`artifact.unpack()`.
The pinned FlatBuffers backend supports vectors of tables that contain a union.
Its code generator rejects fields declared directly as a vector of unions.

The builder accepts `tools` for runtime executables. See [Runtime tools](../README.md#runtime-tools).

[Card SDK contract](sdk-contract.md) · [Rust template](../templates/rust-number-lines/)
