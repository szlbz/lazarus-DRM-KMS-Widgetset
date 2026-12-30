# drmkms Widgetset

LCL CustomDrawn 后端的 DRM/KMS 直写版本。运行在 Linux 控制台（VT）上，不经过 X11/Wayland，不链接 libdrm、libinput、cairo 或 EGL。

> 本文是操作手册：编译、运行、控件覆盖、验证记录。
> 想了解**为什么这样实现**、**踩过哪些坑**、**代码从哪来**、**怎么打补丁**，看 [`docs/`](docs/README.md)。

## 结构

| 单元 | 职责 |
|---|---|
| `drmkmscore.pas` | 裸 ioctl 枚举 connector/encoder/CRTC，建 dumb buffer，mmap，SETCRTC 呈现 |
| `drmkmsinput.pas` | 直接读 `/dev/input/event*`，把 evdev 事件排队 |
| `customdrawn_drmkmsproc.pas` | 每窗体状态 + timerfd |
| `customdrawnobject_drmkms.inc` | 事件循环、键鼠分发、帧缓冲合成 |
| `customdrawnwsforms_drmkms.inc` | 窗体创建/销毁/位置/可见性 |
| `customdrawnwinapi_drmkms.inc` | 字体、剪贴板、坐标与系统度量 |
| `customdrawnlclintf_drmkms.inc` | LCLIntf 桩 |

控件层沿用 CustomDrawn，因此 Button/Edit/Memo/ListBox/ComboBox/TreeView/PageControl/Menu 等常规控件均由 LCL 自绘，不需要系统控件库。

本目录**只保留 DRM/KMS 一条后端分支**。派生时从 CustomDrawn 一起带过来的 android / cocoa / win32(win/wince) / x11 后端副本（`customdrawn*_android|win|cocoa|x11.inc`、`customdrawn_{android,cocoa,x11,win}proc.pas`、`cocoagdiobjects.pas`、`cocoautils.pas`、`wincallback.inc`、`android/` 目录）以及 `customdrawndefines.inc` 里的后端自动选择逻辑已全部删除，条件编译只剩 `CD_DRMKMS`。`lcl/interfaces` 下其他 widgetset（gtk2、qt5 等）属于 Lazarus 自身，不在本目录范围内，未改动。

## 编译（Windows 交叉到 Linux）

支持 x86_64、aarch64、riscv64、loongarch64、mips64el，命令只有 `--cpu` 不同：

```bash
LAZ="C:/111/lazarus/lazbuild.exe"
PROJ="C:/111/lazarus/lcl/interfaces/drmkms/demo/drmkms_gui_demo.lpi"

"$LAZ" -B -r --cpu=x86_64      --os=linux --ws=drmkms "$PROJ"
"$LAZ" -B -r --cpu=aarch64     --os=linux --ws=drmkms "$PROJ"
"$LAZ" -B -r --cpu=riscv64     --os=linux --ws=drmkms "$PROJ"
"$LAZ" -B -r --cpu=loongarch64 --os=linux --ws=drmkms "$PROJ"
"$LAZ" -B -r --cpu=mips64el    --os=linux --ws=drmkms "$PROJ"
```

产物按架构命名：`demo/drmkms_gui_demo-<cpu>-linux`。

改了后端源码后若出现 `(1026) Compilation raised exception internally`，或者报 `Identifier idents no member "LCLForm"` 一类"记录字段不见了"的错误，先删掉该架构的单元输出再编：`rm -rf lcl/units/<cpu>-linux/drmkms demo/lib/<cpu>-linux`。症状来自中断的编译留下的半成品 `.ppu`，与源码无关；删掉后五种架构都能干净链接。

## 架构适配

- 所有 Linux syscall 编号取自 FPC RTL 的 `syscall_nr_*` 常量，不做 CPU 硬编码；aarch64/riscv64/loongarch64 走 asm-generic 编号。
- DRM ioctl 结构体按内核 `include/uapi/drm/drm_mode.h` 对齐（`drm_mode_modeinfo` 68 字节、`drm_mode_get_connector` 80 字节、`drm_mode_create_dumb` 32 字节），ioctl 的 size 编码由 `SizeOf()` 自动得出，各架构一致。
- ioctl 请求号的 `_IOC` 方向位按平台拼：asm-generic（x86_64、aarch64、riscv64、loongarch64）是 `NONE=0/WRITE=1/READ=2`、方向位在第 30 位；mips 与 powerpc 是 `NONE=1/WRITE=4/READ=2`、方向位在第 29 位。本后端只用 `_IOWR`，两种编码恰好同值（`3 shl 30 = 6 shl 29 = $C0000000`），所以 mips64el 不需要改请求号；若将来加 `_IOR`/`_IOW`，必须用 `DRM_IOC_READWRITE`/`DRM_IOC_DIRSHIFT` 这两个常量，不能写死位移。
- 仅支持 64 位目标（上述五种 CPU 对应的 ABI 均为 LP64）。

