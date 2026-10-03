# singleDPI 实验版未解决问题与排查推测

记录日期：2026-10-04。所在分支：`codex/helper-compat-test`。
本文记录证据及排查边界，不代表已确认的根因或兼容性结论。

## 当前测试对象

- singleDPI：`0.2.3-experimental`，当前提供给用户测试的构建标识为 `e11054d`。
- 配套 Sender：`2.10.6-helper-test`，支持 `auto` / `direct` / `helper` 切换。
- 问题用户：PS5 13.60，使用 kstuff-lite，目标为 NAS 自制 Flask 商店直接调用 singleDPI 安装。
- 开发者实机：PS5 5.50。无法直接复现 13.60 的问题。
- 原始讨论：https://github.com/MaxMilu/ps5-direct-package-installer/issues/2
- 最新反馈：https://github.com/MaxMilu/ps5-direct-package-installer/issues/2#issuecomment-5970995429

## 已确认的现象

### 13.60 上的 0.2.2 能够启动

用户提供的 `singleDPI-debug.log` 首行标识版本为 0.2.2，包含三次成功启动会话：

- 2026-10-02 19:16
- 2026-10-02 21:17
- 2026-10-03 10:59

三次均通过 kstuff 探测、AuthID 准备、AppInst 初始化，成功监听 9090/12800，进入 `serving`。
这些时间按日志原文记录，不能单凭会话分隔符判断是否经过重启、是否同时运行。
因此不能再把“0.2.2 完全无法载入”作为当前事实。

### 13.60 上的原始 URL 安装错误尚未解决

用户曾直接从 NAS 用 curl 向 12800 提交 PKG URL。0.2.2 返回原生安装错误
`-2135813777` / `0x80B2116F`（INVALID_SLOT）。该测试绕过商店的点击/提交逻辑，
但 PKG 仍由同一个 NAS HTTP 服务提供。

用户报告同一 PKG 可以通过系统 Debug Settings 安装并运行。NAS 的单次 Range 请求
返回正常响应，这不能证明 PS5 整个安装过程中全部 HTTP 请求都正常，也不能完全排除
NAS 服务行为与原生安装接口交互的问题。

### 5.50 上已有一次 Helper 安装完成日志

本地实机使用构建 `e11054d`，主服务 PID 96 启动 helper PID 97，明确选择 `helper`。
原生提交返回 0；下载达到 4,971,429,888 / 4,971,429,888 字节，最终状态为
`playable`、`promote=100`、`native_error=0`，随后进入正常终止及关闭流程。

helper panic 文件为 0 KB，未记录被捕获的崩溃。
这证明当前样本的 Helper 流程已有实机成功证据；尚未收到游戏启动、第二次安装、
更新/DLC、普通无日志版及高固件 Helper 安装的完整验证结果。

## 未解决问题一：0.2.3 在 13.60 上可能存在载入回退

用户最新反馈称新 debug ELF 未开放 9090，但未提供足以定位新版启动失败的材料：

- 实际加载的新版 ELF 文件名、完整 SHA-256。
- 新版的准确加载方式、命令及加载器完整输出。
- PS5 上新版启动日志和安装日志是否存在，以及完整内容。
- 相同环境、相同加载方式下旧版与新版的对照结果。

**应将新版载入回退作为合理待查问题，不能先认定用户操作有误。**
5.50 的成功不能排除 13.60 的加载、链接或初始化兼容问题。

待验证推测：

1. **ELF 组成或加载兼容性变化。** 新版嵌入了 helper，改变了 ELF 大小、布局及链接内容。
   当前 debug ELF 大小为 1,050,816 字节。这是检查方向；尚无证据证明加载器存在某个大小上限。
2. **新版进入 main 后初始化失败并退出。** 当前版本启动检查失败会记录 `startup_aborted`
   并退出，所以端口不通不等于 ELF 从未执行。需要检查新版文件日志。
