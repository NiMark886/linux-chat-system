#!/bin/bash
# Linux网络聊天系统 - 一键启动脚本
# 双击运行即可自动启动服务器和3个客户端

cd "$(dirname "$0")"
SCRIPT_DIR="$(pwd)"

echo "=========================================="
echo "    Linux网络聊天系统 - 一键启动"
echo "=========================================="

# 0. 检查sudo是否可用（从bat调用时无TTY，sudo会失败）
if ! sudo -n true 2>/dev/null; then
    echo ""
    echo "[!] 需要先输入一次密码来配置免密sudo。"
    echo "    请在弹出的终端中输入你的Linux密码："
    echo ""
    # 用一个交互式WSL窗口来获取sudo权限，并写入sudoers规则
    USER_NAME=$(id -un)
    cmd.exe /c "start wt.exe wsl -e bash -c '
        echo \"请输入Linux密码（仅需一次）：\"
        sudo bash -c \"
            mkdir -p /etc/sudoers.d
            echo \\\"${USER_NAME} ALL=(ALL) NOPASSWD: ALL\\\" > /etc/sudoers.d/chat-system
            chmod 440 /etc/sudoers.d/chat-system
            echo \\\"配置完成！此窗口可以关闭。\\\"
        \"
        read -p \"按回车关闭...\"
    '" 2>/dev/null
    echo "  请在弹出的窗口中输入密码，完成后按回车继续..."
    read -p ""
    # 再次检查
    if ! sudo -n true 2>/dev/null; then
        echo "  sudo配置未完成，请重试或手动启动。"
        read -p "按回车退出..."
        exit 1
    fi
fi

# 1. 启动MySQL/MariaDB
echo "[1/4] 启动数据库..."
sudo mkdir -p /run/mysqld 2>/dev/null && sudo chown mysql:mysql /run/mysqld 2>/dev/null
sudo systemctl start mariadb 2>/dev/null || sudo systemctl start mysql 2>/dev/null
if systemctl is-active --quiet mariadb 2>/dev/null || systemctl is-active --quiet mysql 2>/dev/null; then
    echo "  数据库已启动"
else
    echo "  [错误] 数据库启动失败！请手动运行: sudo systemctl start mariadb"
    read -p "按回车退出..."
    exit 1
fi

# 2. 检查数据库和表
echo "[2/4] 检查数据库..."
if ! mysql -u root -p123456 -e "USE chat_db" 2>/dev/null; then
    echo "  初始化数据库..."
    if [ -f sql/init.sql ]; then
        mysql -u root -p123456 < sql/init.sql 2>/dev/null
        if mysql -u root -p123456 -e "USE chat_db" 2>/dev/null; then
            echo "  数据库初始化成功"
        else
            echo "  [错误] 数据库初始化失败，请检查 sql/init.sql 和 root 密码"
            read -p "按回车退出..."
            exit 1
        fi
    else
        echo "  [错误] 找不到 sql/init.sql"
        read -p "按回车退出..."
        exit 1
    fi
else
    echo "  数据库就绪"
fi

# 3. 编译程序
echo "[3/4] 检查编译..."
if [ ! -f chat_server ] || [ ! -f chat_client ]; then
    echo "  编译中..."
    # 编译服务器
    gcc -Wall -g -I. -I/usr/include/mariadb -I/usr/include/mariadb/mysql \
        -o chat_server src/server/server.c src/server/database.c \
        -L/usr/lib/x86_64-linux-gnu/ -lmariadb -lpthread 2>&1
    # 编译客户端
    gcc -Wall -g -I. $(pkg-config --cflags gtk+-2.0 2>/dev/null) \
        -o chat_client src/client/client.c \
        $(pkg-config --libs gtk+-2.0 2>/dev/null) -lpthread 2>&1
fi

if [ -f chat_server ] && [ -f chat_client ]; then
    echo "  编译完成"
else
    echo "  [错误] 编译失败，请手动运行 make all"
    read -p "按回车退出..."
    exit 1
fi

# 4. 启动服务器和客户端
echo "[4/4] 启动服务器和客户端..."

# 启动服务器窗口
cmd.exe /c "start wt.exe wsl -e bash -c 'cd \"${SCRIPT_DIR}\" && ./chat_server; read -p \"按回车关闭...\"'" 2>/dev/null
sleep 2

# 检查服务器是否启动成功（监听端口）
if ss -tlnp 2>/dev/null | grep -q "chat_server"; then
    echo "  服务器已启动"
else
    echo "  [提示] 服务器窗口已打开，请确认服务器是否正常运行"
fi

# 启动3个客户端窗口
for i in 1 2 3; do
    cmd.exe /c "start wt.exe wsl -e bash -c 'cd \"${SCRIPT_DIR}\" && GTK_IM_MODULE=fcitx XMODIFIERS=@im=fcitx ./chat_client'" 2>/dev/null
    sleep 1
done

echo ""
echo "=========================================="
echo "  启动完成！"
echo "  - 服务器窗口: 1个"
echo "  - 客户端窗口: 3个"
echo "  - 中文输入法: Ctrl+Space 切换"
echo "=========================================="
echo ""
read -p "按回车关闭此窗口..."