注册点：`lcl/lclplatformdef.pas`（`lpDRMKMS`）、`lcl/interfaces/lcl.lpk`（`LCLWidgetType=drmkms`）、两个 Makefile.fpc。

## 运行

DRM/KMS 直写要求独占 DRM master，不能与桌面会话同时运行。最简单的用法是 `drmkms-run.sh`：它临时停止显示管理器、运行程序，退出（含 Ctrl+C）后自动恢复桌面。

```bash
# 从桌面终端、SSH 或文本 VT 执行都可以
./drmkms-run.sh                                 # 自动选择当前架构的 demo
./drmkms-run.sh /path/to/your_drmkms_app        # 运行自己的程序
DRDEMO_PAGE=1 ./drmkms-run.sh                   # 指定起始页（0基础 1工控 2数据库 3绘图）
```

脚本按执行环境自动分两条路径：

- **桌面终端**（检测到 `DISPLAY`）：把「停显示管理器 → 运行程序 → 恢复桌面」整体交给一个 systemd 瞬态单元（`drmkms-demo-run`）执行。停 gdm3 会终止桌面会话和终端，但单元独立存活，屏幕变黑后程序直接接管显示。退出用程序菜单「文件→退出」，或切到文本 VT（Ctrl+Alt+F3）执行 `./drmkms-stop.sh`。日志在程序同目录 `drmkms_demo.log`。
- **SSH / 文本 VT**（无 `DISPLAY`）：前台运行，Ctrl+C 退出并自动恢复桌面。

两个坑（均已实测踩过）：

1. **LANG 必须传进单元**：systemd 服务环境没有 locale 时，fontconfig 对 `lang=zh` 的匹配不再优先 CJK 字体（Debian 上返回 NotoSans-Regular），中文全部渲染成方框。脚本用 `--setenv=LANG=` 转发调用方的 LANG（缺省 `zh_CN.UTF-8`）。
2. 旧版「不要在桌面终端里执行」的限制已由 systemd 单元解除；终端会随桌面一起消失，属正常现象。

脚本支持 gdm3 / lightdm / sddm；若使用其他显示管理器，按文件内注释修改 `DM` 列表即可。

手动方式（效果相同）：

```bash
sudo systemctl stop gdm3        # 或 lightdm / sddm
sudo ./drmkms_gui_demo-x86_64-linux
sudo systemctl start gdm3       # 结束后恢复桌面
```

权限要求：`/dev/dri/cardN` 可读写（root 或 video 组），或回退通道下 `/dev/fb0` 可读写（root 或 video 组）；`/dev/input/event*` 可读（root 或 input 组）。程序会获取 DRM master 并设置 connector 首选模式；退出时 DROP_MASTER。

输出通道：优先 DRI/KMS（打开 `/dev/dri/card0..15`）；没有可用 KMS 设备时自动回退 `/dev/fb0`（要求 32bpp、RGB 各 8 位），启动日志会打印 `DRM: using /dev/fb0 (fbdev 800x480 bpp=32 rgb=16/8/0)`。fbdev 通道下不要与 Xorg（fbturbo）/桌面会话共用 fb0，否则鼠标移动会闪回桌面画面——请停显示管理器后在控制台 VT 独占运行。详细机制与性能优化见 [`docs/06-fbdev渲染通道与性能优化.md`](docs/06-fbdev渲染通道与性能优化.md)。

呈现方式：直接写入 SETCRTC 正在扫描的 front framebuffer（单缓冲）。不使用 `ModeValid=0` 的 SETCRTC 翻转——vmwgfx 等驱动会以 EINVAL 拒绝，导致黑屏。

## 合成与自绘边框

KMS 控制台上没有窗口管理器，边框、标题栏和三个标准按钮（最小化 / 最大化 / 关闭）都由 widgetset 自己画：

- 弹出层（菜单下拉、下拉框列表都是 `TCDPopUpMenuForm`）按原生菜单的模态约定处理：打开新的先关旧的；同一菜单项点第二次收起；点击弹窗之外（含拖动/最大化/关闭窗体时）一律关闭；客户端区域的点击被吞掉，标题栏和菜单条的点击放行。点击的「抬起」永远不触发关闭——否则打开下拉的那次按下会在 100ms 后被自己的抬起关掉。
- 弹窗识别用 `LCLForm.ClassNameIs('TCDPopUpMenuForm')`（该类在 CustomDrawnWSMenus 的 implementation 里，直接引用会循环 uses）；命中测试 `DRWindowAt` 弹窗优先，避免被提升过的属主窗体挡住下拉。
- `ClientToScreen` 必须加 `WI.MenuHeight`：自绘菜单条占据客户区顶部 26px，漏加会让下拉框列表锚在组合框顶部而不是底部。

