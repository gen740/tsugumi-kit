{
  perSystem =
    {
      pkgs,
      kit,
      ...
    }:
    {
      checks.leanAbi = pkgs.callPackage ../tests/lean {
        inherit kit;
        runtime = kit.cppRuntime;
      };
    };
}
