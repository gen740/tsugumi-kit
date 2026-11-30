# Provide lib/card.inprocess.so beside lib/card.so. Its presence states that
# the Card's library may be loaded into one process together with other Cards'
# in-process libraries (docs/sdk-contract.md, "In-process library"). Only the
# SDKs whose libraries are sound in a shared process call this. A Card with
# tools sets PATH for the whole process as its library loads, so it never gets
# one.
{ lib }:
tools:
lib.optionalString (tools == [ ]) ''
  ln -s card.so "$out/lib/card.inprocess.so"
''