- 每个窗体对应一块离屏 `TLazIntfImage`（`RenderForm` 把 LCL 控件画进去），合成时按 Z 序把客户区图像逐行 `Move` 到屏幕图像，**X 偏移必须带上 `WI.Left`**。
- 桌面底色 `(96,112,128)`、标题条（激活 `(58,92,140)` / 非激活 `(196,199,204)`）、按钮面 `(240,240,240)`、任务栏和鼠标光标，全部用 `DRImageFillRect` 直接写显存图像（BGRA 字节），**不经过 `ScreenDC`**。
- 原因：本后端的 `TLazCanvas` 会残留 `WindowOrg`（CustomDrawn 画控件时设置，用完不还原），之后所有 canvas 填充/画线整体偏移；同时它的 FPColor 路径无法正确回传 RGB（实测 `(96,112,128)` 画成 `(112,96,255)`、标题条画成纯黑）。绕开画布既保证颜色精确，也保证位置精确。
- 只有文字仍走 FreeType（`WLDualTextOut`），它直接写 `ACanvas.Image`，不受 `WindowOrg` 影响；`Y` 是**基线**坐标。
- 窗体位置在 `SetBounds` / `ShowHide` / 绘制前统一用 `DRAdjustWindow` 校正：标题条必须留在屏内（否则三个按钮点不到），窗体比屏幕大时按屏幕缩小，右/下边界不越界。
- 整窗（含标题条）最后再描一圈 1px 边框，用标题条颜色：没有这条线，客户区和桌面之间没有分界，小对话框看上去就是一块浮着的白矩形。
- 标题条按钮按 `BorderStyle` / `BorderIcons` 决定：`bsSizeable` 才画最小化、最大化，`bsDialog` / `bsSingle` 只画关闭（与系统消息框一致）；被隐藏的按钮矩形清零，命中测试因此点不到。
- 鼠标光标是软件合成的**标准箭头指针**（`DRCursorArrow`，12x19，与 X11/Windows 的 `left_ptr` 同形：1px 黑边 + 白芯，其余像素透明，不挖矩形块）。热点在箭尖，即 evdev 报的坐标点，所以视觉位置与命中测试、拖动窗口时的抓取点完全一致。

## 组合框下拉框

下拉列表是独立的小窗体（`TCDPopUpMenuForm`，`BorderStyle=bsNone`，无标题条），由 `TCDComboBox.MouseUp` 调 `LCLIntf.ShowSelectItemDialog` 弹出，锚点是控件左下角的**屏幕**坐标：

- `TCDWidgetSet.ClientToScreen` 必须对**控件句柄**也有效（不只是窗体句柄）：沿 `Left/Top` 把父链累加到窗体，再换成窗体在帧缓冲里的 `WI.Left/Top`。早先只处理窗体句柄，控件查询直接返回 False，`ClientOrigin` 变成 `(0,0)`，下拉框就贴到屏幕左上角。
- 宽度取控件宽度（`CDSelectItemWidth`，由 `TCDComboBox.MouseUp` 在弹出前写入）：`ShowSelectItemDialog` 的接口只有 items 和锚点，没有尺寸，按文字排出来的宽度会比控件窄，看起来像飘在外面；现在下拉框与控件同宽、左边缘对齐。

## 自绘主菜单条

KMS 控制台上没有窗口管理器，`TMainMenu` 没有系统菜单栏可挂，所以菜单条也由 widgetset 自己画（`customdrawnobject_drmkms.inc` 的 `DRUpdateMenuGeometry` / `DRDrawMenuBar` / `DRMenuBarItemAt` / `DRPopupSubMenu`）：

- 高度固定 `DRM_MENU_HEIGHT = 26`，画在客户区上方、标题条下方；`TDRMWindowInfo.MenuHeight` 一栏由此变成窗口几何的一部分，客户区图像整体下移这么多像素。
- 所有鼠标坐标都要减 `MenuHeight` 才和 LCL 的客户区一致（`CallbackMouseDown/Up/Move`），漏掉这一处就是"点得到、位置错"。
- 文字用 `WLDualTextOut` 直接写像素，先 `DeleteAmpersands`：`文件(&F)` 画成 `文件(F)`，`&` 不出现，字母下划线不画（本后端没有下划线字体度量）。
- 悬停用 `HoverMenuIndex` 记录命中项，只重画菜单条那一行（`#CCE8FF`）；点击后把该 `TMenuItem` 的子项复制进一个复用的 `TPopupMenu`，再走 LCL 的 `Popup(X, Y)`，由 `customdrawnwsmenus.pas` 画下拉框——宽度不小于标题条本身，条目右侧追加 `ShortCutToText` 的快捷键文字（`Ctrl+N` 等）。
- 下拉框只是另一个 `TCDPopUpMenuForm`，点击条目走正常的 `TMenuItem.Click`，所以 `OnClick` 与快捷键两条路径完全一致。

