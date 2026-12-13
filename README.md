### 开发环境
- fpc trunk(3.3.1)
- lazarus 4.8

### 自带拼音和五笔(含混拼)输入法

### 将lcl拷贝到lazarus目录就可以，重新编译lazarus
<img width="1200" height="752" alt="image" src="https://github.com/user-attachments/assets/1103f946-0f6b-48b3-a74e-c89e1b9d0ca3" />  

### 目标系统需要的字体
- 英文字体：DejaVuSans.ttf  
- 中文字体：simhei.ttf  
将字体拷贝到  
```/usr/share/fonts/truetype/manual/```


### DRMKMS Widgetset 最适合：

> **单应用、全屏、专用设备、无桌面环境。**

| 场景 | 为什么适合 |
|---|---|
| Kiosk / 信息亭 | 上电即全屏，无桌面、无窗口管理器，启动快，行为可控 |
| 工业 HMI / 控制面板 | 固定界面、专用输入、长期稳定运行，不需要多窗口 |
| POS / 自助终端 | 单全屏应用，直接控制显示和触摸输入 |
| 数字标牌 / 广告机 | 全屏媒体/UI，低依赖，易裁剪系统 |
| 车载/仪表/医疗设备显示 | 低延迟、直接控制刷新时序、专用硬件 |
| 嵌入式单板机（树莓派等） | 无 X11/Wayland，极简镜像，资源受限 |
| 低延迟媒体/游戏/仪器显示 | 绕过合成器，Page Flip 直接上屏，减少不确定延迟 |
| 特殊显示硬件 | 只有 DRM/KMS 驱动，没有可用显示服务器 |

这些场景的共同点是：

> **一个应用独占显示，界面模型简单，系统越精简越好。**

---

### 不适合或需慎用的场景

| 场景 | 问题 |
|---|---|
| 桌面替代 / 多窗口办公 | 没有窗口管理器，多窗口、重叠、移动、缩放都要自己实现 |
| 多应用协作 | 剪贴板、拖放、通知、全局快捷键等基础设施缺失 |
| 依赖系统对话框 | 文件选择、打印、颜色选择等需要自绘或重新实现 |
| 复杂多显示器管理 | 多 CRTC/Connector 可做，但热插拔、布局、DPI 混合很复杂 |
| 输入法/无障碍/国际化要求高 | 一般由桌面环境提供，DRMKMS 下需大量额外工作 |
| 需要与 Wayland/X11 应用共存 | DRM master 独占特性导致不能简单共存 |



## DRM/KMS运行条件

### 1、必需（不满足则无法运行）

| 项 | 实测证据 |
|---|---|
| glibc ≥ 2.17 | ELF 版本段只要求 `GLIBC_2.17`；`ldd` 与 strace 均只有 `libc.so.6` / `libdl.so.2` / `libpthread.so.0` / `ld-linux-aarch64.so.1` |
| 内核 KMS 驱动 + `/dev/dri/cardN` 可读写 | strace 实际 `openat("/dev/dri/card0", O_RDWR)`；权限需 root 或 `video` 组（当前 `lbz` 已在 video 组） |
| `/dev/input/event*` 可读 | 输入后端直读 evdev；权限需 root 或 `input` 组（当前 `lbz` **不在** input 组，需用 sudo 或 `usermod -aG input lbz`） |
| 至少一个 `.ttf` 字体文件（中文需含 CJK 字形的 `.ttf`） | 此前 Pi OS Lite 无字体时的 AV 已实测；FPC 的纯 Pascal TTF 读取器不支持 `.otf` / `.ttc` |

### 2、可选（缺失不阻止运行，只影响功能）

