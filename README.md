# Fluid Simulation Lab

用 C++20 和 Vulkan 1.3 编写的 GPU 实时流体实验室。默认进入 **Studio 三维实验室**，提供 21 个水、烟、火焰、刚体、相变和光照场景。原有五种经典模式继续可用。

![Studio 实机画面包含溃坝、篝火、油面燃烧和沸腾冷凝](docs/images/studio.jpg)

## 在 Windows 上运行

需要 Visual Studio 的 x64 C++ 桌面工具和 CMake 工具、CMake 3.24 以上、Ninja、Vulkan SDK 1.3（含 glslc）、支持 Vulkan 1.3 的显卡和微软雅黑字体。Studio 使用 57 个存储图像、31 个存储缓冲区和 31 个组合图像采样器。硬件光线查询和双队列均有备用路径。用 PowerShell 在项目根目录执行以下命令。

```powershell
.\build.ps1
.\build\FluidLab.exe
```

排查闪退时，编译后双击根目录的 `run.cmd`。启动器在 `artifacts/run-*/run.log` 记录设备、下拉菜单选择、场景加载、首帧呈现和退出码。异常退出时窗口会停留，方便查看最后几行。也可以在 PowerShell 中运行 `.\run.cmd --validate` 开启 Vulkan 验证，或用 `.\run.cmd --sync --software` 对照单队列和软件 BVH。

第一次配置会从 GitHub 获取 GLFW 3.4、Dear ImGui 1.91.9b、GLM 1.0.1、cgltf 1.15 和固定版本的 stb。离线时可把 [CMakeLists.txt](CMakeLists.txt) 指定的源码包依次保存为 `build/glfw.zip`、`build/imgui.zip`、`build/glm.zip`、`build/cgltf.zip` 和 `build/stb.zip`。CMake 会核对 SHA-256。运行时保留 exe 同级的 `shaders/` 目录。默认优先使用 Immediate 呈现模式，启动参数 `--vsync` 可改为 FIFO。

## Studio 实验室（M10～M20）

默认场景是「溃坝回卷」。点左侧场景列表切换实验，滚动中间的参数区可以展开实时预算、流体参数、照明和计时。按 **Tab** 可以隐藏界面，**F1** 在 Studio 和经典模式之间切换。切换这两个入口会重新初始化实验。

```powershell
.\build\FluidLab.exe --scene dam
.\build\FluidLab.exe --scene tank --quality cinema
.\build\FluidLab.exe --scene dam --quality cinema --particles 8388608 --dynamic --adaptive-particles
.\build\FluidLab.exe --scene falls --surface sdf
.\build\FluidLab.exe --scene smoke --gas-size 256
.\build\FluidLab.exe --scene camp
.\build\FluidLab.exe --scene quench
.\build\FluidLab.exe --scene boil
.\build\FluidLab.exe --help
```

| 操作 | Studio 中的作用 |
| --- | --- |
| 左右方向键、空格、N、R | 切换实验、暂停或继续、单步、重置 |
| 左键拖动、滚轮、右键拖动 | 旋转、缩放、搅动液体或注入气体 |
| F、WASD、Q/E、Shift | 自由相机、沿视线和侧向移动、下降或上升、加速 |
| G、C、I、H、O | 开关注水、相间耦合、持续引火、加热器、供氧 |
| Tab、F1、Esc | 隐藏面板、切换经典模式、退出 |

「水枪灭火」在点火约 1.65 秒后放水。按 G 停水，继续观察干燥和带引火源的复燃。按 C 关闭耦合后按 R 重置，再对比燃烧速率。画质档位会重建资源并重置实验，「实时预算」中的动态分辨率和自适应粒子可独立开启。

建议先用默认的 1080p 实时档。1440p 高画质档默认分配 419 万个主粒子。最高粒子数或 384³ 气体网格下，开启动态预算能减轻瞬时负载，同时会改变内部画面尺寸、活跃粒子数或气体网格。实际开销取决于流体分布和当前场景。

查看[场景、实现与限制](docs/M10-M20.md)和[实机验收](docs/M10-M20-validation.md)。下面的命令在有显示驱动的本机依次运行隐藏窗口，输出保存在 `artifacts/`，需要 Python 3.10 以上。

