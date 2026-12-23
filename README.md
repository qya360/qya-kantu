# 青芽看图

青芽看图（QYa Kantu）是一款面向 Windows 10/11 的轻量图片查看工具，支持图片浏览、缩放和编辑入口。

## 功能特性

- **图片查看**：打开本地图片并以窗口方式浏览。
- **视图控制**：放大、缩小、适应窗口、上一张 / 下一张。
- **编辑入口**：可从看图界面调用图片编辑工具。
- **系统集成**：支持通过文件路径打开图片，随系统图像解码能力显示常见图片格式。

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