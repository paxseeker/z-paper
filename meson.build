project('zpaper', 'c',
    version: '0.1.0',
    meson_version: '>=0.60.0',
    default_options: [
        'c_std=c11',
        'warning_level=3',
        'buildtype=debugoptimized',
    ])

fs = import('fs')

# Dependencies
dep_wayland_client = dependency('wayland-client')
dep_pthread = dependency('threads')
dep_m = dependency('m', required: false)

# Wayland protocol code generation
wayland_scanner = find_program('wayland-scanner')

protocol_xmls = [
    'protocol/wlr-layer-shell-unstable-v1.xml',
    'protocol/viewporter.xml',
    'protocol/xdg-shell.xml',
]

proto_src = []
proto_hdr = []

foreach xml : protocol_xmls
    basename = xml.split('/')[-1]
    name = basename.split('.')[0]

    hdr = custom_target(name + '_client_header',
        output: name + '-client.h',
        input: xml,
        command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'])

    src = custom_target(name + '_private_code',
        output: name + '-code.c',
        input: xml,
        command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'])

    proto_hdr += hdr
    proto_src += src
endforeach

subdir('src')
