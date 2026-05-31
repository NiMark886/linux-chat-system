# Linux网络聊天系统

基于Linux平台的网络即时通信工具，使用C语言开发，支持多人在线聊天。

## 技术栈

- **语言**: C语言
- **网络通信**: Socket (TCP) + select多路复用
- **数据库**: MySQL 8.0
- **图形界面**: GTK+ 2.0
- **编译工具**: GCC + Makefile

## 项目结构

```
Linux课程设计/
├── src/                    # 源代码
│   ├── common/            # 公共模块
│   │   └── protocol.h     # 通信协议定义
│   ├── server/            # 服务器端
│   │   ├── server.c       # 服务器主程序
│   │   ├── database.h     # 数据库操作头文件
│   │   └── database.c     # 数据库操作实现
│   └── client/            # 客户端
│       └── client.c       # 客户端程序(GTK界面)
├── sql/                   # 数据库脚本
│   └── init.sql           # 数据库初始化脚本
├── doc/                   # 文档
│   ├── 课程设计计划.md     # 开发计划
│   └── 课程设计报告书.md   # 课程设计报告
├── Makefile               # 编译配置
└── README.md              # 本文件
```

## 环境要求

- Linux操作系统 (Ubuntu 20.04+ / Fedora 35+)
- GCC 9.0+
- MySQL 8.0+
- GTK+ 2.0 开发库
- mysql_config 工具

### 安装依赖

**Ubuntu/Debian:**
```bash
sudo apt-get update
sudo apt-get install gcc make libgtk2.0-dev libmysqlclient-dev mysql-server
```

**Fedora/RHEL:**
```bash
sudo dnf install gcc make gtk2-devel mysql-devel mysql-server
```

## 编译与运行

### 1. 初始化数据库

```bash
# 启动MySQL服务
sudo systemctl start mysql

# 初始化数据库(会提示输入MySQL root密码)
make db
```

### 2. 编译程序

```bash
# 编译服务器和客户端
make all

# 或者分别编译
make server
make client
```

### 3. 运行程序

```bash
# 终端1: 启动服务器
./chat_server

# 终端2: 启动客户端A
./chat_client

# 终端3: 启动客户端B
./chat_client
```

### 4. 使用说明

1. 首次使用需要注册账号：点击"注册"按钮，填写用户名、密码、昵称
2. 注册后使用用户名和密码登录
3. 登录后可以看到在线用户列表
4. 双击用户列表中的某个用户进行私聊
5. 默认为群聊模式，消息会发送给所有在线用户
6. 输入消息后按回车或点击"发送"按钮发送

## 功能特性

- 用户注册和登录验证
- 多人在线私聊
- 群发消息
- 实时在线用户列表
- 离线消息存储与推送
- 用户上下线通知

## 配置说明

服务器默认监听端口为8888，可在 `src/common/protocol.h` 中修改：

```c
#define SERVER_PORT     8888
#define SERVER_IP       "127.0.0.1"
```

数据库连接信息在 `src/server/database.h` 中配置：

```c
#define DB_HOST     "localhost"
#define DB_USER     "root"
#define DB_PASSWD   "123456"
#define DB_NAME     "chat_db"
#define DB_PORT     3306
```

## 常见问题

**Q: 编译时提示找不到mysql.h**
A: 需要安装MySQL开发库：`sudo apt-get install libmysqlclient-dev`

**Q: 编译时提示找不到gtk/gtk.h**
A: 需要安装GTK开发库：`sudo apt-get install libgtk2.0-dev`

**Q: 连接数据库失败**
A: 请确保MySQL服务已启动，并检查数据库配置信息是否正确

**Q: 端口被占用**
A: 可以通过命令行参数指定端口：`./chat_server 9999`
