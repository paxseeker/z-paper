{ pkgs ? import <nixpkgs> {} }:
pkgs.mkShell {
  buildInputs = with pkgs; [
    gcc
    meson
    ninja
    pkg-config
    wayland
    wayland-scanner
    wayland-protocols
  ];
}