3. **加载方式或运行环境变化。** 用户描述从 Payload Manager 转向了 elfldr 的 HTTP/URI
   测试，但没有交代新版 ELF 最初是否仍通过旧版成功时的路径加载。
4. **旧进程、端口占用或前置状态差异。** 需要从重启后的干净环境做对照，不能把旧日志
   和另一次启动的端口测试直接视为同一环境。

Helper 本身只在收到安装请求后启动。启动阶段失败不能直接归因于 helper 内的安装调用，
但增加 Helper 功能对主 ELF 的改动仍可能导致回退。

## 未解决问题二：elfldr 的 HTTP/URI 测试失败尚未定位

用户用 `http://PS5_IP:9021/?uri=http://NAS_IP:5001/test.txt` 测试，文件内容为 `HELLO`。
反馈错误为 `[elfldr.elf] Error reading HTTP payload`，并称 NAS 抓包未捕获对应 5001 流量。

需要注意：

- `HELLO` 可以作为资源获取测试，但不是能够被执行的已知正常 ELF。
- 上游同一个错误提示覆盖 HTTP 请求解析失败与 URI 内容读取失败，不能仅凭提示确定
  已经失败在远程下载阶段。
- 未提供 elfldr 的具体版本/来源、请求客户端、完整命令、抓包接口及过滤条件。
- 零包结果目前只能描述该抓包条件下没有观察到流量。

上游参考：

- https://github.com/ps5-payload-dev/elfldr/blob/master/socksrv.c
- https://github.com/ps5-payload-dev/elfldr/blob/master/uri.c

这些源码帮助解释错误范围，不证明用户运行的是同一版本。

## 9021 的实际用途及测试路径区别

当前 Helper 实现没有直接通过 fork/exec 加载另一个进程，而是借助已运行的 elfldr：

```text
NAS/PC → singleDPI 9090/12800
              ↓ 收到 helper 安装请求
singleDPI → PS5 本机 127.0.0.1:9021 → 发送嵌入的 helper ELF 二进制
              ↓ elfldr 启动独立 helper
helper → PS5 本机 127.0.0.1:18843 → 与 singleDPI 交换参数、结果和状态
              ↓
helper 调用原生 AppInst；系统从 NAS/PC 的 PKG URL 获取安装内容
```

- `127.0.0.1` 是 PS5 自己，不是 PC/NAS。
- elfldr 必须允许 PS5 本机连接 9021；仅证明外部能访问 9021 不足以验证所有条件。
- 9021 用于执行 helper ELF，不是 singleDPI 的 PKG 安装 API。
- helper ELF 已嵌入主 ELF，不需要 NAS 再通过 HTTP 提供 helper 文件。
- 主服务启动时不会先连接 9021；仅缺少 9021 一般表现为实际 Helper 请求失败，
  而不是因此无法开放主服务 9090。
- 用户的 `?uri=...` 测试要求 elfldr 从 NAS 下载文件；当前 Helper 是本机直接发送 ELF。
  HTTP/URI 路径失败尚不能证明直接发送 ELF 的路径也失败。

参考方案来自 PKG Manager issue #11 对应的独立安装进程修复：
https://github.com/itsPLK/ps5-pkg-manager/commit/078cdabf0650dd8ff69e5aab16cc39144a35cc17

该方案主要调整安装进程和参数生命周期。没有移植新的内核补丁，也不替代 kstuff。
上游反馈的触发条件与本 issue 首次安装就失败并不完全相同，不能假定一定适用。

## 已修复但需要在高版本复核的问题

5.50 曾出现两个主服务实例：首个实例未就绪却继续监听，第二个实例初始化成功；
安装请求仍被首个实例拒绝。原有 `SO_REUSEPORT` 允许共享监听端口。

`e11054d` 已移除 API 的 `SO_REUSEPORT`，未就绪启动立即退出，并在 ping 中增加 PID。
本地回归测试和后续单次安装通过；13.60 上仍需复核这些行为。

## 下一步所需的最小测试材料

先解决新版能否启动，不混入 NAS 商店安装与 elfldr HTTP 获取的额外变量：

