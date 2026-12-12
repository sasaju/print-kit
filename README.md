# 打印清单

面向统信 UOS 20 Pro ARM64 的 Qt Widgets 桌面工具。把 Word（DOC/DOCX/WPS/WPT）、Excel（XLS/XLSX/ET/ETT）、PPT（PPT/PPTX/DPS/DPT）和 PDF 拖入队列，按需要排序，然后开始打印或合并保存。OFD 先在数科阅读器中另存为 PDF，确认印章后再添加。

## 使用 ARM64 构建包

在 **UOS 的图形桌面会话**中解压 `print-kit-linux-arm64.tar.gz`，进入解压目录运行 `./print-kit`。保持 `print-kit-wps` 与主程序位于同一目录。运行时需要系统 Qt 5 Widgets、CUPS 2 客户端库及 Poppler 工具。Word 转换还需要兼容 RPC 的 WPS 文字。发行包是 ARM64 交叉构建，尚未完成 UOS 实机打印验收。

选择一行或多行（支持 Ctrl / Shift 多选）后，可在列表下方设置页码（如 `1-3,5`，留空表示全文）以及单文件/批量覆盖的打印机、纸张、色彩和单双面。「按整套」按 ABC、ABC 输出，「按文件」按 AA、BB、CC 输出。同台打印机混打不同纸张或色彩（如 A3 + A4）时，仍会按整套顺序逐份提交；跨多台打印机时，各打印机内部按所选顺序输出，跨机器需人工合套。每个文件使用独立文档或独立作业，双面打印时各文件从新纸开始。系统托盘可用时，点关闭按钮会收起窗口，右键托盘图标可以退出。

打印首选 A4、黑白、长边双面。实际设置来自系统打印队列；驱动未报告首选能力时界面会提示。批次先准备所有文件，再开始提交。支持多文档、逐份输出且同机选项一致的队列可以把一整批作为一个作业接收。其他队列按顺序拆分作业，打印机暂停或其他用户的作业可能影响实际出纸。已提交的行显示 CUPS 编号，提交中断时请先核对这些编号再重新打印。

在右侧打印机列表中选择「合并另存为 PDF」可将整批队列按顺序和各文件所选页码合并保存（忽略单文件打印机覆盖），并使用临时文件和原子替换。单个未选页的完整 PDF 直接复制。多个文件合并、或指定页码时，程序用 Poppler 生成页面外观，再按队列顺序组合。签名验证请使用原件。打印整份 PDF 时直接提交源文件。

## 从源代码构建

在有足够内存的 ARM64 编译机或匹配目标系统的构建环境中执行：

```sh
sudo apt install --no-install-recommends build-essential cmake qtbase5-dev libcups2-dev poppler-utils
mkdir -p build
cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
cmake --build .
```

启用 Word 转换时，在配置阶段传入与本机 WPS RPC ABI 匹配的 C++ SDK 根目录：

```sh
cmake -DCMAKE_BUILD_TYPE=Release -DWPS_SDK_ROOT=/path/to/wpsrpc-sdk ..
cmake --build .
```

SDK 根目录应包含 `include/wps/wpsapi.h` 和 `include/common`。可以参考 [WPS RPC SDK 头文件结构](https://github.com/timxx/wpsrpc-sdk)。程序运行时加载本机安装的 RPC 库，优先使用 `librpcwpsapi_sysqt5.so`。非标准安装路径可通过 `PRINT_KIT_WPS_RPC` 指定库的绝对路径。只编译主程序时仍能处理 PDF。配置使用 CMake 3.10 及以上、Qt 5.11.3 及以上的 Qt 5。

## 代码位置

| 文件 | 用途 |
| --- | --- |
| `src/window.cpp`、`src/fluent.qss` | 文件队列、页码、打印设置、作业状态和系统托盘 |
| `src/batch.cpp` | 批次预处理、PDF 页码校验、页面外观生成和合并保存 |
| `src/converter.h`、`src/converter.cpp` | 文档转换接口、WPS 检测和辅助进程调用 |
| `src/wpshelper.cpp` | 通过 WPS RPC 只读打开 Word，导出 PDF，关闭专属实例 |
| `src/cupsmanager.cpp` | 打印机枚举、IPP 与旧式 PPD 设置、多文档作业及分作业提交 |

## 验证情况

已在 Windows 本机使用 Qt 5.11.3 验证队列、全文合并、打印选页、错误范围拒绝、输入文件覆盖保护。合并带可打印 Stamp 注释的自制 PDF 后，用 Poppler 渲染并比较印章区域。主程序和 WPS 辅助程序已使用 ARM64 Linux 交叉工具链及 Qt 5.11.3 头文件构建。

ARM64 树莓派上确认了 WPS 365 包和系统 Qt 版 RPC 库。Word 实际导出、并存的 WPS 编辑窗口、真实印章和打印机的成套双面行为尚待在目标环境验收。
