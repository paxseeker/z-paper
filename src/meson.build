zpaper_src = files(
    'config.c',
    'wayland.c',
    'output.c',
    'wallpaper.c',
    'buffer.c',
    'main.c',
    'image.c',
)

executable('zpaper',
    zpaper_src + proto_src,
    proto_hdr,
    include_directories: include_directories('..', '../include'),
    dependencies: [
        dep_wayland_client,
        dep_pthread,
        dep_m,
    ],
    install: true)
