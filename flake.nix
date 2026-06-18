{
  description = "zpaper - Wayland wallpaper daemon";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  };

  outputs = { self, nixpkgs }: let
    forAllSystems = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];

    filterSource = src: nixpkgs.lib.cleanSourceWith {
      filter = name: type:
        !(type == "directory" && baseNameOf name == "build")
        && !(type == "directory" && baseNameOf name == ".cache");
      src = src;
    };

    zpaperPackage = pkgs: pkgs.stdenv.mkDerivation {
      pname = "zpaper";
      version = "0.1.0";
      src = filterSource self;

      nativeBuildInputs = with pkgs; [ meson ninja pkg-config wayland-scanner ];
      buildInputs = with pkgs; [ wayland ];

      meta = with pkgs.lib; {
        description = "Wayland wallpaper daemon";
        longDescription = ''
          Minimal wallpaper daemon for Wayland compositors using
          wlr-layer-shell and wl_shm. Displays static images on each
          monitor with configurable fit modes.
        '';
        homepage = "https://github.com/paxseeker/zpaper";
        license = licenses.mit;
        platforms = platforms.linux;
        maintainers = [ ];
      };
    };

    mkConfigFile = pkgs: outputs:
      pkgs.writeText "zpaper-config.json" (builtins.toJSON {
        outputs = map (o: {
          name = o.name;
          image = o.image;
          mode = o.mode or "cover";
        }) outputs;
      });
  in {
    packages = forAllSystems (system: let
      pkgs = import nixpkgs { inherit system; };
    in {
      default = zpaperPackage pkgs;
      zpaper = zpaperPackage pkgs;
    });

    devShells = forAllSystems (system: let
      pkgs = import nixpkgs { inherit system; };
    in {
      default = pkgs.mkShell {
        buildInputs = with pkgs; [
          gcc meson ninja pkg-config wayland wayland-scanner wayland-protocols
        ];
      };
    });

    nixosModules.zpaper = { config, lib, pkgs, ... }: let
      cfg = config.services.zpaper;
      pkg = self.packages.${pkgs.system}.zpaper;
    in {
      options.services.zpaper = {
        enable = lib.mkEnableOption "zpaper wallpaper daemon";

        package = lib.mkOption {
          type = lib.types.package;
          default = pkg;
          defaultText = lib.literalExpression "self.packages.${pkgs.system}.zpaper";
          description = "zpaper package to use";
        };

        outputs = lib.mkOption {
          type = lib.types.listOf (lib.types.submodule {
            options = {
              name = lib.mkOption {
                type = lib.types.str;
                description = "Output name (e.g. eDP-1)";
              };
              image = lib.mkOption {
                type = lib.types.str;
                description = "Path to wallpaper image";
              };
              mode = lib.mkOption {
                type = lib.types.enum [ "cover" "fill" "fit" "center" "tile" ];
                default = "cover";
                description = "Fit mode for the image";
              };
            };
          });
          default = [ ];
          example = [
            { name = "eDP-1"; image = "/home/user/wallpaper.png"; mode = "cover"; }
            { name = "HDMI-A-1"; image = "/home/user/other.png"; mode = "fit"; }
          ];
          description = "Per-output wallpaper configuration";
        };

        extraArgs = lib.mkOption {
          type = lib.types.listOf lib.types.str;
          default = [ ];
          example = [ "--log-level" "debug" ];
          description = "Extra CLI arguments passed to zpaper";
        };
      };

      config = lib.mkIf cfg.enable {
        environment.systemPackages = [ cfg.package ];

        systemd.user.services.zpaper = {
          description = "zpaper wallpaper daemon";
          after = [ "graphical-session.target" ];
          wantedBy = [ "graphical-session.target" ];
          partOf = [ "graphical-session.target" ];
          serviceConfig = {
            ExecStart = let
              configFile = mkConfigFile pkgs cfg.outputs;
              args = [ "--config" configFile ] ++ cfg.extraArgs;
            in "${cfg.package}/bin/zpaper ${builtins.concatStringsSep " " args}";
            Restart = "on-failure";
            RestartSec = "2";
          };
        };
      };
    };
  };
}
