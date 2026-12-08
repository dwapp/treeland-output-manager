# treeland-output-manager

独立运行的 Treeland 显示管理应用。从 `dde-control-center` 的 `plugin-display`
插件抽取而来，仅依赖纯 Treeland + Qt 栈，不依赖 DTK / DConfig / X11。

交互模型采用 COSMIC 的逐屏镜像（Mirror / Project）方式，而非传统的
复制 / 扩展 / 仅单屏互斥模式。

## 功能

- 多屏布局：拖拽调整各屏幕的排列位置
- 主屏选择、亮度调节
- 逐屏参数：分辨率、刷新率、缩放、旋转、启用开关
- 逐屏镜像（COSMIC 模型）：
  - `Mirror <source>`：本屏镜像 `<source>` 的内容
  - `Project to <target>`：让 `<target>` 镜像本屏的内容
  - `Do not mirror`：解除镜像关系，恢复为普通扩展输出
- 始终处于扩展模式；仅剩一块启用屏时不允许禁用

## 依赖

- Qt 6.8+（Core、Gui、Quick、Qml、WaylandClient、Concurrent、DBus）
- CMake 3.18+
- PkgConfig
- [wayland](https://gitlab.freedesktop.org/wayland/wayland)
- [wlr-protocols](https://gitlab.freedesktop.org/wlroots/wlr-protocols)
- [treeland-protocols](https://github.com/linuxdeepin/treeland-protocols)（>= 0.8）
- [libffmpegthumbnailer](https://github.com/dirkvdb/ffmpegthumbnailer)

### Debian / deepin

```bash
sudo apt install \
    qt6-base-dev qt6-declarative-dev qt6-wayland-dev \
    cmake pkg-config libwayland-dev wlr-protocols \
    libffmpegthumbnailer-dev
```

`treeland-protocols` 需要单独安装（或从源码构建），并提供 CMake 包
`TreelandProtocols` 与 `TREELAND_PROTOCOLS_DATA_DIR`。

## 构建

```bash
cmake -S . -B build -G Ninja
cmake --build build
```

产物位于 `build/bin/treeland-output-manager`。

## 运行

本应用只支持 Treeland，必须在 Treeland Wayland 会话中运行：

```bash
./build/bin/treeland-output-manager
```

应用启动时会强制设置 `DDE_CURRENT_COMPOSITOR=TreeLand`。

## 安装

```bash
cmake --install build
```

- `treeland-output-manager` → `CMAKE_INSTALL_BINDIR`
- `wallpaper-thumbnailer` → `CMAKE_INSTALL_LIBDIR`

## 架构

- `src/main.cpp`：入口，注册 QML 类型并暴露 `display`（`DisplayModule`）。
- `src/display/operation/`：显示后端（`DisplayModule` / `DisplayWorker` /
  `DisplayModel` / `DccScreen`），负责输出枚举、分组镜像、分辨率 / 缩放 /
  旋转 / 亮度等控制。
- `src/display/wayland/client/`：Qt wayland scanner 生成的客户端封装，
  包括 wlr-output-management 与 treeland 的 output-group / uuid / wallpaper
  协议。
- `src/qml/Main.qml`：界面。

## 镜像语义

Treeland 通过 `treeland_output_group`（output group）表达复制模式：一个
group 有一个 source 输出和若干 mirror 输出，source 的内容被复制到所有
mirror。本应用把这一概念映射为 COSMIC 的逐屏操作：

| 操作 | 语义 |
| --- | --- |
| `Mirror <source>` | 当前屏脱离原组，作为 mirror 加入 `<source>` 的 group |
| `Project to <target>` | `<target>` 作为 mirror 加入当前屏的 group（当前屏为 source） |
| `Do not mirror` | 当前屏脱离 group 并重新启用为普通扩展输出 |

同一个 source 可以有多个 mirror（多对一），它们落在同一个 group。
