import Lean.Data.Json

namespace Tsugumi

@[extern "tsugumi_lean_b64_encode"]
opaque base64Encode (bytes : @& ByteArray) : String

@[extern "tsugumi_lean_b64_decode"]
opaque base64Decode (s : @& String) : Except String ByteArray

structure Artifact where
  id : ByteArray
  deriving BEq

instance : Lean.ToJson Artifact where
  toJson a := Lean.Json.mkObj [("$artifact", Lean.Json.str (base64Encode a.id))]

instance : Lean.FromJson Artifact where
  fromJson? j := do
    let s ← j.getObjValAs? String "$artifact"
    let bytes ← base64Decode s
    if bytes.size != 16 then
      throw s!"Artifact id must be 16 bytes, got {bytes.size}"
    pure { id := bytes }

@[extern "tsugumi_lean_artifact_dir"]
private opaque artifactDirRaw (keep : UInt8) : IO (ByteArray × String)

@[extern "tsugumi_lean_artifact_upload"]
private opaque artifactUploadRaw (path : @& String) (keep : UInt8) : IO ByteArray

@[extern "tsugumi_lean_artifact_open"]
private opaque artifactOpenRaw (id : @& ByteArray) : IO String

namespace Artifact

def dir (keep : Bool := true) : IO (Artifact × System.FilePath) := do
  let (id, path) ← artifactDirRaw (if keep then 1 else 0)
  pure ({ id := id }, System.FilePath.mk path)

def upload (path : System.FilePath) (keep : Bool := true) : IO Artifact := do
  let id ← artifactUploadRaw path.toString (if keep then 1 else 0)
  pure { id := id }

def openPath (a : Artifact) : IO System.FilePath := do
  let path ← artifactOpenRaw a.id
  pure (System.FilePath.mk path)

end Artifact

@[extern "tsugumi_lean_cancelled"]
opaque cancelled : IO Bool

@[extern "tsugumi_lean_remaining_ms"]
opaque remainingMs : IO Int

@[extern "tsugumi_lean_emit_display"]
private opaque emitDisplayRaw (kind : @& String) (payloadJson : @& String) : IO UInt64

def displayText (text : String) : IO UInt64 :=
  emitDisplayRaw "text" (Lean.Json.str text).compress

def displayMarkdown (text : String) : IO UInt64 :=
  emitDisplayRaw "markdown" (Lean.Json.str text).compress

def displayTable (columns : Array String) (rows : Array (Array String)) : IO UInt64 :=
  let payload := Lean.Json.mkObj [
    ("columns", Lean.toJson columns),
    ("rows", Lean.toJson rows)
  ]
  emitDisplayRaw "table" payload.compress

def displayImage (mediaType : String) (bytes : ByteArray) (alt : String := "") : IO UInt64 :=
  let payload := Lean.Json.mkObj [
    ("media_type", Lean.Json.str mediaType),
    ("bytes", Lean.toJson (bytes.toList.map (·.toNat))),
    ("alt", Lean.Json.str alt)
  ]
  emitDisplayRaw "image" payload.compress

def viewPanel : UInt32 := 0
def viewWindow : UInt32 := 1
def viewFullscreen : UInt32 := 2

def viewHideCursor : UInt32 := 1
def viewLockPointer : UInt32 := 2
def viewUndecorated : UInt32 := 4
def viewPlace : UInt32 := 8

structure ViewOpened where
  route : ByteArray
  session : ByteArray
  deriving BEq

inductive ViewEventKind
  | message
  | close
  | timeout
  | cancelled
  deriving BEq, Repr

structure ViewEvent where
  kind : ViewEventKind
  route : Option ByteArray
  session : Option ByteArray
  data : ByteArray
  deriving BEq

@[extern "tsugumi_lean_view_open"]
private opaque viewOpenRaw (view : @& String) (mode flags width height : UInt32)
    (x y : Float) : IO (ByteArray × ByteArray)

@[extern "tsugumi_lean_view_close"]
opaque viewClose (session : @& ByteArray) : IO Unit

@[extern "tsugumi_lean_route_register"]
opaque routeRegister (session : @& ByteArray) : IO ByteArray

@[extern "tsugumi_lean_route_unregister"]
opaque routeUnregister (route : @& ByteArray) : IO Unit

@[extern "tsugumi_lean_view_send"]
opaque send (session : @& ByteArray) (data : @& ByteArray) : IO UInt64

@[extern "tsugumi_lean_view_recv"]
private opaque viewRecvRaw (timeoutMs : Int64) : IO (UInt8 × ByteArray × ByteArray × ByteArray)

def viewOpen (view : String) (mode : UInt32 := viewPanel) (flags : UInt32 := 0)
    (width : UInt32 := 0) (height : UInt32 := 0) (x : Float := 0.0) (y : Float := 0.0) :
    IO ViewOpened := do
  let (route, session) ← viewOpenRaw view mode flags width height x y
  pure { route := route, session := session }

def recv (timeoutMs : Int := -1) : IO ViewEvent := do
  let (tag, route, session, data) ← viewRecvRaw (Int64.ofInt timeoutMs)
  match tag with
  | 0 => pure { kind := .message, route := some route, session := some session, data := data }
  | 1 => pure { kind := .close, route := some route, session := some session, data := data }
  | 2 => pure { kind := .timeout, route := none, session := none, data := ByteArray.empty }
  | _ => pure { kind := .cancelled, route := none, session := none, data := ByteArray.empty }

def fail {α : Type} (kind message : String) : IO α :=
  let payload := Lean.Json.mkObj [
    ("kind", Lean.Json.str kind),
    ("message", Lean.Json.str message)
  ]
  throw (IO.userError s!"__TSUGUMI_FAILURE__:{payload.compress}")

def requireInput (α : Type) [Lean.FromJson α] (ports : Lean.Json) (name : String) : IO α := do
  match ports.getObjVal? name with
  | .error _ => fail "input_missing" s!"Missing input port: {name}"
  | .ok v =>
    match Lean.fromJson? v with
    | .error err => fail "input_invalid" s!"Invalid input port {name}: {err}"
    | .ok a => pure a

def optionalInput (α : Type) [Lean.FromJson α] (ports : Lean.Json) (name : String) : IO (Option α) := do
  match ports.getObjVal? name with
  | .error _ => pure none
  | .ok .null => pure none
  | .ok v =>
    match Lean.fromJson? v with
    | .error err => fail "input_invalid" s!"Invalid input port {name}: {err}"
    | .ok a => pure (some a)

end Tsugumi
