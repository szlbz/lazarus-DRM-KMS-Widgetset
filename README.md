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


下面的截图是在树莓派4 Raspberry Pi OS Lite无桌面环境运行的效果：
<img width="2059" height="1556" alt="ED478A97E4A461BA9F696DB60995BCB2" src="https://github.com/user-attachments/assets/b4be8649-edb4-446c-993d-e33aa5fe4683" />
<img width="1080" height="810" alt="ED478A97E4A461BA9F696DB60995BCB1" src="https://github.com/user-attachments/assets/c8f6d509-8155-4210-92fc-f02c00d83269" />
<img width="1080" height="810" alt="290CCAB4FE381545F052894794CD38ED" src="https://github.com/user-attachments/assets/a96c5bcb-c2d8-401f-a036-ceec4283924e" />
<img width="1789" height="1372" alt="6578D789BAEB8F1A7E6F8BBB47E5A363 拷贝" src="https://github.com/user-attachments/assets/ed33cb21-b70f-4cb7-aa5c-2ca09f030234" />