- **`fontconfig`**（`fc-match` / `fc-list`）：实测 `PATH=/nonexistent` 时 `fc-match` 返回 127，代码捕获异常后回退目录扫描。本机的 `fc-match` 对 `charset=4e00` 返回的是 `uming.ttc`，代码因非 `.ttf` 直接丢弃——**实际生效的仍是目录扫描**。它的价值只在按字体名选字体和字体下拉框。
- **`libsqlite3.so.0`**：真机 `dlopen` 测试确认可加载；只有演示程序「数据库」页用，缺失时该页报错，主程序不崩。
- **`locales` / `LANG`**：`env -i` 空环境下程序仍能启动到 DRM 阶段；`LANG` 只影响 `fc-match` 的 CJK 匹配优先级，不影响目录扫描。

### 3、不需要（实测零引用）

- `libdrm`、`libinput`、`cairo`、`EGL`、`libGL`：strace 中匹配数 0；`ldd` 中不存在。已安装也只是占位。

---

## 目标系统最小安装命令

```bash
sudo apt install libc6 libsqlite3-0 fonts-droid-fallback fontconfig locales
sudo usermod -aG video,input "$USER"   # 若不用 sudo 运行
```

其中真正不可省的是 `libc6` + **一个含中文的 `.ttf`** + **内核 KMS 驱动与设备权限**；其余三项是增强。

---

```bash
echo liaobo | sudo -S systemctl stop gdm3
echo liaobo | sudo -S ./drmkms_gui_demo
echo liaobo | sudo -S systemctl start gdm3
```

---

下面的截图是在树莓派4 Raspberry Pi OS Lite无桌面环境运行的效果：
<img width="2059" height="1556" alt="ED478A97E4A461BA9F696DB60995BCB2" src="https://github.com/user-attachments/assets/b4be8649-edb4-446c-993d-e33aa5fe4683" />
<img width="1080" height="810" alt="ED478A97E4A461BA9F696DB60995BCB1" src="https://github.com/user-attachments/assets/c8f6d509-8155-4210-92fc-f02c00d83269" />
<img width="1080" height="810" alt="290CCAB4FE381545F052894794CD38ED" src="https://github.com/user-attachments/assets/a96c5bcb-c2d8-401f-a036-ceec4283924e" />
<img width="1789" height="1372" alt="6578D789BAEB8F1A7E6F8BBB47E5A363 拷贝" src="https://github.com/user-attachments/assets/ed33cb21-b70f-4cb7-aa5c-2ca09f030234" />
<img width="1080" height="675" alt="81308f267e74b3366efa2c3d9d7b5066" src="https://github.com/user-attachments/assets/a68ea20b-f0cc-4df2-ae37-b7e3e128edbd" />
<img width="1280" height="800" alt="image" src="https://github.com/user-attachments/assets/f32301d3-2103-4975-b686-846c80995020" />
<img width="1280" height="800" alt="image" src="https://github.com/user-attachments/assets/73ef910d-f4f5-4754-a028-12897f080b1c" />
<img width="1867" height="1204" alt="QQ_2026-12-13_09-19-54" src="https://github.com/user-attachments/assets/f7f0ebd3-ab6c-4485-a320-beacebe5f808" />
<img width="1875" height="1204" alt="QQ_2026-12-13_09-20-40" src="https://github.com/user-attachments/assets/cbac3711-2997-4f48-8307-f3363b9520ac" />
<img width="1875" height="1212" alt="QQ_2026-12-13_09-21-11" src="https://github.com/user-attachments/assets/663d1bff-9374-4400-8475-c72219c4dda4" />
<img width="1870" height="1208" alt="QQ_2026-12-13_09-21-48" src="https://github.com/user-attachments/assets/e7dcb411-afc7-4dec-9504-025fa72f934b" />
<img width="1871" height="1210" alt="QQ_2026-12-13_09-22-25" src="https://github.com/user-attachments/assets/cf320870-c959-4f4a-9677-707dd63dd1a9" />
<img width="1874" height="1215" alt="QQ_2026-12-13_09-22-49" src="https://github.com/user-attachments/assets/babdfb49-2db1-418f-976c-ce32465daeab" />
<img width="441" height="299" alt="QQ_2026-12-13_09-24-08" src="https://github.com/user-attachments/assets/6b5f9eb6-1a0b-4520-ac12-1c5299fae566" />

