import Tsugumi.Runtime
import Tsugumi.Params

open Tsugumi

private def assertTrue (ok : Bool) (msg : String) : IO Unit := do
  if !ok then throw (IO.userError s!"assertion failed: {msg}")

private def readUInt16LE (b : ByteArray) (off : Nat) : UInt16 :=
  (b.get! off).toUInt16 ||| ((b.get! (off + 1)).toUInt16 <<< 8)

private def readInt32LE (b : ByteArray) (off : Nat) : Int :=
  let u : UInt32 :=
    (b.get! off).toUInt32 |||
    ((b.get! (off + 1)).toUInt32 <<< 8) |||
    ((b.get! (off + 2)).toUInt32 <<< 16) |||
    ((b.get! (off + 3)).toUInt32 <<< 24)
  if u >= ((1 : UInt32) <<< 31) then Int.ofNat u.toNat - (1 <<< 32) else Int.ofNat u.toNat

private def expectedId (first : UInt8) : ByteArray :=
  Id.run do
    let mut arr := ByteArray.empty
    for i in [0:16] do
      arr := arr.push (if i == 0 then first else 0)
    return arr

def run (ports : Lean.Json) : IO Lean.Json := do
  let arrival ← requireInput Lean.Json ports "arrival"
  let item ← IO.ofExcept (arrival.getObjVal? "value")
  let known : Artifact ← IO.ofExcept (do
    let f ← item.getObjVal? "file"
    Lean.fromJson? f)
  let direct : Artifact ← requireInput Artifact ports "direct"
  let knownPath ← Artifact.openPath known
  let directPath ← Artifact.openPath direct
  assertTrue (← knownPath.isDir) "known artifact is a directory"
  assertTrue (directPath == knownPath) "direct matches known artifact"

  let batch ← requireInput Lean.Json ports "batch"
  let items ← IO.ofExcept (batch.getObjValAs? (Array Lean.Json) "items")
  assertTrue (items.size == 1) "batch items size"
  let envelope := items[0]!
  let schemaStr ← IO.ofExcept (envelope.getObjValAs? String "schema")
  let expectedSchema := String.ofList (List.replicate 64 '4')
  assertTrue (schemaStr == expectedSchema) "batch schema"
  let b64 ← IO.ofExcept (envelope.getObjValAs? String "bytes")
  let rawBytes ← IO.ofExcept (base64Decode b64)
  let tableOff := (readInt32LE rawBytes 0).toNat
  let vtableRel := (readInt32LE rawBytes tableOff).toNat
  let vtableOff := tableOff - vtableRel
  let fieldOff := (readUInt16LE rawBytes (vtableOff + 4)).toNat
  let val := readInt32LE rawBytes (tableOff + fieldOff)
  assertTrue (val == 4) "batch flatbuffer value == 4"

  assertTrue (params.offset == 100 || params.offset == 200) "params.offset"
  assertTrue params.flag "params.flag"
  assertTrue (params.ratio == 1.0) "params.ratio"
  assertTrue (params.labels[0]! == "日本語") "params.labels[0]"

  assertTrue (!(← cancelled)) "not cancelled"
  assertTrue ((← remainingMs) == 500) "remainingMs == 500"

  let number : Int := match item.getObjValAs? Int "value" with
    | .ok n => n
    | .error _ => 20
  if number < 0 then
    return Lean.Json.mkObj []

  let (artifact, directory) ← Artifact.dir (keep := true)
  let file := directory / "value.txt"
  IO.FS.writeFile file "test"
  let uploaded ← Artifact.upload file (keep := true)
  let (choice, _) ← Artifact.dir (keep := false)

  let view ← viewOpen "listing" viewWindow (viewHideCursor ||| viewLockPointer) 640 480
  let route ← routeRegister view.session
  assertTrue (view.route == expectedId 0x22 && view.session == expectedId 0x11) "view ids"
  assertTrue (route == expectedId 0x33) "route id"

  let ev1 ← recv
  assertTrue (ev1 == { kind := .message, route := some route, session := some view.session, data := ByteArray.mk #[42] }) "recv message"
  let ev2 ← recv 0
  assertTrue (ev2 == { kind := .timeout, route := none, session := none, data := ByteArray.empty }) "recv timeout"
  let ev3 ← recv 1
  assertTrue (ev3 == { kind := .cancelled, route := none, session := none, data := ByteArray.empty }) "recv cancelled"

  routeUnregister route
  let _ ← send view.session (ByteArray.mk #[42])
  let _ ← send view.session (ByteArray.mk (Array.replicate (1 <<< 24) 42))
  let mut oversizedFailed := false
  try
    let _ ← send view.session (ByteArray.mk (Array.replicate ((1 <<< 24) + 5) 42))
  catch _ =>
    oversizedFailed := true
  assertTrue oversizedFailed "oversized send fails"

  viewClose view.session
  let mut closedFailed := false
  try
    let _ ← routeRegister view.session
  catch _ =>
    closedFailed := true
  assertTrue closedFailed "routeRegister after close fails"

  let evClose ← recv
  assertTrue (evClose == { kind := .close, route := some view.route, session := some view.session, data := ByteArray.empty }) "recv close"

  let _ ← IO.asTask do
    let ev ← recv
    if ev.kind == .message then
      let bg ← viewOpen "background"
      let _ ← send bg.session ev.data

  return Lean.Json.mkObj [
    ("listing", Lean.Json.mkObj [
      ("nested", Lean.Json.mkObj [("file", Lean.toJson artifact)]),
      ("files", Lean.toJson #[uploaded, known]),
      ("choice", Lean.Json.mkObj [("type", Lean.Json.str "File"), ("value", Lean.toJson choice)]),
      ("value", Lean.toJson (params.offset + number))
    ])
  ]