窗口内边距、命中测试、`SetBounds` 与最大化时的可用高度都以 `MenuHeight` 为参数；`MenuHeight = 0`（无 `TMainMenu` 的窗体）时行为与之前完全相同。

## 演示程序

`demo/drmkms_gui_demo.lpr`（源码 `demo/wlgui_main.pas`、`demo/wlgui_sqlite.pas`）是六页综合演示，UI 全部用代码构建，不依赖 `.lfm` 设计器：

| 页 | 内容 |
|---|---|
| 基础控件 | Edit（含内置中文输入）、Button、Memo、ListBox、ComboBox、GroupBox/CheckBox/RadioButton、ProgressBar、TrackBar |
| 工控面板 | 3 个 240° 仪表（`DrawGauge`：刻度、指针、数字读数）、4 个 LED、报警列表、采集日志、启动/停止、采集周期下拉框；数据是正弦+随机噪声，超过限值写报警，每 10 拍归档进 SQLite |
| 数据库 | SQLite3 增删改查：新增 / 更新 / 删除 / 刷新 / 清空表 / 归档采样，选中行回填到编辑框 |
| 绘图 | 240 点滚动趋势曲线（网格、坐标轴、当前值标记）、基本图形与文本/填充演示 |
| 扩展控件 | TTreeView（多级节点）、TListView（vsReport 四列）、TCalendar、TStringGrid，以及文件 / 颜色 / 字体 / 任务 / 悬浮提示五个对话框 |
| 控件总览 | 40 个 LCL 自带可视控件按 6 列网格逐一实例化，每个格子只放一个控件，缺哪一项一眼可见 |

- 仪表、LED、趋势、图形全部画在 `TPaintBox.OnPaint` 里，只用 `Line` / `Rectangle` / `Ellipse` / `TextOut`（CustomDrawn 没有可靠的 Arc/Pie）。
- SQLite 不链接系统库：`demo/wlgui_sqlite.pas` 自己 `dlopen` `libsqlite3.so.0` 并绑定 12 个入口（交叉编译环境下 `sqlite3` 单元要 `-lsqlite3`，`sqlite3dyn` 的 `InitializeSqlite` 参数语义又是版本后缀，都不好用）。
- `DRDEMO_PAGE=n` 指定启动页（0 基础控件 / 1 工控面板 / 2 数据库 / 3 绘图 / 4 扩展控件 / 5 控件总览），`DRDEMO_ACTION=open|save|color|font|hint|task` 让程序自己按下对应按钮，二者配合便于无输入设备时脚本化截图。
- 底部状态条拆成左右两个面板：左边是最近一次操作的结果（"已更新记录 ID=5"），右边是定时器每拍刷新的实时值——两者分开，定时器不会把操作反馈擦掉。

### 运行时改文字要用面板，不要用 TStaticText

`TStaticText` 由 widgetset 注入的子控件绘制（`TCDIntfStaticText`），而 `InjectCDControl` 只在创建句柄时把 LCL 的 `Caption` 拷贝一次，之后没有任何同步路径，于是运行期赋值的标签会一直显示第一次的字。修法分两层：

- `TCDIntfStaticText.PrepareControlStateEx` 现在每次绘制都从 `LCLControl.Caption` 取文字（`customdrawnprivate.pas`）。
- 但仍不建议把**每秒都在变**的文字放在 `TStaticText` 上：`TStaticText` 的缓存图像只在自身 `InvalidateCount > 0` 时重建，实测跟不上定时器。状态行、测量值这类用 `TPanel`（面板每帧都按 LCL 的 `Caption` 重画），静态标题才用 `TStaticText`。

## 控件覆盖（控件总览页）

LCL 的可视控件分两类，后端要做的事完全不同：

- **自绘型**：控件自己在 `Paint` 里画（`TCustomGrid` 家族、`TMemo`、`TCustomCalendar`、全部 `TGraphicControl`）。后端只要有能用的 `TCanvas` 就够，`TLabel` / `TImage` / `TPaintBox` / `TShape` / `TBevel` / `TSplitter` / `TSpeedButton` / `TLabeledEdit` / `TStringGrid` / `TDrawGrid` / `TDBGrid` 都属于这一类，无需任何 widgetset 类。
- **委托型**：控件不画也不处理输入（`TCustomListView`、`TCustomTreeView`、`TCustomScrollBar`、标准对话框），必须由后端提供整套绘制与交互。这一类是缺口的唯一来源。

