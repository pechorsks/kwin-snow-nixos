{
  description = "Snow: falling snow on the KDE Plasma desktop, as a KWin effect (NixOS fork of joepadmiraal/kwin-snow)";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in
    {
      packages = forAllSystems (pkgs: rec {
        kwin-snow = pkgs.kdePackages.callPackage ./nix/package.nix { };
        default = kwin-snow;
      });

      # The module builds against the system's own pkgs, so the plugin always
      # matches the KWin that loads it, whatever this flake's nixpkgs is.
      nixosModules = {
        kwin-snow = import ./nix/module.nix;
        default = self.nixosModules.kwin-snow;
      };
    };
}
