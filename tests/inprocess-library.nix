# Which builds provide lib/card.inprocess.so (docs/sdk-contract.md,
# "In-process library"). The Cards are the contract fixtures, so the SDK
# checks build them anyway.
{ pkgs, kit }:
let
  common = {
    inputs = ./contract/_inputs.fbs;
    outputs = ./contract/_outputs.fbs;
    params = import ./contract/params.nix;
  };
  check =
    name: card: provided:
    pkgs.runCommand "tsugumi-${name}-inprocess-library-check" { } ''
      test -s "${card}/lib/card.so"
      ${
        if provided then
          ''
            test -s "${card}/lib/card.inprocess.so"
            cmp "${card}/lib/card.so" "${card}/lib/card.inprocess.so"
          ''
        else
          ''
            test ! -e "${card}/lib/card.inprocess.so"
            test ! -L "${card}/lib/card.inprocess.so"
          ''
      }
      touch "$out"
    '';
  cpp = args: kit.cpp.cppCard (common // { src = ./card/src; } // args);
in
{
  cppInprocessLibrary = check "cpp" (cpp { }) true;
  cppToolsInprocessLibrary = check "cpp-tools" (cpp { tools = [ pkgs.coreutils ]; }) false;
  rustInprocessLibrary = check "rust" (kit.rust.rustCard (
    common
    // {
      src = ./rust/card;
      buildInputs = [ pkgs.zlib ];
    }
  )) true;
  goInprocessLibrary = check "go" (kit.go.goCard (
    common
    // {
      src = ./go/src;
      buildInputs = [ pkgs.zlib ];
    }
  )) false;
  pythonInprocessLibrary = check "python" (kit.python.pythonCard (common // { src = ./python/src; })) false;
}