1. 重启并加载相同前置环境，用原先成功的加载方式验证 0.2.2。
2. 另一次重启后使用相同方式加载 0.2.3，提供 ELF SHA-256、原始加载结果和 PS5 文件日志。
3. 如果仅 HTTP/URI 加载失败，用已知正常 ELF 对比直接二进制发送路径，明确 loader 版本。
4. 新版就绪后，再发送 `install_backend=helper`，提供完整响应及安装日志。
5. 明确核对第一项、第二项安装与游戏启动；保留 PC Sender 的独立对照测试需求，
   当前没有该用户使用配套 Sender 成功安装的证据。

在证据补齐前，不把 AI 辅助写作、反馈篇幅或某条推断当作技术根因，也不据此继续修改
AppInst/kstuff 兼容代码。当前实验改动保持在测试分支，高固件验证完成后再评估合并。

## 2026-10-04：与 PKG Manager 源码及实际 ELF 对比

对比对象：本地 PKG Manager 的 `Makefile`、`src/main.c`、`src/install_process.c`、
`src/install_helper_blob.S`，以及 issue #11 的成功测试包
`pkg-manager_v1.2.4-dev-a3c7554.elf`。当前仓库源码不能视为该历史测试包的精确源码。

### 一致项及不能直接成立的推测

- 两边均用 `.rodata.install_helper` + `.incbin` 嵌入 helper。
- 两边均通过 PS5 本机 9021 直接发送 helper ELF，并通过 IPC 连接回主服务。
- 两边都仅在安装请求阶段启动 helper，主 ELF 载入不需要先连接 9021。
- 成功测试包大小为 1,988,408 字节，比 singleDPI debug ELF 的 1,050,816 字节更大。
  因此没有证据支持“所有这类加载器都有 1 MB 限制”。不同加载器/加载路径仍需对照。
- 0.2.2 与 0.2.3 都是 FreeBSD ABI、x86-64、DYN 类型、4 个程序头、0x4000 段对齐。
  两版主 ELF 的 NEEDED 动态库列表相同；不是明显新增一个系统动态库所致。
- PKG Manager 成功测试包的入口为 0xfdb70，两版 singleDPI 的入口分别为 0 和 0x40。
  入口不同本身不代表损坏，没有证据要求入口固定为 0。

### 值得继续检查的差异

- PKG Manager 以 C 为主并启用 `-Os`、function/data sections、`--gc-sections`；
  singleDPI 使用 C++、`-O2` 及异常/运行时支持。不能把这些编译差异直接判定为根因。
- singleDPI 的 INIT_ARRAYSZ 从 0 变为 16 字节：新增全局 C++ 对象引入了 main 之前的
  初始化步骤。若仍没有最小 main 标记，需要进一步检查 CRT、构造函数及符号解析。
- 与 0.2.2 相比，新增未定义符号包括 `__cxa_atexit`、`__stdoutp`、`flock`、`fcntl`、
  `fstat`、`poll`、部分 pthread、进程和 socket 函数。动态库列表相同不等于导入符号相同。
  这些符号是否在用户加载环境中成功解析尚未验证。
- 新版原先先调用通用 diagnostic_log，随后才安装 panic handler、初始化启动日志。
  通用 logger 含时间格式化、跨进程 flock 与 fsync。这里有诊断盲区，但没有实机证据
  确认某个调用在 13.60 上失败或阻塞。

### 本轮调整与验证边界

参考 PKG Manager，在 main 最前面直接 write stdout 标记 `[singleDPI] entered main`，
并提前安装 panic handler、初始化启动日志、写入
`entered_main before_common_diagnostics`，再调用通用 logger。

这是启动定位改进，不是已确认的加载兼容修复，也未替换原生安装 API。
若只有最小标记而无后续记录，可缩小到 main 内的早期启动；若标记和文件记录均不存在，
仍需加载器输出、实际 ELF 哈希及相同路径的旧版对照，不能单凭无日志判定 loader 根因。
