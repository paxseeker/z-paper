# zpaper — Wayland 壁纸程序 设计文档

## 概述

zpaper 是一个轻量级 Wayland 壁纸程序，使用 `wlr-layer-shell` 协议将图片设置为桌面背景，通过 `linux-dmabuf` 实现零拷贝显示。

## 功能需求

- 静态图片壁纸显示
- 每显示器独立配置（图片路径 + 适配模式）
- 5 种适配模式：cover / fill / fit / center / tile
- 配置方式：命令行参数 + JSON 配置文件，命令行优先
- 文件变更自动重载（inotify）
- 图片格式：stb_image 支持的所有格式（PNG, JPEG, BMP, GIF 等）

## 架构

```
                    ┌──────────┐
                    │  config   │ ← CLI (z-cli) + JSON (z-json)
                    └─────┬────┘
                          │ output list
                          ▼
┌──────────┐     ┌──────────────┐     ┌───────────┐
│  stb_    │────→│    image     │────→│  dmabuf   │
│  image   │     │  (decoder)   │     │  (buffer) │
└──────────┘     └──────────────┘     └─────┬─────┘
                                            │ wl_buffer
                                            ▼
┌──────────┐     ┌──────────────┐     ┌───────────┐
│ inotify  │────→│   output     │────→│ wallpaper │
│ (watcher)│     │  (per monitor)│     │(layer+view)│
└──────────┘     └──────────────┘     └───────────┘
                                            │
                                     wl_surface commit
```

## 模块设计

### main.c

- 初始化：`z_log_init()` → `config_load()` → `wayland_init()` → 进入 `wl_display_dispatch()` 事件循环
- 信号处理：SIGINT/SIGTERM → 设置 running=false，清理各模块
- 在事件循环中同时处理 `wl_display` fd 和 inotify fd（通过 `wl_event_loop_add_fd`）

### config (config.c / config.h)

**数据结构：**

```c
typedef struct {
    char *image_path;   // 图片路径
    char *mode;         // cover/fill/fit/center/tile (NULL 表示使用全局默认)
} OutputConfig;

typedef struct {
    char *default_mode;          // 全局默认适配模式
    OutputConfig *outputs;       // 按输出名称索引
    int output_count;
    char *config_path;           // 配置文件路径
} ZConfig;
```

**流程：**

1. `z_cli_parse()` 解析命令行，提取 `--output`, `--image`, `--mode`, `--config`
2. 读取 JSON 配置文件（`z_json_parse_file()`），解析 outputs 对象和全局 mode
3. 命令行值覆盖配置文件中的对应项
4. 按 output 名称合并最终配置

**JSON 配置格式：**

```json
{
    "mode": "cover",
    "outputs": {
        "eDP-1": { "image": "/path/to/wallpaper.png", "mode": "fill" },
        "HDMI-A-1": { "image": "/path/to/wallpaper2.jpg" }
    }
}
```

### wayland (wayland.c / wayland.h)

- 连接 Wayland display（`wl_display_connect(NULL)`）
- 注册全局管理器（registry），绑定：
  - `wl_compositor`
  - `wl_subcompositor`（备用）
  - `zwp_linux_dmabuf_v1`
  - `wp_viewporter`
  - `zwlr_layer_shell_v1`
  - `wl_output`（跟踪所有输出）
- 暴露全局指针供其他模块使用
- 提供 `wayland_roundtrip()` 封装 `wl_display_roundtrip`

### output (output.c / output.h)

- 维护 `wl_output` 列表，按 name 索引
- 当 compositor 通知 `wl_output` 的 `name` 事件时，匹配配置中的 output 条目
- 为每个匹配配置的 output 创建 Wallpaper 实例
- 当 output 被移除时销毁对应的壁纸
- 重新加载时重建所有 Wallpaper

### wallpaper (wallpaper.c / wallpaper.h)

**数据结构：**

```c
typedef struct {
    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer_surface;
    struct wp_viewport *viewport;
    struct wl_buffer *buffer;
    int width, height;       // output 分辨率
    int img_w, img_h;        // 图片原始尺寸
    char *mode;              // 当前壁纸适配模式
} Wallpaper;
```

**流程：**

1. 创建 `wl_surface`
2. 通过 `zwlr_layer_shell_v1_get_layer_surface()` 创建 layer surface
   - `layer = ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND`
   - `anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | BOTTOM | LEFT | RIGHT`
   - `exclusive_zone = -1`（不占用空间）