```powershell
python tools/verify_studio.py --only tank camp quench uncoupled
python tools/verify_studio.py --only dam-live
python tools/verify_studio.py --only switch
python tools/verify_studio.py --group acceptance
python tools/verify_studio.py --group performance
```

`dam-live` 在隐藏窗口中保留 Studio 界面，启用 Vulkan 验证，按真实帧间隔连续运行「溃坝回卷」3,600 帧。若中途退出，请保留本次输出目录下的 `summary.json`、`dam-live/run.log` 和 `dam-live/timings.csv`，用于核对退出码、设备信息和最后记录的帧。

`switch` 在隐藏窗口中操作实际的场景下拉菜单，遍历 21 个场景两轮，检查 42 次切换、每帧 GPU 计时记录和旧场景数据是否已清空。

## 经典模式（M0～M9）

使用 `--coupled`、`--water`、`--fire`、`--3d`、`--2d` 可直接启动对应模式。F5 在多相耦合与三维烟雾间切换，F4 在水体与三维烟雾间切换，F3 在火焰与三维烟雾间切换，F2 在二维彩烟与当前三维模式间切换。五种模式分别保存模拟场和参数，仅当前模式推进。

## 多相流体耦合（`--coupled`）

默认进入「溃坝灭火」。水柱保持约 1.65 秒，待火焰发展后自动放水。按 C 关闭耦合，再按 R 从头观察同一场景。按 4 可以透过水面看燃烧速率，便于区分水面遮挡和真正的燃烧抑制。重新按 C 和 R 恢复耦合实验。

「落水扑火」从高处释放水块，水穿过火焰并在池底摊开。水层变薄、热源仍打开时，局部火焰可能重新出现。「热喷流」从浅水池下方持续注热和喷气。把动量交换调到 0 再重置，可以观察保留蒸发、去掉两相拖曳后的差异。按 F 关闭热源，余热耗散后蒸发会逐步停止。

| 操作 | 效果 |
| --- | --- |
| C / F | 开关双向耦合 / 开关燃料与引火或水下热喷嘴 |
| G | 立即放水。关闭自动放水并按 R 后，可手动决定释放时刻 |
| 左键拖动 / 滚轮 / 右键拖动 | 旋转 / 缩放 / 搅动已释放的水体 |
| 空格 / N / R | 暂停或继续 / 两相一起推进 1⁄60 秒 / 重置当前场景 |
| 1 / 2 / 3 | 综合画面 / 蒸汽浓度 / 气相温度 |
| 4 / 5 / 6 | 燃烧速率 / 蒸发速率 / 两相交换的冲量 |

开关和滑块调整后保留当前流场。需要同条件对比时请重置。蒸汽消光只改变画面，蒸发系数和动量交换会改变模拟。

## FLIP 液体与水面（`--water`）

启动后可以看到左侧水柱坍塌、冲向对岸并回卷。选择「双向对撞」观察水流在中央相遇，选择「水槽落块」观察高处水块落入浅水池。切换或重新点击预设会重新布置粒子并复位相机。右键划过水面能把水挑起并沿拖动方向推动。

| 操作 | 效果 |
| --- | --- |
| 左键拖动 / 滚轮 | 旋转相机 / 缩放 |
| 右键按住或拖动 | 沿光标射线对附近水体施加向上和拖动方向的力 |
| 空格 / N / R | 暂停或继续 / 单步 1⁄60 秒 / 重置当前预设的粒子与网格 |
| 1 / 2 / 3 | 水面与反射 / 粒子深度 / 水层厚度 |
| 4 / 5 / 6 | 重建法线 / 泡沫 / 原始等深线 |

默认 FLIP 比例为 0.96，调到 0 可体验耗散更强的 PIC。提高压力迭代次数可减小求解残差。暂停后将深度平滑调至 0 可以看到单个粒子的球形轮廓。调低吸收强度能看到更多池底细节。折射控制池底图案的偏移，泡沫强度控制冲击产生的白沫。

## 火焰与燃烧（`--fire`）

