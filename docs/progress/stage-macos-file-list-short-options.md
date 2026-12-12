# 文件清单的 -I 和 -D

## 复现

本地版本 c43421c 遇到分开的 -I、-D 选项时，将选项记为未求值，再把目录或宏参数当成 HDL 源文件。复现工程以 -I "include dir" 引入 settings.svh，以 -D TAP=0 或 TAP=1 控制同步器输出，旧版均返回 1，CDC 未执行。

## 实现

策略 277 支持 -Idir、-I dir、-DNAME=value、-D NAME=value。目录按选项所在清单的目录解析，并与 +incdir 路径合并去重。宏没有值、值为空和字符串值沿用现有宏表示。整个参数外层的引号用于分组，NAME= 后的 Verilog 字符串引号保留。缺失参数、空目录或空宏名在原清单行报错，其他未支持选项继续保留待复核记录。

项目格式保持不变，配置和前端继续使用现有 includeDirs、defines 字段。

## 本机验证

macOS 15.3.1 arm64，Qt 6.10.3，部署目标 14.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release -R 'File list short options|Malformed nested file list|cli.strict_cdc_check' --output-on-failure
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

单元测试覆盖嵌套相对目录、带空格的路径、两种写法、与 +incdir 去重、无值宏、空值宏、字符串内的加号和注释字符、外层分组引号，以及缺失参数定位。

CLI 从头文件读取宏定义，TAP=0 得到 1 条安全两拍路径，严格退出码 0；TAP=1 得到 1 条第一拍旁路路径，CDC-002，严格退出码 5。两种情况均没有未求值选项诊断。

与基线对照 RGMII、MultiBoot、VHDL 异步 FIFO 和混合语言高级 CDC，路径数为 30、0、4、16，严格退出码为 5、5、5、3。排除策略版本后，展开、RTL、时钟、CDC、诊断、工程信息、摘要与验收阻断一致。

此前桌面目录文件访问偶发超时仍未查明根因，本次没有修改系统文件访问机制。

全量 CTest 共 1,122 项，全部通过，用时 47.40 秒。163 项桌面测试串行运行，采样进程峰值为 1，结束后无残留桌面测试进程。
