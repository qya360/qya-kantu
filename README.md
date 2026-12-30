# 青芽看图

青芽看图（QYa Kantu）是一款面向 Windows 10/11 的轻量图片查看工具，支持图片浏览、缩放和编辑入口。

## 功能特性

- **简洁画布**：深色画布优先，顶部仅保留高频动作与更多菜单，底部状态栏显示序号、尺寸、大小和缩放比例。
- **浏览与缩放**：上一张 / 下一张、滚轮缩放、拖拽平移、适应窗口 / 1:1、旋转、水平 / 垂直翻转。
- **多窗口看图**：每个图片窗口独立操作，任务栏自动聚合；双击图片文件即可单独打开，不常驻托盘。
- **文件操作**：删除到回收站、复制图片、复制路径、查看图片信息、拖入文件打开、用青芽图片编辑打开。
- **全屏看图**：全屏自动隐藏顶栏和状态栏，鼠标移到顶部 / 底部或按 Esc 退出。
- **系统集成**：安装时注册常见图片格式（PNG、JPG、JPEG、BMP、GIF、WebP、TIF、TIFF、ICO）的打开方式，并在「设置 → 默认应用」中提供青芽看图入口。

## 系统要求

- Windows 10 / Windows 11（64 位）
- 安装包已包含运行所需组件，无需另行安装运行库

## 安装

下载 `dist/QYaKantu.msi` 双击安装，按向导完成即可。默认安装目录为：

```text
%LOCALAPPDATA%\Programs\qingya\kantu
```

安装后会创建桌面快捷方式、开始菜单入口和应用卸载项。卸载可在「Windows 设置 → 应用」中完成。

## 从源码构建

### 环境

- CMake 3.24 及以上
- Visual Studio 2022（C++ 桌面开发工具集）

### 依赖项目

以下源码项目需要与本项目放在同一级目录：

- `qya-viewer`

### 构建命令

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

构建产物位于 `build/bin/Release/`。

## 目录结构

```text
app/
  main.cpp            程序入口
  kantu_host.cpp      窗口与菜单交互
  image_view.cpp      图片视图
module/               预留业务模块
resources/            图标与版本资源
dist/                 安装包
```

## 许可证

Apache License 2.0，详见 [LICENSE](LICENSE)。