演示程序第 6 页把 40 个控件逐一实例化（每个都在 `try/except` 里创建并挂父窗口，失败只标红该格并把 `CENSUS-FAIL` 写进 stderr，不会拖垮整页），x86_64 实机结果：**40 个全部创建并绘制成功，0 失败**。覆盖清单：`TButton` `TBitBtn` `TSpeedButton` `TCheckBox` `TRadioButton` `TToggleBox` `TEdit` `TMemo` `TSpinEdit` `TFloatSpinEdit` `TUpDown` `TLabeledEdit` `TComboBox` `TListBox` `TCheckListBox` `TScrollBar` `TTrackBar` `TProgressBar` `TStaticText` `TGroupBox` `TRadioGroup` `TCheckGroup` `TShape` `TBevel` `TPaintBox` `TImage` `TSplitter` `TPairSplitter` `TScrollBox` `TTabControl` `TStringGrid` `TDrawGrid` `TDBGrid` `TColorBox` `TColorListBox` `TPageControl` `THeaderControl` `TLabel` `TPanel` `TCalendar`，另有第 5 页的 `TTreeView` / `TListView` / 文件·颜色·字体·任务对话框与 `THintWindow`。

这一轮排查同时修掉三个真实后端缺陷（都不是演示程序的问题）：

1. **字体枚举缺失**：`EnumFontFamiliesEx` 原来直接 `Result := 0`，于是 `Screen.Fonts` 为空 —— 字体对话框、`TFontComboBox`、任何字体选择器全是空白。现在走 `fc-list --format=%{family}`，按行/逗号切开、排序去重后逐个回调（`customdrawnwinapi_drmkms.inc`），缓存一份供后续查询。
2. **标准光标返回 0**：`CreateStandardCursor` 没有实现，LCL 收到 0 就回退去 LCL 资源包里取 `cur_N` 图标，而普通程序并不链接这些资源，于是任何带非默认 `Cursor` 的控件（`TSplitter`、`TPairSplitter`、`TPageControl` 分页拖动）第一次显示就抛 `EResNotFound: cur_2` 并终止进程。现在返回一个非零伪句柄（形状无用，因为后端画的是固定箭头），LCL 认定"已处理"，不再找资源。
3. **滚动条参数无人推送**：`TCDWSScrollBar.SetParams` 的函数体整段被注释掉，`TCDScrollBar` 停在自己的默认值上（垂直、0..100），`Kind` 也因为它与 `TScrollBar` 的默认值同为 `sbHorizontal`、`SetKind` 根本不会被调用而永远不生效。现在 `SetParams` 把 `Min/Max/PageSize/Position/Kind` 推给注入控件，并在首次注入后主动补一次（默认值不会触发属性 setter）。

`THintWindow` 不需要自己的 widgetset 类：它继承 `TCustomForm`，靠窗体注册就能创建并绘制（黄色背景、无边框、按 `CalcHintRect` 定尺寸），演示页第 5 页的"悬浮提示"按钮直接 `ActivateHint` 验证过。

`TTreeView` 不注册 widgetset 类是对的：LCL 自己做全部绘制（节点缩进、展开箭头、选中条、水平滚动条），复选框走 `StateImages`，热跟踪走 `HotTrack`。

`TListView` 由后端绘制，已实现 `vsReport` 列头（凸起单元格 + 排序三角）、多列文本裁剪、网格线、复选框（`Checkboxes` + `TListItem.Checked`）、`RowSelect`、`HotTrack` 高亮、`vsIcon`/`vsSmallIcon` 网格布局、点列头切换排序（`OnCompare` 仍由 LCL 执行）。

**仍未实现**（`RegisterXxx` 返回 `False`，控件本身不会崩，只是没有界面）：`TPreviewFileDialog`、`TCalculatorDialog`、`TCalendarDialog`、`TShellTreeView`/`TShellListView`、`TTrayIcon`（裸控制台没有托盘区）。`TOpenPictureDialog`/`TSavePictureDialog` 继承 `TOpenDialog`，随文件对话框一起可用（只是没有图片预览）。

## 诊断：帧缓冲转储

`DRMKMS_DUMP=<路径前缀>` 会让程序把前 6 帧以 P6 PPM 写到 `<前缀>-1.ppm`…，同时在 stderr 打印屏幕尺寸、鼠标坐标和每个窗体的 `left/top/宽/高/边框高/图像尺寸/按钮矩形`。加 `DRMKMS_DUMP_FRAMES=N` 可以继续抓取，6 个文件名循环覆盖，留在磁盘上的永远是最新的 6 帧 —— 输入法测试要在按键之后才能看到画面，靠的就是它：

```bash
sudo env DRMKMS_DUMP=/tmp/frame DRMKMS_DUMP_FRAMES=60 ./drmkms_gui_demo-aarch64-linux
# 退出后：/tmp/frame-1.ppm…frame-6.ppm 是最新 6 帧
```

拍照看屏幕会受到色偏、透视和曝光影响；转储拿到的是精确像素，定位颜色/坐标类问题比截图可靠。

## 验证记录

