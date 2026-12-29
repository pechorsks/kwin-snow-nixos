{
  config,
  lib,
  pkgs,
  ...
}:

let
  cfg = config.services.kwin-snow;
in
{
  options.services.kwin-snow = {
    enable = lib.mkEnableOption "the Snow KWin effect, falling snow on the Plasma desktop";

    package = lib.mkOption {
      type = lib.types.package;
      default = pkgs.kdePackages.callPackage ./package.nix { };
      defaultText = lib.literalExpression "pkgs.kdePackages.callPackage ./package.nix { }";
      description = "The Snow effect to install, built against the KWin this system runs.";
    };
  };

  config = lib.mkIf cfg.enable {
    # Plasma puts the system profile's lib/qt-6/plugins on QT_PLUGIN_PATH, which
    # is where KWin and System Settings find the effect and its settings page.
    environment.systemPackages = [ cfg.package ];
  };
}
