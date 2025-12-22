{
  description = "simple c development environment";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { nixpkgs, ... }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" "x86_64-darwin" "aarch64-darwin" ];
      forAllSystems = nixpkgs.lib.genAttrs systems;
    in
    {
      devShells = forAllSystems (system:
        let
          pkgs = import nixpkgs { inherit system; };
          isDarwin = pkgs.stdenv.isDarwin;
          isLinux = pkgs.stdenv.isLinux;

          ffmpeg-static = pkgs.ffmpeg-full.overrideAttrs (old: {
            dontDisableStatic = true;
            configureFlags = old.configureFlags ++ [ "--enable-static" ];
          });
        in
        {
          default = pkgs.mkShell {
            packages =
              [
                pkgs.clang
                pkgs.clang-tools
                pkgs.gnumake
                pkgs.pkg-config
                pkgs.cmake
                pkgs.bear
                ffmpeg-static
                pkgs.alsa-utils
                pkgs.zig
                pkgs.zls
                pkgs.lldb
                pkgs.zstd
              ]
              ++ (if isDarwin then [ pkgs.lldb ] else [ pkgs.gdb ])
              ++ (if isLinux then [ pkgs.valgrind ] else [ ]);

            shellHook = ''
              export CC=gcc
              export CFLAGS="-O2 -g -Wall -Wextra -Wpedantic"
              export LDFLAGS=""
            '';
          };
        });
    };
}