- Windows 交叉编译：x86_64 / aarch64 / riscv64 / loongarch64 四架构全部通过。
- x86_64 实机（VMware 虚拟机，Ubuntu 1280x800）：停止 gdm3 后，资源枚举、模式选择、dumb buffer、ADDFB、SETCRTC 全部成功，程序进入主循环持续运行。1280x800 屏小于 1140x840 的窗体，`DRAdjustWindow` 把窗体压到 1140x770 并把标题条留在屏内（转储验证 `top=30`）。
- aarch64 实机（Rockchip，Ubuntu 6.1 内核，1920x1080）：完整启动并进入主循环；帧缓冲转储核对结果——桌面 `(96,112,128)`、标题条 `(58,92,140)` 且与窗口左右边界对齐、按钮面 `(240,240,240)`、客户区左上角 `(390,120)`、箭头光标尖端正好落在 `(960,540)`。
- 启动失败时 stderr 输出带 `DRM:` 前缀的分层诊断（打开设备、ioctl errno、模式、帧缓冲各阶段），便于定位权限或驱动问题。
- `drmkms-run.sh` 自动停/启 gdm3 的完整流程已实测：程序进入主循环，Ctrl+C/超时后桌面自动恢复。
- aarch64 实机输入回归（2026-12-02，uinput 注入虚拟鼠标+键盘，程序先启动、设备后插入）：stderr 出现 `DRM input: hotplug /dev/input/event11`、`event12`；指针从 `(960,540)` 移到 `(780,195)`；17 个按键事件全部收到；`Ctrl+Space` 开中文、`nihao`+空格出「你」、`hao`+空格出「好」、`Ctrl+Shift` 切五笔后 `wq`+空格出「你」，编辑框与状态栏都是「你好你」，右下角模式标识为绿底「五」；转储帧与上述一致。
- 主菜单回归（2026-12-02）：菜单条画在标题条下方，`文件(F)/页面(P)/数据库(D)/帮助(H)` 的 `&` 已被 `DeleteAmpersands` 吃掉；点「帮助(H)」在 `(338,61)` 弹出下拉（`TCDPopUpMenuForm`），点其中的「关于(A)」弹出模态对话框，全程无异常。
- 分页切换：点「工控面板」页签直接切页（不再依赖菜单里的「页面(P)」）。
- SQLite 全流程（同一台 aarch64，uinput 点击）：新增→列表出现 `demo 记录` 行、状态行 `已新增记录，ID=n`；选中行回填编辑框（`DbRowField` 按 ` | ` 逐段切，早先实现会把剩余整串当成一个字段）；更新→`已更新记录 ID=5`；删除→`已删除记录 ID=5`，列表少一行；清空表→`表已清空`、`（0 条记录）`，用 `sqlite3` 复查 `count(*)=0`。
- 工控页定时采集：`500 ms` 一拍，仪表指针、数值标签、状态条实时值三者一致（如 `79.0 C / 1.070 MPa / 348 m3/h`）；温度越过 80 ℃ 后报警列表与采集日志各写入一条，报警 LED 闪烁，数值标签转红；趋势页随之画出 240 点滚动曲线。
- 编译注意：改动 widgetset 单元后首次交叉编译，`ppc*.exe` 偶发 `Error: (1026) Compilation raised exception internally`（EAccessViolation），**重跑一次即可**，四架构都一样；产物正常。
- 控件覆盖回归（2026-12-02，x86_64 实机）：控件总览页 40 个控件全部创建并绘制（`CENSUS total=40 failed=0`），逐格核对无空白、无重叠；`TDBGrid` 用 `TBufDataset` 喂 3 行数据，`Tag`/`Value` 两列与选中行蓝色高亮正常。
- 字体枚举回归：字体对话框列出 `AR PL UKai CN`、`DejaVu Sans`、`Liberation Sans` 等真实族名，不再是空列表。
- 光标回归：`TSplitter` / `TPairSplitter` 首次显示不再抛 `EResNotFound: cur_2`。
- 滚动条回归：`TScrollBar.Kind := sbHorizontal` 后确实按水平方向绘制（左箭头在左端），`Position`/`Max` 生效。
- 悬浮提示回归：`THintWindow` 由 `CalcHintRect` 定尺寸后 `ActivateHint`，帧缓冲中出现黄底无边框提示窗，文字完整。
- 改 widgetset 单元后必须 `lazbuild -B`：增量编译只会重编工程自身的单元，`lcl/units/<cpu>/drmkms/*.ppu` 是旧的，改了等于没改（本轮的 `SetParams` 一度因此"没生效"）。
- 输入法词组/混输回归（2026-12-02，x86_64 实机，uinput 注入真实按键）：`Ctrl+Space` 后逐键 `nihao`，候选窗 `ni hao 1/3`、`1你好 2你 3呢…`，空格上屏「你好」；`Ctrl+Shift` 到五笔输 `trwu` 得 `1我们 2科技创新`，空格上屏「我们」（编辑框与状态栏同步）；再 `Ctrl+Shift` 到混输，输 `de` 得 `1的 2地 3得 4德 5登 6底 7陟 8得 | 9胡` —— 拼音候选在前、竖线之后是五笔组，右下角标识为橄榄底「混」。三组结果与 `drmkmswubi`/`drmkmsphrase` 的单元测试一致。
- 两态精简回归（2026-12-02 晚，x86_64 实机）：混输态并入五笔方案，`Ctrl+Shift` 变为拼音/五笔两态切换。无头状态机测试全部断言通过（`trwu`→我们、`wq`→五笔在前、`ni`→拼音在前且「悄」居五笔块头、`nihao`→你好、`de`→的在前且「胡」居五笔块头）；实机 `ni`（候选条蓝底「拼」标签）、`trwu`（绿底「五」）、`de`（`8锝 | 9胡`）均正常，右下角常驻标识蓝「中」/绿「五」。候选窗右端新增当前方案标签（拼/五，配色与角标一致，文字四边留白）。
- 输入链路诊断分层（同一台机）：`DRMKMS_INPUT_LOG=1` 在事件出内核时打印，`DRMKMS_IME_LOG=1` 在进输入法状态机前打印。本轮就是靠这两层定位到"`Ctrl+Space` 根本没到应用"，进而查到是测试注入器把 `space` 键名写成了不存在的符号（与后端无关）。

