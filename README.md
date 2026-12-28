# Fluid Simulation Lab

用 C++20 和 Vulkan 1.3 编写的实时二维烟雾实验室。M0–M2 包含 1024 × 1024 的 MAC 网格、三股彩色喷流、可拖动圆盘、中文控制面板和逐阶段 GPU 计时。启动后即可观察绕流。

## 在 Windows 上运行

需要 Visual Studio 的 x64 C++ 桌面工具和 CMake 工具、CMake 3.24 以上、Ninja、Vulkan SDK 1.3（含 glslc）、支持 Vulkan 1.3 的显卡和微软雅黑字体。用 PowerShell 在项目根目录执行以下命令。

```powershell
.\build.ps1
.\build\FluidLab.exe
```

第一次配置会从 GitHub 获取 GLFW 3.4 和 Dear ImGui 1.91.9b。离线时可将相同的官方源码压缩包放在 `build/glfw.zip` 与 `build/imgui.zip`，CMake 会核对 SHA-256。运行时保留 exe 同级的 `shaders/` 目录。默认优先使用 Immediate 呈现模式，启动参数 `--vsync` 可改为 FIFO。

## 动手试试

| 操作 | 效果 |
| --- | --- |
| 左键拖动画布 | 注入彩色热烟与动量。关闭自动换色即可选定笔刷颜色 |
| 右键拖动画布 | 搅动已有烟雾 |
| 左键拖动圆盘 | 移动障碍物，观察背风侧涡旋 |
| 空格 / N / R | 暂停或继续 / 单步推进 1⁄120 秒 / 清空场并归零时间 |
| 1 / 2 / 3 | 彩色烟雾 / 速度方向 / 压力 |
| 4 / 5 / 6 / 7 | 投影前散度 / 投影后散度 / 涡量 / 温度 |
| Esc | 退出 |

先关闭持续喷射并按 R，画一条曲线，再右键横扫它。恢复喷射后，让圆盘挡住中间喷流，暂停并在视图 4 和 5 间切换。橙色表示正值，蓝色表示负值，两张图采用不同显示增益，定量对比用验收输出的 RMS。速度图的色相表示方向，亮度表示速度大小。涡量图显示本步施加外力前的旋度。

## 代码导航

- [Vulkan 与窗口](src/gpu.cpp) 管理动态渲染、交换链、同步、时间戳和按需读回。
- [流体调度](src/fluid.cpp) 管理存储图像和描述符。每帧依次平流速度、计算旋度、施加外力、求散度、解压力、投影、输运和校正烟雾、生成可视化图像。
- [计算着色器](shaders/fluid.comp) 由 glslc 按 PASS 宏编译为九个 SPIR-V 模块。速度使用二阶回溯，烟雾与温度使用带局部极值限制的 MacCormack 校正。加权 Jacobi 默认每步 48 次迭代，复用上一步压力。圆盘通过面速度边界和圆形回溯裁剪参与运动。
- [界面](src/ui.cpp) 提供浮力、涡量增强、风、耗散、压力迭代和交互参数。
- [自动验收](src/acceptance.cpp) 通过 ImGui 事件队列模拟键鼠，直接读取 GPU 场检查数值。

交互运行使用有上限的实际帧间隔。验收和录制固定每步 1⁄120 秒。网格描述单位正方形，行号向下增加。速度图像存储每格右面和下面的法向速度，左边界与上边界为零。压力和散度采用吸收网格间距等因子的离散量，适合图形实验。十张场图的有效载荷约 84 MiB，另有驱动分配、字体、交换链等开销。

## 复现实机验收

```powershell
.\build\FluidLab.exe --validate --accept artifacts/validation
.\build\FluidLab.exe --accept artifacts/release
```

每条命令在隐藏的 GLFW 窗口中提交 1,800 帧，输出 PPM 截图和逐帧 timings.csv。验证需要 SDK 中的 Khronos 验证层。检查失败会返回非零退出码。性能另按采样结果评估。详见 [M0–M2 实机验收](docs/M0-M2.md)。

需要录制时，可额外运行以下命令。300 张临时 PPM 约占 1 GB，FFmpeg 仅用于编码回放。

```powershell
.\build\FluidLab.exe --record build/capture
ffmpeg -framerate 30 -i "build/capture/take-%d.ppm" -c:v libx264 -crf 16 -pix_fmt yuv420p build/FluidLab.mp4
```
