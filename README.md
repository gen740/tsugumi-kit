# tsugumi-kit

The default SDKs and example templates for [Tsugumi](https://github.com/gen740/Tsugumi).

Tsugumi's core knows no programming language. A Card reaches the core only
through the **Card ABI**: a `lib/card.so` that exports `tsugumi_main`, built by a
Nix entry point that the Card's `default.nix` calls. Everything language-specific
lives in an SDK, and any SDK that implements the Card ABI can be used, including
one you write yourself.

## Terms

| Term | Meaning |
| --- | --- |
| **Card ABI** | The contract between Tsugumi's core and an SDK. `tsugumi_main` receives borrowed input spans and returns a `CardResult` FlatBuffer in host-allocated storage. The host effects table provides allocation and other services. |
| **_language_ SDK** (C++ SDK, Python SDK, …) | One swappable part for one language: the Nix builder that turns a Card's source and schemas into `lib/card.so`, the code generator for the typed entry (`card.hh` and `tsugumi_main`), the runtime library (`card::display::send`, `cancelled()`, `remaining_ms()`, an embedded interpreter where needed) and its documentation. |
| **tsugumi-kit** | This repository: the default SDKs and the example templates. |

"SDK" always means one language's part. It never refers to this repository as a
whole or to Tsugumi's worker, which belongs to the core.

## Layout

| Path | Contents |
| --- | --- |
| [C++ SDK guide](docs/cpp-sdk.md) | Write a typed Card, display results and work with files in the worker. |
| [C# SDK guide](docs/csharp-sdk.md) | Build a typed C# Card with the .NET runtime. |
| [Python SDK guide](docs/python-sdk.md) | Write a typed CPython Card for the Card ABI. |
| [Go SDK guide](docs/go-sdk.md) | Build a Go Card with generated types and offline module dependencies. |
| [Rust SDK guide](docs/rust-sdk.md) | Build a Rust Card with verified borrowed inputs and owned outputs. |
| [Julia SDK guide](docs/julia-sdk.md) | Write a Julia Card with generated port documentation and an embedded Julia runtime. |
| [R SDK guide](docs/r-sdk.md) | Write an R Card with named-list ports and an embedded R runtime. |
| [Ruby SDK guide](docs/ruby-sdk.md) | Write a Ruby Card with generated RBS signatures and locked gems. |
| [Java SDK guide](docs/java-sdk.md) | Build a typed Java Card with an embedded JVM. |
| [JavaScript SDK guide](docs/js-sdk.md) | Write an async Node.js Card with generated TypeScript bindings and npm dependencies for the Card ABI. |
| [Template guide](docs/templates.md) | Template format, Git import and the host and project stores. |
| [Example templates](templates/README.md) | A [CSV filter](templates/filter-counts/) and a [two-Card temperature conversion](templates/temperature-conversion/). |
| `abi/` | Vendored Card ABI header and FlatBuffers schemas. |
| `sdk/cpp/` | C++ Card code generator, adapter and static runtime. |
| `default.nix` | The SDK set for a given nixpkgs: `import ./. { inherit pkgs; }`. |
| `nix/` | Flake outputs, including the C++ Card builder and runtime package. |
| `tests/` | Example Card, fake host and SDK checks. |

## Entry

A Card imports its language SDK through the project's locked `nixPath`,
for example `import <tsugumi-kit/sdk/cpp> { inherit pkgs; }`. The SDK uses
the nixpkgs instance chosen by the Card. The root `default.nix` groups the
SDKs by language for callers that want the full set. The flake provides
development and verification outputs. [Card SDK contract](docs/sdk-contract.md)

## Runtime tools

Each Card builder accepts `tools`, a list of nixpkgs packages whose executable
files are installed into the Card's `bin` directory. For example:

```nix
{ params, inputs }:
let
  pkgs = import <nixpkgs> { };
  sdk = import <tsugumi-kit/sdk/cpp> { inherit pkgs; };
  common = {
    inherit params;
    inputs = ./_inputs.fbs;
    outputs = ./_outputs.fbs;
  };
in
{
  run = sdk.cppCard (common // { src = ./src; tools = [ pkgs.coreutils ]; });
  api = sdk.cppApi common;
  views = sdk.views;
}
```

The worker starts with `PATH` unset. When `tools` is nonempty, the SDK sets
`PATH` to the absolute path of the Card package's `bin` directory as
`lib/card.so` loads. An empty `tools` list leaves `PATH` unset. Because
`PATH` is process-wide, a Card with tools gets no `lib/card.inprocess.so`
([in-process library](docs/sdk-contract.md#in-process-library)).
If two packages provide the same command, the first package in `tools` wins.
Start commands directly with their argument arrays. To use shell syntax,
declare a shell package and invoke its executable
explicitly, for example `bash -c …`.

## Views

Each language entry point exposes its `views` list.
Every SDK bundles `text`, `markdown`, `table`, `image`, `line-chart`, and `points`
HTML views. The Python SDK also bundles `plotly`.

Declare `views = sdk.views ++ [ ... ];` alongside `run` in your Card's
`default.nix`. A view entry has a `name`, a `type` of `"html"` or
`"dawn"`, and a `blob` pointing to a single self-contained HTML file or
Wasm binary, respectively. The ABI's display effects exchange opaque bytes
with a named view during or between calls. The core does not check the
name; the UI matches it against the Card's declared views and shows an
error for an unknown name. Display messages are live
and do not enter history. See the [view protocol](docs/sdk-contract.md#display-and-effects).

## Status

The guides and examples target **the Card ABI (unreleased)**. The upstream decisions cover the
[core and SDK boundary](https://github.com/gen740/Tsugumi/blob/1610f0f934edbcc627babcfb6df59829e62d7c51/docs/CoreAndSDK.md),
[Card ABI](https://github.com/gen740/Tsugumi/blob/1610f0f934edbcc627babcfb6df59829e62d7c51/docs/CardABI.md)
and [sandbox contract](https://github.com/gen740/Tsugumi/blob/1610f0f934edbcc627babcfb6df59829e62d7c51/docs/SandboxContract.md).

Nothing here is stable before Tsugumi v1.0.0.