3. 配置 layer surface 尺寸填满 output
4. 创建 DMABUF wl_buffer → 附加到 wl_surface
5. 使用 `wp_viewport` 根据适配模式计算 source/destination 矩形
6. 提交 surface

**适配模式实现：**

| 模式 | viewport source | viewport destination |
|------|----------------|---------------------|
| cover | `(sx, sy, sw, sh)` 按比例裁剪 | `(0, 0, out_w, out_h)` 全屏 |
| fill | 全图 | `(0, 0, out_w, out_h)` 全屏 |
| fit | 全图 | 等比缩放居中，留黑 |
| center | 全图 | 原尺寸居中 |
| tile | 未缩放 | 通过 subsurface 或 compositor 处理 |

### image (image.c / image.h)

```c
typedef struct {
    unsigned char *data;  // RGBA 像素数据
    int width;
    int height;
    int channels;         // 4 (RGBA)
} ImageData;

ImageData *image_load(const char *path);
void image_free(ImageData *img);
```

- 封装 stb_image，始终转为 RGBA（4 通道）
- 返回的 ImageData 由调用方释放

### dmabuf (dmabuf.c / dmabuf.h)

**核心职责：** 将 ImageData 转换为 linux-dmabuf wl_buffer。

**流程：**

1. 打开 DRM render node（`/dev/dri/renderD128` 等）
2. 分配 dumb buffer（`DRM_IOCTL_MODE_CREATE_DUMB`）
3. 将 ImageData 的 RGBA 像素 memcpy 到 dumb buffer mmap 空间
4. 导出 dmabuf fd（`DRM_IOCTL_PRIME_HANDLE_TO_FD`）
5. 通过 `zwp_linux_dmabuf_v1` 创建 `wl_buffer`
6. 返回 `struct wl_buffer *`

## 数据流

```
[图片文件]
    │
    ▼
image_load(path) ─── stb_image ───→ ImageData (RGBA pixels)
    │
    ▼
dmabuf_create(img) ─── DRM dumb buffer ─ dmabuf fd ─→ wl_buffer
    │
    ▼
wallpaper_set(output, wl_buffer, mode)
    ├── wl_surface.attach(wl_buffer)
    ├── wp_viewport.set_source/dest (根据 mode)
    ├── wl_surface.damage_buffer(0, 0, w, h)
    └── wl_surface.commit()
```

## 文件结构

```
z-paper/
├── meson.build
├── meson_options.txt
├── include/
│   ├── stb_image.h
│   ├── z-cli.h
│   ├── z-json.h
│   └── z-log.h
├── src/
│   ├── meson.build
│   ├── main.c
│   ├── config.c
│   ├── config.h
│   ├── wayland.c
│   ├── wayland.h
│   ├── output.c
│   ├── output.h
│   ├── wallpaper.c
│   ├── wallpaper.h
│   ├── image.c
│   ├── image.h
│   ├── dmabuf.c
│   └── dmabuf.h
├── protocols/
│   ├── wlr-layer-shell-unstable-v1.xml
│   ├── linux-dmabuf-v1.xml
│   ├── viewporter.xml
│   └── xdg-shell.xml
├── docs/
│   └── superpowers/specs/
│       └── 2026-06-18-zpaper-design.md
└── .gitignore
```

## 构建系统 (Meson)

```python
project('zpaper', 'c',
    default_options: ['c_std=c11', 'warning_level=3'])

# Wayland 协议代码生成
wayland_scanner = find_program('wayland-scanner')
wayland_protocols_dep = dependency('wayland-protocols')

# 协议 XML -> .h + .c
# 使用 wayland-scanner code/header/server

# 依赖: wayland-client, wayland-cursor, libdrm, pthreads
# include: include/ 目录

# 生成可执行文件 zpaper
executable('zpaper',
    sources: [...],
    include_directories: 'include',
    dependencies: [...])
```

## 错误处理

- Wayland 连接失败 → 报错退出
- 无法打开图片 → 跳过该 output，继续加载其他
- DRM device 不可用 → 尝试下一个 render node
- 配置解析失败 → 使用默认值，报 warning
- 文件 inotify 失效 → 继续运行，log 提示

## 未来扩展（预留但不实现）

- 动态/粒子动画壁纸（在主循环中添加 tick 回调）
- 视频壁纸（通过 dmabuf 导入视频帧）
- Cairo 渲染叠加层（时钟、文字等）
