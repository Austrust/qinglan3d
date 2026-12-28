# 轻览 3D · Windows、macOS 和 Linux 三维模型查看器

用轻览 3D 打开 STEP、STL 和 SOLIDWORKS 零件及装配体，检查装配关系、测量孔位、查看剖面，或把单个零件导出为 STL。中文界面，模型在本机处理，安装后可以离线使用。

[下载轻览 3D v0.4.0](https://github.com/Austrust/qinglan3d/releases/tag/v0.4.0)　·　[Windows x64](https://github.com/Austrust/qinglan3d/releases/download/v0.4.0/qinglan3d-0.4.0-windows-x64.zip)　·　[Apple 芯片 Mac](https://github.com/Austrust/qinglan3d/releases/download/v0.4.0/qinglan3d-0.4.0-macos-arm64.dmg)　·　[Ubuntu 24.04](https://github.com/Austrust/qinglan3d/releases/download/v0.4.0/qinglan3d_0.4.0_amd64.deb)　·　[Fedora 45](https://github.com/Austrust/qinglan3d/releases/download/v0.4.0/qinglan3d-0.4.0-1.fc45.x86_64.rpm)

新界面将常用命令集中到顶部。点右上角的方向立方体切换视图，拖动左侧结构树的边缘调整宽度。选中零件后，左下角会显示零件名和可复制的三轴尺寸。

[直径和半径](docs/diameter.png) · [三轴间距](docs/xyz.png) · [面积和面间距](docs/face-gap.png) · [测量孔距](docs/measure.png) · [查看剖面](docs/section.png) · [展开装配](docs/exploded.png)

![轻览 3D 中的 QL-32 轴承座，左侧为装配结构和整体尺寸](docs/viewer.png)

## 安装和试用

Windows 和 macOS 包已带运行库，Linux 首次安装可能需要联网下载依赖。启动后点击右侧的 QL-32 轴承座图片即可试用，也可以点击“最近打开”继续查看已有模型。升级会沿用上个正式版的偏好设置和最近文件记录。

### Windows 10 / 11 x64

下载 `qinglan3d-0.4.0-windows-x64.zip`，右键选择“全部解压”，再双击文件夹里的 `qinglan3d.exe`。升级时请解压到新文件夹。移动时保留整个文件夹，主程序需要旁边的读取器、DLL 和资源。要关联模型，右键点击文件，在“打开方式”中选择这个程序。

便携版未做代码签名。建议使用 Windows 10 22H2 或更新的系统，显卡驱动需支持 OpenGL 3.3。中文显示使用系统字体，出现方框时请安装简体中文补充字体。

### macOS 15 或更高版本 · Apple 芯片

双击 `qinglan3d-0.4.0-macos-arm64.dmg`，将“轻览 3D”拖入“应用程序”，再从那里启动。此版本使用本地签名，未经 Apple 公证。如果系统拦截，核实下载来源与校验值后，可在“系统设置 → 隐私与安全性”中为此应用选择“仍要打开”。此包仅支持 Apple 芯片。

### 核对下载

下载 [SHA256SUMS](https://github.com/Austrust/qinglan3d/releases/download/v0.4.0/SHA256SUMS)。在下载目录运行相应命令，核对安装包对应一行的 SHA-256 值。

| 系统 | 命令 |
| --- | --- |
| Windows PowerShell | `Get-FileHash .\qinglan3d-0.4.0-windows-x64.zip` |
| macOS 终端 | `shasum -a 256 qinglan3d-0.4.0-macos-arm64.dmg` |
| Linux 终端 | `sha256sum --check --ignore-missing SHA256SUMS` |

### Fedora 45 x86-64

```sh
sudo dnf install --setopt=install_weak_deps=False ./qinglan3d-0.4.0-1.fc45.x86_64.rpm
qinglan3d --sample
```

该选项仅在本次安装中跳过间接依赖推荐的可选数据包。若桌面缺少中文字体，可安装 `google-noto-sans-cjk-vf-fonts`。卸载用 `sudo dnf remove qinglan3d`。

### Ubuntu 24.04 x86-64

```sh
sudo apt install ./qinglan3d_0.4.0_amd64.deb
qinglan3d --sample
```

部分运行库来自 Ubuntu Universe。若桌面缺少中文字体，可安装 `fonts-noto-cjk` 或 `fonts-wqy-zenhei`。卸载用 `sudo apt remove qinglan3d`。

### 打开自己的模型

按 `Ctrl+O` 或拖入一个模型。**Mac 上将文中的 `Ctrl` 换成 `Command`**，例如 `Command+O` 打开，`Command+Shift+S` 截图。每个窗口显示一个文件。打开大模型时，按 `Esc` 可以取消读取。

Linux 需要 OpenGL 3.3。远程桌面或显卡驱动有问题时，Linux 用户可以试用 `qinglan3d --software --sample` 来启用 Mesa 软件渲染。Mac 使用系统 OpenGL 3.2 Core。

## 用内置轴承座试一遍

1. 在空窗口点击“查看示例装配”，或运行 `qinglan3d --sample`。左侧应列出 27 个零件实例，整体尺寸为 164 × 116 × 112 mm。
2. 点右上方方向立方体的“顶”面，或按 `3` 切到俯视。选择“测量 → 直径/半径”或按 `R`。将鼠标移到底座右上方安装孔的内圆边，确认蓝圈位置后单击。内孔直径 **Ø12 mm**、半径 **R6 mm**，沉孔外圈为 **Ø20 mm、R10 mm**。
3. 按 `B`，依次点右侧上下两孔的内圆边，圆心距应为 **34 mm**。用 `Ctrl+Shift+S` 保存带标注的视口截图。
4. 按 `E`，点右上孔的内圆边，周长为 **37.699 mm**。再点右下孔的内圆边，两孔之间最窄处约 **22 mm**。
5. 按 `S`，点右上孔内外圆之间的环形台阶，面积为 **201.062 mm²**。再点右下孔的同一部位，两环面共面，最近的两点相距约 **14 mm**。绿色和橙色分别表示第一、第二个面。
6. 按 `Home` 复位，按 `C` 打开剖切，再按 `2` 看右视图。单击轴或轴套的剖面可查看该零件尺寸。按 `M` 可在当前剖面上测量。
7. 按 `Home` 再按 `X`，拖动滑块查看零件的相对位置。“收拢”会恢复原始装配位置。

## 常用操作

| 操作 | 鼠标或快捷键 |
| --- | --- |
| 旋转 | 左键在模型上按下并拖动，绕按下时指向的可见表面点旋转。小圆环标出支点，拖过其他零件也不会换点。没点到面时绕模型原点 `(0, 0, 0)` 旋转 |
| 平移、缩放 | 中键、右键或 `Shift` 加左键拖动平移。滚轮围绕指针缩放 |
| 选取、聚焦 | 单击零件，双击聚焦。`F` 适合窗口，`Shift+F` 聚焦选中件，`Home` 复位 |
| 标准视图 | 点方向立方体的面或左下角的坐标轴端点切换方向。点小房子或按 `0` 回到等轴测，保留剖切和选中件。`1` 正视，`2` 右视，`3` 俯视，`4` 后视，`5` 左视，`6` 仰视 |
| 结构树 | 拖动侧栏右边缘调宽，`Tab` 显隐侧栏，`Ctrl+F` 搜索。点眼睛图标切换零件或整组的可见性 |
| 查看尺寸 | 选中零件后，左下角显示名称及沿模型三轴的包围盒尺寸。拖选数值后按 `Ctrl+C` 复制。取消选择可查看整体尺寸 |
| 检查装配 | `H` 隐藏选中件，`I` 隔离，`A` 显示全部，`X` 爆炸视图 |
| 显示 | `W` 轮换着色带边、着色、线框和透视内部，`G` 切换网格，`D` 切换深色视口 |
| 测量 | `M` 两点 XYZ，`E` 选边，`S` 选面，`R` 直径和半径，`B` 圆心距，`Backspace` 撤回上次选择 |
| 剖切、分割、导出 | `C` 剖切，`P` 分割，`Ctrl+Z` 撤销分割，`Ctrl+S` 导出选中件为二进制 STL |
| 其他 | `Esc` 依次清空测量选择、关闭工具、取消选中。`F1` 查看快捷键，`Ctrl+R` 重新读取 |

### 量尺寸

| 想量什么 | 操作与读数 |
| --- | --- |
| 两点沿各轴的间距 | 按 `M`，依次点两个位置。只显示模型坐标系下的 ΔX、ΔY、ΔZ 绝对值，转动视角或调换顺序不会改变读数。红、绿、蓝分别对应 X、Y、Z。蓝色小圆点预示吸附位置，按住 `Shift` 临时反转吸附 |
| 边长、边与边的间距 | 按 `E`，点一条直边或曲边看长度，再点另一条边看最短间距 |
| 面积、面与面的间距 | 按 `S`，点一个面看面积，再点另一个面看最短间距。可以转动模型再选第二个面 |
| 边到面的间距 | 在测量栏的下拉菜单选择“边到面”，先点边，再点面 |
| 直径、半径 | 点“直径/半径”或按 `R`，单击圆边、圆弧、孔壁或圆柱面。选边或选面时，识别出的圆尺寸也会显示在第二行。若网格无法识别，可在“更多”中选“三点定圆”，沿同一圆周点三个分散的点 |
| 圆心距 | 按 `B`，依次点两条圆形轮廓线，以确定两个圆心的位置 |
| 角度、垂距 | 从测量栏的下拉菜单选择“三点角度”（第 2 点为顶点），或“点到平面”（先点起点，再点目标面），垂距按所选三角面延展出的无限平面计算 |

选边或选面时，先看鼠标下的蓝色高亮，确认选取范围后再单击。两个对象之间的连线标出完整边或面范围内的一对最近点，第二行显示这对点的三轴间距。直边和平面还会显示平行、垂直或夹角等关系。右侧复制按钮会复制完整读数，`Backspace` 保留第一次选择，方便换第二个对象。剖切时仍按整条边或整个面测量，临时填充的截面可用于选点。

**读数精度**　标有“CAD 源几何”的边长和面积由 Open CASCADE 根据原始曲线和裁剪面计算，孔洞已扣除。标有 `≈` 的边长、面积和最短间距来自预览网格。SOLIDWORKS 使用保存的显示面。STL 等没有面分组的网格会合并共享边的共面三角形。没有原始边分组时，程序可识别连通直段和完整圆轮廓，其他曲边可能只选中一段。

CAD 文件中可识别的圆、圆弧和圆柱直接使用原始半径。SOLIDWORKS 显示网格可拟合完整圆边，以及法线和位置足以确定半径的圆柱面。拟合和三点定圆结果标有 `≈`。两点坐标和剖面读数也受网格精度影响。选择“文件 → 切换到精细曲面”可重新读取 CAD 模型。加工和公差判断请用原始设计数据复核。

带长度单位的模型按毫米导入，尺寸栏可换算为厘米、米或英寸。STL 等缺少单位信息的文件默认显示原数值，选择“假定为”只指定含义。导出的 STL 保留模型原坐标数值，不存单位，切换显示单位不会缩放导出结果。

### 分割并保留零件

选中一个零件，按 `C`，选择 X、Y 或 Z 轴。拖动滑块或输入模型坐标并回车，点击“沿面分割”将它切成两件并封口。分割要求网格闭合、面方向一致，且剖面穿过实体。开口曲面可以直接剖切查看，并关闭“填充”。对于同一网格中互不相连的部分，按 `P`，选择“按连通体拆分”。

分割结果只保留在当前窗口。**切换文件、重新读取或退出前，逐件选中要保留的结果并按 `Ctrl+S` 导出。** 导出保留原始装配位置，忽略爆炸位移。仅打开剖切视图时，导出的仍是完整选中件。程序不会回写源 CAD 文件。

## 文件兼容性

| 格式 | 读取范围 |
| --- | --- |
| STEP / STP、STPZ / STEPZ | 读取实体、曲面、装配层次、重复实例和可用颜色。压缩包支持单个 STEP 模型的 ZIP 或 gzip |
| IGES / IGS、BREP / BRP、FCStd | IGES 和 Open CASCADE BREP 支持有面的几何。FreeCAD 预览已保存的可见 BREP，特征筛选和装配位置可能不完整 |
| SLDPRT、SLDASM | 直接读取 SOLIDWORKS 保存的三维显示网格、实例位置和可用颜色，无需安装 SOLIDWORKS。版本、配置和保存选项影响兼容性 |
| STL | 支持二进制和 ASCII，提取可见特征边 |
| OBJ、PLY、3MF、GLB、glTF、DAE、FBX、3DS、OFF、DXF、X3D | 查看网格、可读取的线段和基础颜色。OBJ 的 MTL、glTF 的 BIN 应放在模型目录或子目录中。暂不显示纯点云、贴图和动画 |
| EP | 按文件内容尝试识别 STEP、STL、IGES、BREP、GLB 等已有格式。未知的专有 EP 需要确认生成软件和样本 |

SOLIDWORKS 装配缺少内嵌网格时，程序会尝试同目录下同名的 SLDPRT，并提示可能存在配置差异。看到缺件提示时，请补齐引用零件，或在源软件中保存显示数据、导出 STEP。轻览 3D 不编辑参数化特征。eDrawings 的 EPRT、EASM 和 EDRW 请先从源软件导出 STEP 或 STL。

## 缓存与命令行

配置目录下的 `qinglan3d/settings.ini` 保存最近打开的 10 个路径和视图偏好。缓存目录下的 `qinglan3d/models/` 保存预览几何。Linux 和 macOS 默认使用 `~/.config` 与 `~/.cache`。Windows 默认使用 `%LOCALAPPDATA%` 和当前用户的 Internet 缓存目录，移动或删除便携包时这些数据会保留。三个系统都可用 `XDG_CONFIG_HOME` 和 `XDG_CACHE_HOME` 指定其他位置。

选择“最近 → 清空最近记录”可移除路径，选择“文件 → 清除预览缓存”可清理预览几何。缓存总量目标为 512 MiB，单项超过 256 MiB 时不保留。SLDASM、OBJ 和 glTF 等可能依赖外部文件的格式每次重新读取。

以下命令用 `qinglan3d` 代表主程序。macOS 可使用 `"/Applications/轻览 3D.app/Contents/MacOS/qinglan3d"`，Windows 在解压目录中使用 `./qinglan3d.exe`。Windows 版是图形程序，读取输出时可通过管道传给 PowerShell 的 `Out-String`。

```sh
qinglan3d --inspect --sample                  # 输出 JSON 摘要，无需图形桌面
qinglan3d --parts --no-cache "零件.SLDPRT"  # 列出实例与尺寸，跳过预览缓存
qinglan3d --fine --refresh "轴承座.step"     # 以精细模式重新读取
qinglan3d --trace --sample --snapshot view.png
```

截图需要图形桌面和未占用的 PNG 文件名。`--trace` 中的 `load_ms` 是读取模型或缓存的耗时，`first_frame_ms` 包含第一帧三维绘制完成前的时间。命令行直接打开文件时从程序进入主函数起计时，在已有窗口打开时从发起读取起计时。

## 从源码构建

编译使用 C++17、GTK 3、OpenGL、Open CASCADE 及 Assimp。Python 用于测试和打包。在源码根目录中执行与系统对应的命令。

默认构建正式版。开发测试时可在独立的构建目录中启用 `-DQL_PREVIEW=ON`，将偏好、最近文件和模型缓存保存在 `qinglan3d-preview` 目录下。正式打包请使用全新的构建目录，或显式设置 `-DQL_PREVIEW=OFF`。

### Windows · MSYS2 UCRT64

安装 Windows 版 Python 3.12（含 `py.exe` 启动器）和 MSYS2，在 UCRT64 终端执行。命令会自动获取 Python 路径。完整依赖清单见 [Windows 构建流程](.github/workflows/windows.yml)。

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,binutils,cmake,ninja,pkgconf,gtk3,libepoxy,librsvg,glm,libarchive,pugixml,assimp,opencascade,tbb,zlib}
PY="$(cygpath -u "$(py.exe -3.12 -c 'import sys; print(sys.executable)' | tr -d '\r')")"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXE_LINKER_FLAGS=-s \
  -DPython3_EXECUTABLE="$(cygpath -m "$PY")"
cmake --build build -j4
cmake -S packaging/cad-runtime -B runtime -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build runtime --target portable -j4
PATH="$PWD/runtime:$PATH" ctest --test-dir build --output-on-failure
"$PY" -X utf8 packaging/windows/package.py --prefix "$(cygpath -m /ucrt64)" --runtime runtime
```

发布包使用与 MSYS2 对应的 OCCT 7.9.3 和 TIFF 4.7.2。`portable` 目标从已固定校验值的源码重建 `libTKService.dll` 和 `libtiff-6.dll`，去掉视频、VR 和多余的图像编码器。若系统库已升级，可跳过两条 `runtime` 构建命令，直接运行 `ctest --test-dir build --output-on-failure`，打包时省略 `--runtime runtime`，使用原版 DLL。分发前请复核依赖与许可。

### macOS · Apple 芯片

安装 Xcode 命令行工具及原生 Homebrew 后执行。下面的步骤与 [macOS 构建流程](.github/workflows/macos.yml) 使用同一套打包和验证脚本。

```sh
brew install cmake ninja pkgconf gtk+3 libepoxy librsvg glm opencascade tbb assimp pugixml libarchive
prefix=$(brew --prefix)
occt=$(brew --prefix opencascade)
archive=$(brew --prefix libarchive)
export PKG_CONFIG_PATH="$archive/lib/pkgconfig:$prefix/lib/pkgconfig"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DCMAKE_PREFIX_PATH="$occt;$archive;$prefix" -DCMAKE_BUILD_RPATH="$occt/lib;$archive/lib;$prefix/lib" \
  -DCMAKE_EXE_LINKER_FLAGS=-Wl,-headerpad_max_install_names
cmake --build build -j4
ctest --test-dir build --output-on-failure
python3 -B packaging/macos/package.py
python3 -B packaging/macos/smoke.py --dmg dist/qinglan3d-*-macos-arm64.dmg
python3 -B packaging/macos/smoke.py --app 'dist/轻览 3D.app'
```

### Fedora 45

```sh
sudo dnf install --setopt=install_weak_deps=False rpm-build redhat-rpm-config \
  gcc-c++ make cmake ninja-build pkgconf-pkg-config python3 gtk3-devel \
  libepoxy-devel glm-devel mesa-libGLU-devel librsvg2-devel opencascade-devel \
  assimp-devel tbb-devel libarchive-devel pugixml-devel zlib-ng-compat-devel desktop-file-utils
python3 packaging/package.py --format rpm -j4
```

脚本先生成源码包，再用 `rpmbuild` 在临时目录解包、编译、运行 CTest，最后检查 RPM 内容摘要。只想编译试用时，可以用下方的 CMake 和 CTest 命令。

### Ubuntu 24.04

```sh
sudo apt install build-essential cmake pkg-config python3 libgtk-3-dev libepoxy-dev \
  libglu1-mesa-dev libglm-dev librsvg2-dev libocct-data-exchange-dev libocct-visualization-dev \
  libassimp-dev libtbb-dev libpugixml-dev libarchive-dev zlib1g-dev desktop-file-utils
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_SKIP_RPATH=YES
cmake --build build -j4
ctest --test-dir build --output-on-failure
build/qinglan3d --sample
python3 packaging/package.py --format deb
```

### 验证和分发

安装包、源码压缩包和 SHA-256 校验文件保存在 `dist/`。只生成源码包可用 `python3 packaging/package.py --format source`。测试解包版本时，保留两个可执行文件与资源目录的相对位置。Ubuntu 下可以把主包和缺少的运行库用 `dpkg-deb -x` 解至同一空目录，将 `packaging/run-local.sh` 复制到该目录下，与 `usr/` 同级，然后运行 `sh run-local.sh --sample`。

自动测试包含示例装配两档精度分割、测量、视图、导入、缓存恢复和异常输入。可在图形桌面运行 `python3 tests/benchmark.py assets/QL-32.step` 复测重新读取和缓存打开，每种默认 5 次。每次启动新进程，测试使用单独的缓存目录。`--exe` 可指定解包后的程序。

第三方许可与格式资料见 `packaging/copyright` 和 `packaging/SW-NOTICES.txt`。Linux 安装后可在 `/usr/share/doc/qinglan3d/` 查阅。Windows 包提供 `MSYS2.txt` 和 `share/licenses/`。Mac 用户可右击应用选择“显示包内容”，查看 `Contents/Resources/Licenses/THIRD-PARTY.txt` 及各组件的许可文件。
