# Makefile - Linux网络聊天系统编译配置
# 使用方法:
#   make all     - 编译服务器和客户端
#   make server  - 只编译服务器
#   make client  - 只编译客户端
#   make clean   - 清理编译文件
#   make db      - 初始化数据库

CC = gcc
CFLAGS = -Wall -g -I.
LDFLAGS =

# MySQL配置(根据实际安装路径调整)
MYSQL_CFLAGS = $(shell mysql_config --cflags 2>/dev/null || echo "-I/usr/include/mysql")
MYSQL_LIBS = $(shell mysql_config --libs 2>/dev/null || echo "-lmysqlclient")

# GTK配置
GTK_CFLAGS = $(shell pkg-config --cflags gtk+-2.0 2>/dev/null || echo "")
GTK_LIBS = $(shell pkg-config --libs gtk+-2.0 2>/dev/null || echo "")

# 源文件目录
SRC_SERVER = src/server
SRC_CLIENT = src/client
SRC_COMMON = src/common

# 目标文件
SERVER_BIN = chat_server
CLIENT_BIN = chat_client

# 服务器源文件
SERVER_SRCS = $(SRC_SERVER)/server.c $(SRC_SERVER)/database.c
SERVER_OBJS = $(SERVER_SRCS:.c=.o)

# 客户端源文件
CLIENT_SRCS = $(SRC_CLIENT)/client.c

.PHONY: all clean db

all: server client

server: $(SERVER_BIN)

client: $(CLIENT_BIN)

$(SERVER_BIN): $(SERVER_SRCS) $(SRC_COMMON)/protocol.h $(SRC_SERVER)/database.h
	$(CC) $(CFLAGS) $(MYSQL_CFLAGS) -o $@ $(SRC_SERVER)/server.c $(SRC_SERVER)/database.c $(LDFLAGS) $(MYSQL_LIBS) -lpthread

$(CLIENT_BIN): $(CLIENT_SRCS) $(SRC_COMMON)/protocol.h
	$(CC) $(CFLAGS) $(GTK_CFLAGS) -o $@ $(CLIENT_SRCS) $(LDFLAGS) $(GTK_LIBS) -lpthread

# 初始化数据库
db:
	mysql -u root -p < sql/init.sql
	@echo "数据库初始化完成"

clean:
	rm -f $(SERVER_BIN) $(CLIENT_BIN)
	rm -f $(SRC_SERVER)/*.o $(SRC_CLIENT)/*.o
	@echo "清理完成"

# 显示帮助
help:
	@echo "Linux网络聊天系统 - 编译说明"
	@echo ""
	@echo "  make all     - 编译服务器和客户端"
	@echo "  make server  - 只编译服务器"
	@echo "  make client  - 只编译客户端"
	@echo "  make db      - 初始化数据库(需要MySQL)"
	@echo "  make clean   - 清理编译文件"
	@echo ""
	@echo "运行方法:"
	@echo "  1. 先启动MySQL服务"
	@echo "  2. make db 初始化数据库"
	@echo "  3. ./chat_server 启动服务器"
	@echo "  4. ./chat_client 启动客户端"
