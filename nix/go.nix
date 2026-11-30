{
  perSystem =
    {
      pkgs,
      kit,
      ...
    }:
    {
      checks.goAbi = pkgs.callPackage ../tests/go/check.nix {
        inherit kit;
        runtime = kit.cppRuntime;
      };
      checks.goRuntimeMetadata = pkgs.callPackage ../tests/go/runtime-metadata.nix { inherit kit; };
    };
}
