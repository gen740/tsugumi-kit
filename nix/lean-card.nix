{
  lib,
  stdenv,
  runCommand,
  runCommandCC,
  flatbuffers,
  lean4,
  nlohmann_json,
  cppcodec,
  python3,
  runtime,
  portCodegen,
  cardInterface,
  paramValues,
  publishApi,
}:
let
  legacyHeaders = lib.fileset.toSource {
    root = ../sdk;
    fileset = ../sdk/display.hh;
  };
  inherit (stdenv.hostPlatform) isDarwin;
  leanLibDir = "${lean4}/lib/lean";
  generate =
    {
      inputs,
      outputs,
      params ? { },
    }:
    let
      interface = cardInterface { inherit inputs outputs params; };
    in
    runCommand "tsugumi-lean-card-glue"
      {
        nativeBuildInputs = [
          flatbuffers
          (python3.withPackages (_: [ portCodegen ]))
        ];
      }
      ''
        python3 ${../sdk/lean/generate.py} ${../sdk/cpp} ${../sdk/lean/Runtime.lean} \
          ${lib.escapeShellArg "${interface}"} "$out" \
          ${flatbuffers.src}/reflection/reflection.fbs
      '';
  leanCard =
    {
      src,
      inputs,
      outputs,
      params ? { },
      entry ? "Main",
      entryFn ? "run",
      sourcePrefix ? "src",
      allowSorry ? false,
      extraLeanFlags ? [ ],
      tools ? [ ],
    }:
    assert lib.assertMsg (
      sourcePrefix == ""
      || lib.all (part: part != "" && part != "." && part != "..") (lib.splitString "/" sourcePrefix)
    ) "leanCard: sourcePrefix must be a relative directory inside the Card definition";
    let
      generated = generate { inherit inputs outputs params; };
    in
    runCommandCC "tsugumi-lean-card"
      {
        passthru = { inherit generated; };
        nativeBuildInputs = [
          lean4
          (python3.withPackages (_: [ portCodegen ]))
        ];
        buildInputs = [
          flatbuffers
          nlohmann_json
          cppcodec
          lean4
        ];
      }
      ''
                mkdir -p "$out/lib" lean-src/Tsugumi lean-build
                src=${lib.escapeShellArg "${src}"}
                if [ -n ${lib.escapeShellArg sourcePrefix} ] && [ -d "$src/${sourcePrefix}" ]; then
                  cp -R "$src/${sourcePrefix}/." lean-src/
                else
                  cp -R "$src/." lean-src/
                fi
                chmod -R u+w lean-src

                cp ${../sdk/lean/Runtime.lean} lean-src/Tsugumi/Runtime.lean
                python3 ${../sdk/lean/generate.py} --params "${paramValues params}" \
                  lean-src/Tsugumi/Params.lean

                cat > lean-src/Tsugumi/Entry.lean <<'EOF'
        import Tsugumi.Runtime
        import Tsugumi.Params
        import ${entry}

        @[export tsugumi_lean_run]
        def tsugumiLeanRun (inputJson : String) : IO String := do
          let parsed := Lean.Json.parse inputJson
          let ports ← match parsed with
            | .error err => return (Lean.Json.mkObj [("failure", Lean.Json.mkObj [
                ("kind", Lean.Json.str "input_invalid"),
                ("message", Lean.Json.str err)
              ])]).compress
            | .ok root =>
              match root.getObjVal? "ports" with
              | .ok p => pure p
              | .error err => return (Lean.Json.mkObj [("failure", Lean.Json.mkObj [
                  ("kind", Lean.Json.str "input_invalid"),
                  ("message", Lean.Json.str err)
                ])]).compress
          try
            let out ← ${entryFn} ports
            pure (Lean.Json.mkObj [("output", out)]).compress
          catch err =>
            let msg := toString err
            let pfx := "__TSUGUMI_FAILURE__:"
            if msg.startsWith pfx then
              let body := msg.drop pfx.length
              pure s!"\{\"failure\":{body}}"
            else
              pure (Lean.Json.mkObj [("failure", Lean.Json.mkObj [
                ("kind", Lean.Json.str "worker_failed"),
                ("message", Lean.Json.str msg)
              ])]).compress
        EOF

                python3 ${../sdk/lean/build.py} "${lean4}/bin/lean" "${lean4}/bin/leanc" \
                  lean-src lean-build ${if allowSorry then "1" else "0"} \
                  ${lib.escapeShellArgs extraLeanFlags}

                mapfile -t lean_objects < lean-build/objects.txt

                ${
                  if isDarwin then
                    ''
                      link=(-Wl,-exported_symbol,_tsugumi_main -Wl,-undefined,error)
                    ''
                  else
                    ''
                      printf '{ global: tsugumi_main; local: *; };\n' > "$TMPDIR/exports"
                      link=(-Wl,--version-script,"$TMPDIR/exports" -Wl,-z,defs)
                    ''
                }
                ${import ./prepare-tools.nix { inherit lib; } tools}
                $CXX -std=c++2c -O2 -DNDEBUG -fPIC -fvisibility=hidden -fvisibility-inlines-hidden \
                  -Wall -Wextra -Werror -Wformat=2 -Wimplicit-fallthrough \
                  -I"${lean4}/include" -I"${generated}/include" -I"${runtime}/include" \
                  -I"${../sdk/cpp/src}" -I"${../sdk/lean}" -I"${legacyHeaders}" \
                  -shared "''${toolPathObject[@]}" "''${link[@]}" \
                  ${../sdk/lean/bridge.cc} "${generated}/src/card_adapter.cc" \
                  "''${lean_objects[@]}" "${runtime}/lib/libtsugumi_abi.a" \
                  -L"${leanLibDir}" -Wl,-rpath,"${leanLibDir}" \
                  -lleanshared -lInit_shared -pthread -o "$out/lib/main.so"
      '';
  leanApi =
    args:
    let
      generated = generate args;
    in
    publishApi "lean" ''
      cp "${generated}/api/README.md" "${generated}/api/card.lean" "$api/"
      find "${generated}/api" -maxdepth 1 -name '*.fbs' -exec cp {} "$api/" \;
    '';
in
{
  inherit leanCard leanApi;
}
