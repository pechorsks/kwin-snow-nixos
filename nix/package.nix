{
  lib,
  stdenv,
  cmake,
  ninja,
  pkg-config,
  extra-cmake-modules,
  kcmutils,
  kconfig,
  kconfigwidgets,
  kcoreaddons,
  ki18n,
  kwin,
  kwindowsystem,
  qtbase,
  qtdeclarative,
  libdrm,
  libepoxy,
  vulkan-headers,
  vulkan-loader,
  wayland,
}:

stdenv.mkDerivation {
  pname = "kwin-snow";
  version = "0.2.0-nixos";

  # Only what the build reads, so editing the docs does not rebuild the effect.
  src = lib.fileset.toSource {
    root = ./..;
    fileset = lib.fileset.unions [
      ../CMakeLists.txt
      ../LICENSE
      ../src
    ];
  };

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    extra-cmake-modules
  ];

  buildInputs = [
    kcmutils
    kconfig
    kconfigwidgets
    kcoreaddons
    ki18n
    kwin
    kwindowsystem
    qtbase
    qtdeclarative
    # KWin's CMake config requires these.
    libdrm
    libepoxy
    vulkan-headers
    vulkan-loader
    wayland
  ];

  # A plugin, loaded by KWin and System Settings, which are wrapped already.
  dontWrapQtApps = true;

  cmakeFlags = [
    (lib.cmakeBool "BUILD_TESTING" false)
    # Where Plasma on NixOS looks: each profile's lib/qt-6/plugins is on QT_PLUGIN_PATH.
    (lib.cmakeFeature "SNOW_QT_PLUGIN_DIR" "${placeholder "out"}/${qtbase.qtPluginPrefix}")
  ];

  meta = {
    description = "KWin effect that renders falling snow and piles it on windows";
    homepage = "https://github.com/joepadmiraal/kwin-snow";
    license = lib.licenses.gpl2Plus;
    platforms = lib.platforms.linux;
  };
}
