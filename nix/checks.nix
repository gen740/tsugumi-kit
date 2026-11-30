{
  perSystem =
    {
      config,
      pkgs,
      kit,
      system,
      ...
    }:
    let
      inherit (pkgs) lib;
      pendingSdkChecks = import ./pending-sdk-checks.nix;
      enabled = sdk: !(builtins.elem sdk pendingSdkChecks);
      abiChecks = [
        "cpp"
        "csharp"
        "go"
        "java"
        "js"
        "julia"
        "python"
        "r"
        "ruby"
        "rust"
      ];
      apis = lib.concatMap (sdk: config.checks."${sdk}Abi".apis) (builtins.filter enabled abiChecks);
      # A nixpkgs pin other than the flake's, standing in for a project's pin.
      projectPkgs = import (builtins.fetchTarball {
        url = "https://github.com/NixOS/nixpkgs/archive/c78b9f9c117e3ad7a6c1a161a48dc388693049b0.tar.gz";
        sha256 = "sha256-0RIIMBi/qnDlcr+Xxjb00sXeuvC1mqIdL23Mwhnn6hk=";
      }) { inherit system; };
      projectKit = import ../. { pkgs = projectPkgs; };
      checkTextTemplate =
        name: definitionDir: libraries:
        let
          fixtureEval = import ../tests/card-eval.nix { inherit pkgs; };
          definition = fixtureEval.call definitionDir { };
        in
        assert builtins.elem "text" (map (view: view.name) definition.views);
        pkgs.runCommand "tsugumi-${name}-template-check" { } ''
          for library in ${pkgs.lib.escapeShellArgs libraries}; do
            test -s "${definition.run}/lib/$library"
          done
          for view in ${pkgs.lib.escapeShellArgs (map (view: "${view.blob}") definition.views)}; do
            test -s "$view"
          done
          touch "$out"
        '';
    in
    {
      checks = {
        viewReassembly =
          pkgs.runCommand "tsugumi-view-reassembly-check"
            {
              nativeBuildInputs = [ pkgs.nodejs ];
            }
            ''
              node ${../tests/view-reassembly.mjs} ${../sdk/views/data.js}
              touch "$out"
            '';
        k1Templates =
          let
            fixture = import ../tests/card-eval.nix { inherit pkgs; };
            filter = fixture.call ../templates/filter-counts/filter { };
            temperature = ../templates/temperature-conversion/definitions;
            python = ../templates/python-write-text/definitions;
            convert = fixture.call (temperature + "/convert") { };
            write = fixture.call (python + "/write") { };
          in
          pkgs.runCommand "tsugumi-k1-templates" { } ''
            test -s "${filter.run}/lib/card.so"
            test -s "${convert.run}/lib/card.so"
            test -s "${write.run}/lib/card.so"
            for view in ${lib.escapeShellArgs (map (view: toString view.blob) kit.python.views)}; do
              test -s "$view"
            done
            touch "$out"
          '';
        dawnSdk =
          let
            view = kit.cpp.dawnView {
              name = "dawn-sdk-check";
              src = ../tests/dawn;
              font = { };
              cflags = [
                "-Wall"
                "-Wextra"
                "-Werror"
              ];
            };
          in
          pkgs.runCommand "tsugumi-dawn-sdk-check" { nativeBuildInputs = [ pkgs.nodejs ]; } ''
            node ${../tests/dawn-sdk.mjs} "${view.blob}"
            touch "$out"
          '';
        dawnViewTemplate =
          let
            fixture = import ../tests/card-eval.nix { inherit pkgs; };
            definition = fixture.call ../templates/dawn-view/definitions/color { };
            view = lib.findFirst (view: view.name == "clear") null definition.views;
          in
          assert view.type == "dawn";
          pkgs.runCommand "tsugumi-dawn-view-template-check" { nativeBuildInputs = [ pkgs.wabt ]; } ''
            test -s "${definition.run}/lib/card.so"
            wasm-validate "${view.blob}"
            wasm-objdump -x "${view.blob}" > exports
            grep -Fq -- '-> "memory"' exports
            for export in abi start resize draw message pointer; do
              grep -Fq -- "-> \"tsugumi_view_$export\"" exports
            done
            touch "$out"
          '';
        cppAbi = pkgs.callPackage ./cpp-check.nix { inherit kit; };
      }
      // import ../tests/inprocess-library.nix { inherit pkgs kit; }
      // {
        cppAbiProjectPkgs =
          assert projectKit.cppRuntime.drvPath != kit.cppRuntime.drvPath;
          projectPkgs.callPackage ./cpp-check.nix { kit = projectKit; };
        sdkApi =
          assert import ../tests/param-validation.nix { inherit pkgs; };
          pkgs.runCommand "tsugumi-sdk-api-check" { } ''
            for api in ${lib.escapeShellArgs (map toString apis)}; do
              test ! -e "$api/lib/card.so"
              readme="$api/share/tsugumi/api/README.md"
              test -s "$readme"
              for section in Inputs Outputs Params; do
                grep -Fxq "## $section" "$readme"
              done
            done
            touch "$out"
          '';
      }
      // lib.optionalAttrs (enabled "js") {
        jsAbi = pkgs.callPackage ./js-check.nix { inherit kit; };
        jsWriteNoteTemplate =
          checkTextTemplate "js-write-note" ../templates/js-write-note/definitions/note
            [ "card.so" ];
      }
      // lib.optionalAttrs (enabled "java") {
        javaAbi = pkgs.callPackage ./java-check.nix { inherit kit; };
        javaWriteTextTemplate =
          checkTextTemplate "java-write-text" ../templates/java-write-text/definitions/write
            [
              "card.so"
              "card.jar"
            ];
      }
      // lib.optionalAttrs (enabled "go") {
        goNormalizeTextTemplate =
          checkTextTemplate "go-normalize-text" ../templates/go-normalize-text/definitions/normalize
            [
              "card.so"
              "go-card.so"
            ];
      }
      // lib.optionalAttrs (enabled "rust") {
        rustNumberLinesTemplate =
          checkTextTemplate "rust-number-lines" ../templates/rust-number-lines/definitions/number
            [ "card.so" ];
      };
    };
}