键盘：evdev 码映射到 VK_*，US-QWERTY 布局；鼠标：光标位置与命中测试使用同一坐标；拖动标题条移动窗口，右上角三个按钮分别是最小化（隐藏后进任务栏）、最大化（铺满屏幕，再点还原）、关闭。

输入设备每秒重扫一次 `/dev/input/event*`（`DRMInputRescan`）：启动之后才插上的 USB 键盘/鼠标会立刻可用（stderr 打印 `DRM input: hotplug ...`），拔掉的设备会被摘掉。没有这一步，热插后的设备到程序重启前都不响应。

## 中文输入（内置输入法）

ibus、fcitx 这类输入法框架通过**显示服务器**把文本交给客户端（X11 上是 XIM，Wayland 上是 text-input 协议），DRM/KMS 后端直接占用扫描输出，既没有显示服务器承载协议，也没有面板进程来画候选窗。所以这里不接外部输入法，而是由 widgetset 自己实现输入法：候选窗用与标题栏同一套直接写像素的路径画在帧缓冲里，选中的字通过 `TWinControl.IntfUTF8KeyPress` 交给 LCL —— 这正是 gtk2 / win32 / carbon 后端的 UTF-8 输入入口，编辑框收到的效果与一次真实击键完全相同（光标、选区、撤销都一致）。

三种输入状态，两种切换键：

| 状态 | 切换方式 | 屏幕右下角标记 |
|---|---|---|
| 英文（直接输入） | `Ctrl+Space` 从中文切回 | 不显示 |
| 拼音 | `Ctrl+Space` 进入中文（记住上次方案） | 蓝底「中」 |
| 五笔（86 版，内置拼音混输） | `Ctrl+Shift` 切换 | 绿底「五」 |

候选窗按键：

| 键 | 作用 |
|---|---|
| `1`…`9` / `0` | 选第 1…10 个候选 |
| `Space` | 选第一个候选 |
| `-` / `=`（或 PgUp / PgDn） | 上一页 / 下一页 |
| `Backspace` | 删掉一个字母 |
| `Enter` | 把原字母当作英文提交 |
| `Esc` | 取消本次输入 |

拼音按**贪心最长**切分音节（`zhong` 不会被拆成 `zho`+`ng`），每段单独确认；五笔是 1–4 码前缀匹配，短码（一级/二级简码）优先，`z` 是 86 版的万能键。

### 词组

两种方案都支持 2–4 字词组，候选窗里一个词占一个编号，选中即整词上屏：

| 输入 | 方案 | 首个候选 |
|---|---|---|
| `nihao` | 拼音 | 你好（随后才是单个「你」） |
| `jisuanji` | 拼音 | 计算机 |
| `trwu` | 五笔 | 我们（`trnt`+`wun` 的前两码） |
| `wqvb` | 五笔 | 你好（`wqiy`+`vbg` 的前两码） |
| `ytsm` | 五笔 | 计算机（三字词取 1+1+2 码） |

五笔词组码不是另找词库，而是按 86 版规则从单字全码推导：二字词取每字前两码、三字词取 1+1+2 码、四字词每字取第一码 —— 所以 `我们`、`计算机`、`一心一意` 的码与市面 86 版输入法一致。

### 五笔态的拼音混输

五笔方案同时查两张表，两组候选之间用 `|` 分隔（同页可见时）：