启动后等待篝火稳定，按 I 关掉引火，观察燃料床利用余热维持燃烧。按 F 断供后，剩余燃料会继续燃烧一段时间，随后只留下余烟。等 3 秒再按 F 恢复供料，按 2 可以看到积聚的冷燃料。按 I 重新引火，按 1 返回火焰画面。

| 操作 | 效果 |
| --- | --- |
| 篝火 / 喷火器 / 蜡烛 | 加载对应的燃料源、喷射方向和反应参数，切换预设时清空场 |
| F / I | 开关持续供料 / 开关供料处的引火热源 |
| 左键拖动 / 滚轮 | 旋转 / 缩放相机 |
| 右键拖动 | 在相机中心平面局部添加燃料、火种和动量，独立于连续供料 |
| 空格 / N / R | 暂停或继续 / 单步 1⁄60 秒 / 清空所有场与燃料床余热 |
| 1 / 2 / 3 | 火焰与烟雾 / 燃料浓度 / 温度 |
| 4 / 5 / 6 | 燃烧速率 / 烟尘密度 / 自发光 |

反应参数使用归一化单位。提高点火阈值会让燃料更难点燃，阈值高于引火源所能提供的温度时，冷态燃料可以保持不燃。增大产烟系数会增加单位燃料产生的烟尘。展开“流场与交互”可调节浮力、涡量、风、喷射速度、画笔和烟雾耗散。

## 三维烟雾（`--3d`）

让烟柱上升几秒后按空格暂停。左键拖动转到侧面，再改变光源方位，开关自阴影，观察同一团烟的迎光面与背光面。关闭暂停后勾选球形障碍物，观察喷流绕开球体的过程。

| 操作 | 效果 |
| --- | --- |
| 左键拖动 / 滚轮 | 绕中心旋转 / 缩放相机 |
| 右键按住或拖动 | 在穿过体积中心、与视线垂直的平面上注入烟雾、热量和动量，超出模拟盒的部分被裁剪 |
| 空格 / N / R | 暂停或继续 / 单步推进 1⁄60 秒 / 清空场并归零时间 |
| 1 / 2 / 3 / 4 / 5 | 带光照烟雾 / 密度积分 / 光源透射率 / 温度 / 三轴速度绝对值 |
| F2 / Esc | 切换二维与三维 / 退出 |

加大消光系数可以让烟雾更不透明。反照率控制散射在消光中的比例，光源方位以弧度表示。光照、相机和视图在暂停期间仍可操作。重置只清空场，保留参数和视角。

## 二维烟雾（`--2d`）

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

## 经典模式的性能优化与对比

M9 保留现有粒子数、模拟网格、压力迭代和显示分辨率。水体与多相模式按空间分块，在工作组内累积粒子贡献。三维烟雾、火焰与多相模式跳过不影响画面的空体积。二维压力求解复用本步的障碍物边界。暂停后仍可旋转、缩放和切换视图，画面不变时复用上一帧结果。

[性能与画面对照](docs/M9.md) 列出了五种模式的实机基线、显存开销与复测方法。[对比脚本](tools/compare_performance.py) 可从两轮验收文件计算整帧、GPU 分阶段时间和固定帧画面误差。

## 经典模式代码导航

