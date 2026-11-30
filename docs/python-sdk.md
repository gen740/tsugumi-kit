# Python SDK

Import `<tsugumi-kit/sdk/python> { inherit pkgs; }` in the Card definition.
Call `sdk.pythonCard` with the evaluated `params`, schema paths `inputs`
and `outputs`, and a `src` directory containing `main.py`. Use those same
schema paths and params with `sdk.pythonApi` for the generated type stubs.
Pass optional Python dependencies with `packages = ps: [ ps.numpy ];`.
See the shared [Card SDK contract](sdk-contract.md) for the definition.

Each built Card contains its source, SDK modules, generated bindings, and
Python site-packages. The Card loads these files relative to its own library.
The package's `share/tsugumi/runtime.json` declares the CPython runtime root
for native export.

The SDK does not provide `lib/card.inprocess.so` yet, so a Python Card cannot
be part of a fast native export. Cards loaded into one process would share
CPython's `sys.modules`, and two Cards that need different versions of the
same package would silently get whichever was imported first. How to handle
that is undecided ([in-process library](sdk-contract.md#in-process-library)).

```python
from card import Input, Output, params
from results.Number import NumberT


def run(input: Input) -> Output:
    sample = input.require("sample")
    return Output(result=NumberT(value=sample.value + params.offset))
```

The SDK uses FlatBuffers object types for schema tables. Their fields and
constructor keywords keep the schema's names: `total_revenue:ulong` is
`SummaryT(total_revenue=...)` and `value.total_revenue`, and a union field
`choice` has its tag in `choice_type`. For a Merge with
multiple candidates, narrow the generated union with `isinstance`.
A Collect port decodes to a `CollectedT` whose items contain schema IDs,
and payload bytes. Output properties default to `None`.
Populate every `(required)` output. The generated `params` is a frozen
`Params` instance with typed scalar fields and tuples for list values.
Python uses the pinned flatc generator, which supports single union fields
and vectors of tables. For a vector of union values, put the union in a
table and use a vector of that table.

An exception that ends `run` becomes the Card's failure: its type and
message, with the line in `src/`. The full traceback goes to the Card's
stderr, which is its log, followed by the `stdout` and `stderr` an
exception carries, such as `subprocess.CalledProcessError` from
`subprocess.run(..., capture_output=True, check=True)`. A command run
without capturing writes to the same log directly.

## Artifacts

```python
from card import Artifact

artifact, directory = Artifact.dir()
(directory / "report.txt").write_text("complete\n")
result = Output(report=artifact)
```

Use `Artifact.upload(path)` to copy a file or directory into a new
Artifact. `artifact.open()` returns the read-only `pathlib.Path` of any
sealed Artifact of the project whose ID the Card knows, such as one in an
input. To forward the same ID, return the Artifact in
an output.

`Artifact.dir(keep=True)` and `Artifact.upload(path, keep=True)` keep the
Artifact after its run by default. With `keep=False` it exists only while
its run runs: later Cards of the same run can open it, and it is removed
with its record when the run ends. Opening it after that raises an error
saying the Artifact is not available. To let the person running choose,
read keep from a parameter:

```nix
# params.nix
{
  keep_scratch = false;
}
```

```python
scratch, directory = Artifact.dir(keep=params.keep_scratch)
```

## Display

Return `views = sdk.views;` to declare the bundled HTML views.
Use `tsugumi.display.send(value)` to open a bundled view as a panel.
To send to an existing session, use `display.send(session, value)` for
an SDK-framed typed value or `display.send(session, bytes)` for raw data.
The SDK also exposes
the bundled value classes from `tsugumi`, including `LineChart`,
`LineSeries`, `Points` and `Plotly`.

```python
from tsugumi import display

opened = display.view_open(
    "controls", display.ViewMode.WINDOW,
    display.ViewFlags.HIDE_CURSOR | display.ViewFlags.LOCK_POINTER, 640, 480,
)
display.send(opened.session, b"ready")
event = display.recv(500)
```

Combine `ViewFlags.HIDE_CURSOR`, `ViewFlags.LOCK_POINTER`, `ViewFlags.UNDECORATED` and `ViewFlags.PLACE` with `|`. With `PLACE`, the `x` and `y` arguments place a window ([contract](sdk-contract.md)).
The default is `ViewFlags.NONE`.

`view_open` returns the opener route and session. Use `route_register(session)`
to create a route for an existing session and `route_unregister(route)` to
release it. `recv` returns a `ViewEvent` with `kind`, `route`, `session` and
`data`. Message and close events carry the 16-byte IDs and `bytes` data.
Close has empty data. Timeout and cancellation have `None` in those fields.
Display effects remain available to Python threads after `run` returns.
Use `tsugumi.cancelled()` and `tsugumi.remaining_ms()` inside the call.
Raise `tsugumi.Failure("output_invalid", message)` to return a typed failure.