- 输入读得出拼音音节时（`ni`、`de`、`shi`）**拼音在前**，五笔前缀匹配排在后面 —— 否则 `ni` 会先给二级简码「悄」而不是「你」；
- 输入读不出拼音、或已经是完整四码时（`wq`、`ytsm`、`wqiy`）**五笔在前**。

于是同一状态下：想着五笔就打 `wqiy` 出「你」，忘了码就打 `nihao` 出「你好」，不用切换。

候选窗**跟随输入光标**：焦点是文本控件时，位置由 `SelStart` 加上其前文本的实测宽度算出插入点，窗口挂在插入点下方；没有文本控件获得焦点时才退回鼠标位置。屏幕边缘会自动翻转/收拢。

词表：

- `drmkmspinyin.pas`（由 `tools/gen_pinyin.py` 生成，数据取 pinyin-data）：413 个音节、9185 条字音，只收 GB2312 汉字，最常用字提到每组前面（`ni`→你、`shi`→是、`zhong`→中），多音字按每个读音都能查到。
- `drmkmswubi.pas`（由 `tools/gen_wubi.py` 生成，数据取 rime-wubi 的 wubi86）：10972 条编码、6763 个字，按码值排序供二分查找，同一前缀下先给等长码（简码字更常用）；`z` 万能键走线性扫描。
- `drmkmsphrase.pas`（由 `tools/gen_phrase.py` 生成）:48007 个 2–4 字词组，含拼音（无调、音节连写）与五笔 86 码两套键，各按码值排序，整串精确匹配 —— `nihao` 只匹配「你好」，不做半个音节的前缀猜测。

诊断与调试：

```bash
sudo env DRMKMS_IME_LOG=1 ./drmkms_gui_demo-aarch64-linux   # 打印每个键的 evdev 码与组合串
sudo env DRMKMS_INPUT_LOG=1 ./drmkms_gui_demo-aarch64-linux # 打印从内核读到的每个按键事件
sudo env DRMKMS_INPUT=/dev/input/eventN ./drmkms_gui_demo-aarch64-linux  # 只读一个输入设备
```

`DRMKMS_INPUT` 用于固件会乱发按键的机器，也用于脚本化测试（只读自己的 uinput 键盘，其他设备一概不看）。`DRMKMS_INPUT_LOG` 与 `DRMKMS_IME_LOG` 的差别是诊断层次：前者在事件出内核时打印，后者在进入输入法状态机前打印，两行日志之间少一行就说明按键被前面的分支吞掉了。

## 已知边界

- 键盘为 US-QWERTY 硬编码，没有 XKB；中文输入只支持内置的拼音与五笔，词组限 2–4 字，无整句、无用户自造词。
- 剪贴板仅进程内有效，无系统级选择。
- 单 CRTC、单输出；显示器热插拔与多屏不支持（输入设备热插拔支持，见上）。
- 单缓冲呈现（直接写 front buffer），无 page flip、无 vsync 等待，可能有撕裂。
- fbdev 回退通道仅支持 32bpp、RGB 各 8 位（16/24bpp 的 fb 无法使用）；`KD_GRAPHICS` 需要 `/dev/tty0` 权限，普通用户降级时内核控制台内容可能出现在 fb0 上。
- 无窗口管理器语义（最小化进任务栏、Alt-Tab）；多窗体以帧缓冲内的 Z 序叠放。
- 托盘图标为空实现。

## 来源

本目录由 Lazarus 自带 `customdrawn` 及本地 `wayland` widgetset 派生；通用绘制控件与字体代码的原始版权归其各自作者，DRM/KMS 平台层为新增代码。

派生后做了一次裁剪：删除了 android / cocoa / win32 / x11 四个后端的副本与对应条件编译分支（29 个文件 + `android/` 目录共 50 个源文件），并删掉了 `customdrawnwinapi.inc`、`customdrawnlclintf.inc`、`customdrawnwscomctrls.pas` 等文件里被 `(* *)` 注掉的 Qt 实现残块（共 52 块）。`customdrawndefines.inc` 不再做后端自动选择，改为无条件 `{$DEFINE CD_DRMKMS}`；`customdrawnint.pas` 的 uses 与 include 分发也只留 DRM/KMS 一支。源码从 88 个文件 / 90874 行降到 38 个文件 / 48672 行（体积 3.3 MB → 1.5 MB），四架构编译结果不变。

裁剪前的源文件备份在 `C:\111\_drmkms_backup\drmkms-src-20261202.tar.gz`（含 `android/` 目录）。

对 Lazarus 主干的改动审计（改了哪 6 个文件、新增目录的全部文件、可回放的补丁）在 `C:\111\drkkms`；逐文件来源与许可声明见 [`docs/04-源码来源与致谢声明.md`](docs/04-源码来源与致谢声明.md)，补丁生成与合并注意事项见 [`docs/适配点与补丁说明.md`](docs/适配点与补丁说明.md)。