- [Vulkan 与窗口](src/gpu.cpp) 管理动态渲染、交换链、同步、时间戳和按需读回。
- [流体调度](src/fluid.cpp) 管理存储图像和描述符。每帧依次平流速度、计算旋度、施加外力、求散度、解压力、投影、输运和校正烟雾、生成可视化图像。
- [两相耦合](shaders/phases.glsl) 在液体网格上求解气相速度、烟尘、热量、燃料与蒸汽，逐格传递冲量和蒸发质量。[耦合渲染](shaders/phase_render.glsl) 按水面深度积分火焰与烟汽。[验收代码](src/phase_acceptance.cpp) 包含关闭耦合、关闭拖曳、关热源和质量收支对照。
- [液体模拟](shaders/water.comp) 在 96 × 80 × 64 的 MAC 网格与 1,048,576 个粒子间传递速度，包含自由表面压力求解、密度修正和槽壁碰撞。[水体渲染](shaders/surface.glsl) 在 1024² 屏幕空间累积深度与厚度，重建法线并计算菲涅耳反射、折射、吸收与泡沫。数值与交互检查见[水体验收代码](src/water_acceptance.cpp)。
- [燃烧反应](shaders/combustion.glsl) 将烟尘、余热、未燃燃料和燃烧速率存入四通道浮点场，另存固定燃料床的余热。[火焰渲染](shaders/fire_render.glsl) 将自发光、烟尘消光和近似火光照明积分到 HDR 图，提取辉光并做色调映射。燃烧模式按需分配约 236.5 MiB 图像有效载荷。
- [三维模拟](shaders/volume.comp) 在单位立方体上求解，Y 轴向上，速度按三个正向面存储。密度和温度共用双通道浮点纹理。压力采用六邻域加权 Jacobi，默认 36 次迭代。
- [体积渲染](shaders/render.glsl) 先沿光源方向计算三维透射率，再从相机逐像素进行光线步进，累计单次散射与消光。照明阶段复用完成 MacCormack 校正后的预测纹理。三维场及 1024² 输出图的有效载荷约 172 MiB，另计二维资源、驱动分配和界面。
- [二维计算着色器](shaders/fluid.comp) 由 glslc 按 PASS 宏编译为九个 SPIR-V 模块。速度使用二阶回溯，烟雾与温度使用带局部极值限制的 MacCormack 校正。加权 Jacobi 默认每步 48 次迭代，复用上一步压力。圆盘通过面速度边界和圆形回溯裁剪参与运动。
- [界面](src/ui.cpp) 提供浮力、涡量增强、风、耗散、压力迭代和交互参数。
- [二维验收](src/acceptance.cpp)、[三维验收](src/volume_acceptance.cpp) 和 [燃烧验收](src/fire_acceptance.cpp) 通过 ImGui 事件队列模拟键鼠，直接读取 GPU 场检查数值。

交互运行使用有上限的实际帧间隔。二维验收和录制固定每步 1⁄120 秒。二维网格描述单位正方形，行号向下增加。速度图像存储每格右面和下面的法向速度，左边界与上边界为零。压力和散度采用吸收网格间距等因子的离散量，适合图形实验。十张场图的有效载荷约 84 MiB，另有驱动分配、字体、交换链等开销。

## 复现经典模式实机验收

```powershell
.\build\FluidLab.exe --coupled --validate --accept artifacts/m9-validation-coupled
.\build\FluidLab.exe --coupled --accept artifacts/m9-release-coupled
.\build\FluidLab.exe --water --validate --accept artifacts/m9-validation-water
.\build\FluidLab.exe --fire --validate --accept artifacts/m9-validation-fire
.\build\FluidLab.exe --3d --validate --accept artifacts/m9-validation-3d
.\build\FluidLab.exe --2d --validate --accept artifacts/m9-validation-2d
```

每条命令在隐藏的 GLFW 窗口中提交 1,800 帧，输出 PPM 截图和逐帧 timings.csv。验证需要 SDK 中的 Khronos 验证层。检查失败会返回非零退出码。性能另按采样结果评估。多相耦合前 1,570 帧、水体前 1,000 帧、火焰前 1,100 帧、三维烟雾前 700 帧包含固定步长和模式切换测试，后续使用实际帧间隔。详见 [M8 实机验收](docs/M8.md)、[M6–M7 实机验收](docs/M6-M7.md)、[M5 实机验收](docs/M5.md)、 [M3–M4 实机验收](docs/M3-M4.md) 和 [M0–M2 实机验收](docs/M0-M2.md)。

以下命令录制 10 秒多相耦合演示，每两步采集一帧。将 `--coupled` 替换为 `--water`、`--fire`、`--3d` 或 `--2d` 可录制其他模式。300 张临时 PPM 约占 1 GB，FFmpeg 仅用于编码回放。

```powershell
.\build\FluidLab.exe --coupled --record build/capture
ffmpeg -framerate 30 -i "build/capture/take-%d.ppm" -c:v libx264 -crf 16 -pix_fmt yuv420p build/FluidLab.mp4
```
