<p align="center"><img src="resources/icons/seis3d.png" width="112" alt="SeisWave Lab Curvilinear 软件图标"></p>

# SeisWave Lab · Curvilinear

**以二维弹性 P–SV 波场正演为主的起伏地表数值实验软件。** 提供独立声学、黏弹性及三维弹性工作区，用于受控模型中的传播机理、地形效应和采集参数研究。

说明核对日期：2026-12-09。版本号由[VERSION](VERSION)管理；当前源树包含发布版之后的修订，功能以所在提交为准。推送源码不会自动更新[GitHub Release 附件](https://github.com/XiaoYu-1111/SeisWaveLab--Curvilinear/releases)。变更日期见[更新记录](CHANGELOG.md)。

从[中文文档导航](docs/README.md)进入；首次使用建议先读[用户指南](docs/用户指南.md)，数值和数据解释先读[科学约定与适用范围](docs/科学约定与适用范围.md)。

## 项目背景

地形、浅部低速层、速度反转及自由表面会共同改变传播和记录。软件把模型、坐标映射、炮检布设、正演、显示和数据导出放在同一工作流内；图像可用于观察传播，但不能独立证明波形精度、初至归属或真实振幅。

二维采用沿Y不变的平面应变假设，不包含SH/Love模式；二维线源与三维点源的几何扩散、单位和绝对振幅不能直接混用。工作区能力如下：

| 工作区 | 主要离散与状态 | 当前范围 |
| --- | --- | --- |
| **二维弹性，主要工作区** | 同位曲网格、交替偏置MacCormack–DRP、四阶段时间推进；Vx/Vz及三应力 | CPU/OpenMP或单卡CUDA；FP32/FP64；零牵引顶面；默认外扩CFS-PML |
| 二维黏弹性 | 弹性系统、Syy及1–3机制GSLS记忆变量 | 内部均匀/分层Qp、Qs，有限频带拟合；尚无外部SEG-Y Q场导入 |
| 二维声学正演 | 默认P1有限元压力核；另有DRP7–RK4试验核 | Vp/密度、零压力自由面、外扩CPML；无剪切自由度；DRP7仍为试验选项 |
| 二维声学RTM | 独立P1传播、离散伴随、检查点重算 | 合成压力残差、互相关成像与源照明；不接收弹性Vx/Vz炮集作为等价输入 |
| 三维弹性 | 三速度、六应力，FP64曲网格 | CPU/OpenMP或单卡CUDA；DEM与切片；侧底海绵，尚无三维显式Q或PML |

各核的边界、源规范及验证不能相互继承。详细比较见[核心数值原理分类](docs/核心数值原理分类.md)。

## 方法原理

现用贴体映射使浅部随地形、深部展平，**并非自动生成正交法向网格**。二维为 `x=ξ, z=η+H(ξ)F(η/D)`，通过度量变换计算物理导数；检查正Jacobian，但它不等同于收敛或精度证明。严格垂直面、悬垂面和任意非结构网格不属于当前映射范围。

自由表面满足 `σn=0`。物理法向与虚点索引方向不同，不能把牵引镜像闭合解释成“沿法线移动网格节点”。法向箭头指示真实几何法向，候选法向网格仍只作预览。

时间步、空间分辨率及物理精度分别检查。诊断中的 `2.5 f0` 与8 PPW是采样参考，不是Ricker子波的严格带限，也不是任意地形下的误差保证。推导、单位与压力定义见[科学约定](docs/科学约定与适用范围.md)、[二维工作流程](docs/二维工作流程.md)和[理论手册](docs/项目手册.md)。

## 项目架构

- `src/two_d`、`include/Seis2D`：二维弹性、GSLS、声学、成像及模型交换接口。
- `src/three_d`、`include/Seis3D`：三维弹性核心与界面。
- `src/common`、`include/SeisCommon`：计算设备、记录I/O、共享界面与数据服务。
- `cmake`、`tools`、`benchmarks`：构建、验证和实验工具。
- `docs`：中文说明、经整理的发表图片和小型验证证据；生成文件统一位于仓库外 `../out`。

二维弹性界面提供固定操作区、独立模型草稿、后台重建与取消、操作日志。显示采样、网格线密度、色带和AGC不修改求解数据。共享顶点颜色和预览几何使用有界缓存，布局与业务控制逐步解耦；不是第三方DLL热加载系统。见[界面架构](docs/界面与操作面板改进方案.md)。

## 实现与实验流程

1. 选择内部模型，或导入二维SEG-Y物性。弹性需要Vp/Vs/密度，声学需要Vp/密度；单位、空气掩码和空间采样需显式核对。
2. 核对名义h、实际物理坐标、材料界面、源核与炮检位置。内部层表按计算深度定义；外部材料按统一物理X/Z采样，二者地层含义不同。
3. 应用参数构建候选会话。二维弹性构建失败或取消时保留原结果；成功后从t=0开始。取消可能等待当前初始化阶段结束。
4. 检查波长采样、时间步、资源预算和吸收带距离，再推进并导出原始记录。
5. 比较时保持物理炮检位置、源规范、观测量与处理规则一致；用原始波形、参考解及加密对照评估误差。

空气掩码为各道顶部连续零前缀，以首个固体样点定义地表；模型按公共物理深度插值，保持原水平界面的坐标意义。原数据dx/dz、计算h和显示抽样是三个不同设置。见[SEG-Y物性导入](docs/二维SEG-Y物性模型导入.md)。

**复现限制：** 模型VTS用于从零重建，普通快照不支持断点续算。外部SEG-Y材料尚未打包成可完整恢复的模型VTS；须保留原始材料文件和导入配置，当前读取器会拒绝将标记为外部材料的VTS误恢复成内部模型。

## 界面效果

当前操作见[二维弹性工作台说明](docs/二维弹性工作台操作说明.md)。[界面图集](docs/界面截图集.md)保留各次截图的历史日期和参数，不把旧图当作本提交的逐控件说明，也不把预览网格当作计算网格。

## 应用场景

适合二维剖面传播、起伏自由面效应、受控低速层和速度反转、源与采集参数对照。声学、弹性、黏弹性比较需区分压力/速度、源单位和物理近似。现有结果不构成工区实测拟合、生产处理流程或任意模型准确性的承诺。

## 构建与运行

在本仓库根目录的MSVC x64开发者终端执行；需CMake 3.25+、C++20编译器及本机GLFW/GLEW SDK，CUDA为可选项。SDK路径应按机器配置，详见[构建指南](docs/构建指南.md)。

```powershell
cmake --preset x64-Release
cmake --build --preset x64-Release --target SeisWaveLab_Curvilinear --parallel 4
..\out\bin\Release\SeisWaveLab_Curvilinear.exe --2d
```

Debug使用 `x64-Debug`。默认预设启用CUDA，其架构列表需要对应Toolkit支持；无Toolkit时配置 `-DSEIS3D_ENABLE_CUDA=OFF`，不要将编译成功等同于获得CUDA后端。

| 生成内容 | 相对仓库根目录的位置 |
| --- | --- |
| Release / Debug构建树 | `../out/build/x64-Release` / `../out/build/x64-Debug` |
| 程序及运行资源 | `../out/bin/Release` / `../out/bin/Debug` |
| 实验、验证及文档生成 | `../out`下对应子目录 |

## 验证与升级方向

源码提供数值、I/O、采集、后台任务与界面检查。**后端一致、短时稳定、容量可分配、绘图流畅和物理准确是不同证据。** 本轮回归和绘图CPU计时见[界面优化验证](docs/二维界面优化验证.md)；历史精度与边界试验保留其算例范围，见[验证索引](docs/数值方法与验证.md)。

```powershell
# 验证程序必须先构建；以下为本轮相关目标，非完整长时审计。
cmake --build --preset x64-Release --target SeisWaveLab_Curvilinear seis_ui_component_validation seis2d_async_initialization_validation seis2d_segy_material_validation seis2d_normal_grid_preview_validation --parallel 4
ctest --test-dir ..\out\build\x64-Release -R 'curvilinear_2d_(elastic_ui_upgrade|async_initialization|segy_air_mask|normal_grid_preview)$|curvilinear_ui_components' --output-on-failure
```

仍需扩展曲面P/S/Rayleigh定量误差、突变界面反射/透射、空间和时间收敛及具体工区验证；外部Q场、三维Q/PML、多GPU和完整断点续算尚未实现。路线图与试验状态见[科学约定](docs/科学约定与适用范围.md)。

## 文档与开发入口

| 目的 | 入口 |
| --- | --- |
| 实际操作 | [用户指南](docs/用户指南.md)、[二维弹性操作](docs/二维弹性工作台操作说明.md) |
| 单位、坐标、能力与解释边界 | [科学约定与适用范围](docs/科学约定与适用范围.md) |
| 数据导入与复现 | [SEG-Y物性](docs/二维SEG-Y物性模型导入.md)、[模型与波场读写](docs/模型与波场读写.md) |
| 理论、专项与历史证据 | [文档导航](docs/README.md)、[参考文献与引用规范](docs/参考文献与引用规范.md) |
| 开发与发布 | [构建指南](docs/构建指南.md)、[发布流程](docs/发布流程.md)、[文档维护规范](docs/说明文档维护规范.md) |

文档本地链接和生成文件边界可用 `python -B tools/check_repository.py` 检查。历史入口公告归档于[更新摘录](docs/历史说明更新摘录.md)，不重复堆放在操作正文。

## 参考文献

方法背景及已核对书目集中在[参考文献与引用规范](docs/参考文献与引用规范.md)。文献、上游实现与本项目的验证结果分别标识，不借用原论文的精度结论。

数值路线与部分实现参考[CGFD3D](https://github.com/zw-sustech/CGFD3D)；保留源码与来源见[上游说明](third_party/cgfd3d_reference/README.md)。项目许可见[LICENSE](LICENSE)，第三方来源及再分发义务见[THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES.md)。
