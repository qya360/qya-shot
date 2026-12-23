# 青芽截图

青芽截图（QYa Shot）是一款面向 Windows 10/11 的截图与标注工具，支持区域捕获、标注编辑、贴图、OCR 和长截图。

## 功能特性

- **区域截图**：捕获屏幕区域，支持选区调整。
- **标注编辑**：常用标注工具、撤销与重做。
- **输出方式**：复制到剪贴板、保存文件、贴图置顶。
- **文字识别**：调用系统 OCR 识别截图中的文字。
- **截图增强**：水印、滚动长截图、自动隐私打码。
- **快捷操作**：全局快捷键、系统托盘常驻。

## 系统要求

- Windows 10 / Windows 11（64 位）
- OCR 功能需要系统安装对应语言的 OCR 组件

## 安装

下载 `dist/QYaShot.msi` 双击安装，按向导完成即可。默认安装目录为：

```text
%LOCALAPPDATA%\Programs\qingya\shot
```

安装后会创建桌面快捷方式、开始菜单入口和应用卸载项。卸载可在「Windows 设置 → 应用」中完成。

## 从源码构建

### 环境

- CMake 3.24 及以上
- Visual Studio 2022（C++ 桌面开发工具集）

### 依赖项目

以下源码项目需要与本项目放在同一级目录：

- `qya-viewer`
- `qya-core`
- `qya-platform`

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
  shot_host.cpp       截图窗口与托盘交互
module/
  ui/                 选区、标注与截图界面
resources/            图标与版本资源
dist/                 安装包
```

## 许可证

Apache License 2.0，详见 [LICENSE](LICENSE)。