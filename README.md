# Pi98

A Pi-inspired coding agent for legacy Linux, written in C++98.

Pi98 面向只能在本机用 GCC 4.4.7 编译、不能安装新工具的 CentOS 6 环境。它是受 [Pi](https://github.com/earendil-works/pi) 启发的独立项目，不承诺兼容 Pi 的会话格式或扩展。

**当前状态：** 只有 CLI 骨架和离线测试，还不会调用模型、修改代码或运行构建命令。

## 构建和测试

在目标机器的项目目录中运行。需要现成的 `g++`、GNU Make 和 POSIX `sh`，不需要下载依赖。

```sh
make
./build/pi98 --help
./build/pi98 --version
make test
```

CI 用现代 GCC 和 Clang 严格检查 C++98 语法并运行离线测试。这不能替代 GCC 4.4.7 和 CentOS 6 的实机验证；部署前请在目标机上用同样的命令重新编译并测试。

## 接下来做什么

1. 用系统现有的 `curl` 发送非流式请求，先实现单轮对话。用脱敏的响应样例做离线测试，不依赖真实模型服务。
2. 加入工作目录内的文件读取和用户配置的构建命令，把构建输出和退出码交回模型。
3. 支持展示 diff，等用户确认后再写文件，最后重跑构建。

模型回复和项目文件都可能包含不可信的指令。Pi98 不会把模型文本直接当 shell 命令执行；发送代码给模型前应明确告知用户。配置和凭据不进仓库，不关闭 TLS 证书校验。

开发约定见 [`AGENTS.md`](AGENTS.md)。
