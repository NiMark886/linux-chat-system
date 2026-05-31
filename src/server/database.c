/*
 * database.c - 数据库操作模块实现
 * 使用MySQL C API实现用户管理和消息存储
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "database.h"

static MYSQL *conn = NULL;

/* 获取当前时间字符串 */
static void get_current_time(char *buf, int len) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(buf, len, "%Y-%m-%d %H:%M:%S", t);
}

/* 初始化数据库连接 */
int db_init(void) {
    conn = mysql_init(NULL);
    if (conn == NULL) {
        fprintf(stderr, "mysql_init() failed\n");
        return -1;
    }

    if (mysql_real_connect(conn, DB_HOST, DB_USER, DB_PASSWD,
                           DB_NAME, DB_PORT, NULL, 0) == NULL) {
        fprintf(stderr, "mysql_real_connect() failed: %s\n", mysql_error(conn));
        mysql_close(conn);
        conn = NULL;
        return -1;
    }

    printf("[DB] 数据库连接成功\n");
    return 0;
}

/* 关闭数据库连接 */
void db_close(void) {
    if (conn) {
        mysql_close(conn);
        conn = NULL;
        printf("[DB] 数据库连接已关闭\n");
    }
}

/* 创建数据库和表 */
int db_create_tables(void) {
    MYSQL *init_conn;
    const char *create_db = "CREATE DATABASE IF NOT EXISTS chat_db "
                            "DEFAULT CHARACTER SET utf8mb4";
    const char *create_users =
        "CREATE TABLE IF NOT EXISTS chat_db.users ("
        "  id INT AUTO_INCREMENT PRIMARY KEY,"
        "  username VARCHAR(32) NOT NULL UNIQUE,"
        "  password VARCHAR(64) NOT NULL,"
        "  nickname VARCHAR(32) NOT NULL,"
        "  status INT DEFAULT 0,"
        "  created_at DATETIME DEFAULT CURRENT_TIMESTAMP"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

    const char *create_msgs =
        "CREATE TABLE IF NOT EXISTS chat_db.messages ("
        "  id INT AUTO_INCREMENT PRIMARY KEY,"
        "  sender VARCHAR(32) NOT NULL,"
        "  receiver VARCHAR(32) NOT NULL,"
        "  content TEXT NOT NULL,"
        "  sent_at DATETIME DEFAULT CURRENT_TIMESTAMP,"
        "  delivered INT DEFAULT 0"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

    /* 先连接到MySQL(不指定数据库)来创建数据库 */
    init_conn = mysql_init(NULL);
    if (init_conn == NULL) return -1;

    if (mysql_real_connect(init_conn, DB_HOST, DB_USER, DB_PASSWD,
                           NULL, DB_PORT, NULL, 0) == NULL) {
        fprintf(stderr, "连接MySQL失败: %s\n", mysql_error(init_conn));
        mysql_close(init_conn);
        return -1;
    }

    if (mysql_query(init_conn, create_db)) {
        fprintf(stderr, "创建数据库失败: %s\n", mysql_error(init_conn));
        mysql_close(init_conn);
        return -1;
    }

    if (mysql_query(init_conn, create_users)) {
        fprintf(stderr, "创建users表失败: %s\n", mysql_error(init_conn));
        mysql_close(init_conn);
        return -1;
    }

    if (mysql_query(init_conn, create_msgs)) {
        fprintf(stderr, "创建messages表失败: %s\n", mysql_error(init_conn));
        mysql_close(init_conn);
        return -1;
    }

    const char *create_history =
        "CREATE TABLE IF NOT EXISTS chat_db.chat_history ("
        "  id INT AUTO_INCREMENT PRIMARY KEY,"
        "  sender VARCHAR(32) NOT NULL,"
        "  receiver VARCHAR(32) NOT NULL,"
        "  content TEXT NOT NULL,"
        "  is_group INT DEFAULT 0,"
        "  sent_at DATETIME DEFAULT CURRENT_TIMESTAMP,"
        "  INDEX idx_sender (sender),"
        "  INDEX idx_receiver (receiver)"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

    if (mysql_query(init_conn, create_history)) {
        fprintf(stderr, "创建chat_history表失败: %s\n", mysql_error(init_conn));
        mysql_close(init_conn);
        return -1;
    }

    const char *create_groups =
        "CREATE TABLE IF NOT EXISTS chat_db.groups_tbl ("
        "  id INT AUTO_INCREMENT PRIMARY KEY,"
        "  group_name VARCHAR(32) NOT NULL UNIQUE,"
        "  owner VARCHAR(32) NOT NULL,"
        "  created_at DATETIME DEFAULT CURRENT_TIMESTAMP,"
        "  INDEX idx_group_name (group_name)"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

    const char *create_group_members =
        "CREATE TABLE IF NOT EXISTS chat_db.group_members ("
        "  id INT AUTO_INCREMENT PRIMARY KEY,"
        "  group_name VARCHAR(32) NOT NULL,"
        "  username VARCHAR(32) NOT NULL,"
        "  UNIQUE KEY uk_member (group_name, username),"
        "  INDEX idx_group (group_name),"
        "  INDEX idx_user (username)"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

    if (mysql_query(init_conn, create_groups)) {
        fprintf(stderr, "创建groups表失败: %s\n", mysql_error(init_conn));
        mysql_close(init_conn);
        return -1;
    }

    if (mysql_query(init_conn, create_group_members)) {
        fprintf(stderr, "创建group_members表失败: %s\n", mysql_error(init_conn));
        mysql_close(init_conn);
        return -1;
    }

    mysql_close(init_conn);
    printf("[DB] 数据库和表创建成功\n");
    return 0;
}

/* 用户注册 */
int db_register(const char *username, const char *password, const char *nickname) {
    char query[512];
    MYSQL_RES *res;

    if (!conn) return -2;

    /* 检查用户名是否已存在 */
    snprintf(query, sizeof(query),
             "SELECT id FROM chat_db.users WHERE username='%s'", username);
    if (mysql_query(conn, query)) {
        fprintf(stderr, "查询失败: %s\n", mysql_error(conn));
        return -2;
    }

    res = mysql_store_result(conn);
    if (res && mysql_num_rows(res) > 0) {
        mysql_free_result(res);
        return -1;  /* 用户已存在 */
    }
    if (res) mysql_free_result(res);

    /* 插入新用户 */
    snprintf(query, sizeof(query),
             "INSERT INTO chat_db.users(username, password, nickname) "
             "VALUES('%s', '%s', '%s')",
             username, password, nickname);
    if (mysql_query(conn, query)) {
        fprintf(stderr, "插入用户失败: %s\n", mysql_error(conn));
        return -2;
    }

    printf("[DB] 用户注册成功: %s\n", username);
    return 0;
}

/* 用户登录验证 */
int db_login(const char *username, const char *password) {
    char query[512];
    MYSQL_RES *res;
    MYSQL_ROW row;

    if (!conn) return -2;

    snprintf(query, sizeof(query),
             "SELECT password FROM chat_db.users WHERE username='%s'", username);
    if (mysql_query(conn, query)) {
        fprintf(stderr, "查询失败: %s\n", mysql_error(conn));
        return -2;
    }

    res = mysql_store_result(conn);
    if (res == NULL || mysql_num_rows(res) == 0) {
        if (res) mysql_free_result(res);
        return -1;  /* 用户不存在 */
    }

    row = mysql_fetch_row(res);
    if (strcmp(row[0], password) != 0) {
        mysql_free_result(res);
        return -2;  /* 密码错误 */
    }

    mysql_free_result(res);
    printf("[DB] 用户登录验证通过: %s\n", username);
    return 0;
}

/* 获取用户昵称 */
int db_get_nickname(const char *username, char *nickname, int len) {
    char query[512];
    MYSQL_RES *res;
    MYSQL_ROW row;

    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "SELECT nickname FROM chat_db.users WHERE username='%s'", username);
    if (mysql_query(conn, query)) return -1;

    res = mysql_store_result(conn);
    if (res == NULL || mysql_num_rows(res) == 0) {
        if (res) mysql_free_result(res);
        return -1;
    }

    row = mysql_fetch_row(res);
    strncpy(nickname, row[0], len - 1);
    nickname[len - 1] = '\0';
    mysql_free_result(res);
    return 0;
}

/* 更新用户在线状态 */
int db_set_user_status(const char *username, int status) {
    char query[256];

    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "UPDATE chat_db.users SET status=%d WHERE username='%s'",
             status, username);
    if (mysql_query(conn, query)) return -1;
    return 0;
}

/* 存储离线消息通知(内容已在chat_history中) */
int db_store_offline_msg(const char *sender, const char *receiver, const char *content) {
    char query[512];
    char time_buf[32];

    if (!conn) return -1;

    get_current_time(time_buf, sizeof(time_buf));
    snprintf(query, sizeof(query),
             "INSERT INTO chat_db.messages(sender, receiver, content, sent_at, delivered) "
             "VALUES('%s', '%s', '', '%s', 0)",
             sender, receiver, time_buf);
    if (mysql_query(conn, query)) {
        fprintf(stderr, "存储离线消息通知失败: %s\n", mysql_error(conn));
        return -1;
    }
    return 0;
}

/* 获取离线消息数量 */
int db_get_offline_count(const char *username) {
    char query[256];
    MYSQL_RES *res;
    MYSQL_ROW row;
    int count = 0;

    if (!conn) return 0;

    snprintf(query, sizeof(query),
             "SELECT COUNT(*) FROM chat_db.messages "
             "WHERE receiver='%s' AND delivered=0", username);
    if (mysql_query(conn, query)) return 0;

    res = mysql_store_result(conn);
    if (res == NULL) return 0;

    row = mysql_fetch_row(res);
    count = atoi(row[0]);
    mysql_free_result(res);
    return count;
}

/* 获取并删除离线消息 */
Message* db_get_offline_msgs(const char *username, int *count) {
    char query[512];
    MYSQL_RES *res;
    MYSQL_ROW row;
    Message *msgs = NULL;
    int n, i;

    if (!conn) { *count = 0; return NULL; }

    snprintf(query, sizeof(query),
             "SELECT sender, content, sent_at FROM chat_db.messages "
             "WHERE receiver='%s' AND delivered=0 ORDER BY sent_at", username);
    if (mysql_query(conn, query)) { *count = 0; return NULL; }

    res = mysql_store_result(conn);
    if (res == NULL) { *count = 0; return NULL; }

    n = mysql_num_rows(res);
    if (n == 0) {
        mysql_free_result(res);
        *count = 0;
        return NULL;
    }

    msgs = (Message *)calloc(n, sizeof(Message));
    if (msgs == NULL) {
        mysql_free_result(res);
        *count = 0;
        return NULL;
    }

    for (i = 0; i < n; i++) {
        row = mysql_fetch_row(res);
        msgs[i].type = MSG_OFFLINE_MSG;
        strncpy(msgs[i].sender, row[0], MAX_NAME_LEN - 1);
        strncpy(msgs[i].receiver, username, MAX_NAME_LEN - 1);
        strncpy(msgs[i].content, row[1], MAX_MSG_LEN - 1);
    }
    mysql_free_result(res);

    /* 标记为已送达 */
    snprintf(query, sizeof(query),
             "UPDATE chat_db.messages SET delivered=1 "
             "WHERE receiver='%s' AND delivered=0", username);
    mysql_query(conn, query);

    *count = n;
    return msgs;
}

/* 存储聊天记录 */
int db_store_chat_msg(const char *sender, const char *receiver, const char *content, int is_group) {
    char query[1024];
    char time_buf[32];

    if (!conn) return -1;

    get_current_time(time_buf, sizeof(time_buf));
    snprintf(query, sizeof(query),
             "INSERT INTO chat_db.chat_history(sender, receiver, content, is_group, sent_at) "
             "VALUES('%s', '%s', '%s', %d, '%s')",
             sender, receiver, content, is_group, time_buf);
    if (mysql_query(conn, query)) {
        fprintf(stderr, "存储聊天记录失败: %s\n", mysql_error(conn));
        return -1;
    }
    return 0;
}

/* 获取聊天记录 */
Message* db_get_chat_history(const char *user1, const char *user2, int *count) {
    char query[512];
    MYSQL_RES *res;
    MYSQL_ROW row;
    Message *msgs = NULL;
    int n, i;

    if (!conn) { *count = 0; return NULL; }

    if (user2 != NULL) {
        snprintf(query, sizeof(query),
                 "SELECT sender, receiver, content, sent_at FROM chat_db.chat_history "
                 "WHERE (sender='%s' AND receiver='%s') OR (sender='%s' AND receiver='%s') "
                 "ORDER BY sent_at DESC LIMIT 50",
                 user1, user2, user2, user1);
    } else {
        snprintf(query, sizeof(query),
                 "SELECT sender, receiver, content, sent_at FROM chat_db.chat_history "
                 "WHERE sender='%s' OR receiver='%s' "
                 "ORDER BY sent_at DESC LIMIT 50",
                 user1, user1);
    }
    if (mysql_query(conn, query)) { *count = 0; return NULL; }

    res = mysql_store_result(conn);
    if (res == NULL) { *count = 0; return NULL; }

    n = mysql_num_rows(res);
    if (n == 0) {
        mysql_free_result(res);
        *count = 0;
        return NULL;
    }

    msgs = (Message *)calloc(n, sizeof(Message));
    if (msgs == NULL) {
        mysql_free_result(res);
        *count = 0;
        return NULL;
    }

    for (i = 0; i < n; i++) {
        row = mysql_fetch_row(res);
        msgs[i].type = MSG_HISTORY;
        strncpy(msgs[i].sender, row[0], MAX_NAME_LEN - 1);
        strncpy(msgs[i].receiver, row[1], MAX_NAME_LEN - 1);
        strncpy(msgs[i].content, row[2], MAX_MSG_LEN - 1);
        strncpy(msgs[i].extra, row[3], MAX_MSG_LEN - 1);  /* sent_at */
    }
    mysql_free_result(res);

    *count = n;
    return msgs;
}

/* 获取群聊记录 */
Message* db_get_group_history(const char *group_name, int *count) {
    char query[512];
    MYSQL_RES *res;
    MYSQL_ROW row;
    Message *msgs = NULL;
    int n, i;

    if (!conn) { *count = 0; return NULL; }

    snprintf(query, sizeof(query),
             "SELECT sender, receiver, content, sent_at FROM chat_db.chat_history "
             "WHERE receiver='%s' AND is_group=1 "
             "ORDER BY sent_at DESC LIMIT 50",
             group_name);
    if (mysql_query(conn, query)) { *count = 0; return NULL; }

    res = mysql_store_result(conn);
    if (res == NULL) { *count = 0; return NULL; }

    n = mysql_num_rows(res);
    if (n == 0) {
        mysql_free_result(res);
        *count = 0;
        return NULL;
    }

    msgs = (Message *)calloc(n, sizeof(Message));
    if (msgs == NULL) {
        mysql_free_result(res);
        *count = 0;
        return NULL;
    }

    for (i = 0; i < n; i++) {
        row = mysql_fetch_row(res);
        msgs[i].type = MSG_HISTORY;
        strncpy(msgs[i].sender, row[0], MAX_NAME_LEN - 1);
        strncpy(msgs[i].receiver, row[1], MAX_NAME_LEN - 1);
        strncpy(msgs[i].content, row[2], MAX_MSG_LEN - 1);
        strncpy(msgs[i].extra, row[3], MAX_MSG_LEN - 1);  /* sent_at */
    }
    mysql_free_result(res);

    *count = n;
    return msgs;
}

/* 获取所有注册用户 */
int db_get_all_users(char *buf, int buf_size) {
    char query[256];
    MYSQL_RES *res;
    MYSQL_ROW row;
    int n, i, len;

    buf[0] = '\0';
    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "SELECT username, nickname, status FROM chat_db.users ORDER BY username");
    if (mysql_query(conn, query)) {
        fprintf(stderr, "查询用户列表失败: %s\n", mysql_error(conn));
        return -1;
    }

    res = mysql_store_result(conn);
    if (res == NULL) return -1;

    n = mysql_num_rows(res);
    len = 0;
    for (i = 0; i < n; i++) {
        row = mysql_fetch_row(res);
        if (i > 0) {
            len += snprintf(buf + len, buf_size - len, ",");
        }
        /* 格式: nickname(username,0/1) */
        len += snprintf(buf + len, buf_size - len, "%s(%s,%s)",
                        row[1], row[0], row[2]);
    }
    mysql_free_result(res);

    printf("[DB] 获取用户列表: %d 个用户, 内容: %s\n", n, buf);
    return 0;
}

/* 创建群聊 */
int db_create_group(const char *group_name, const char *owner) {
    char query[512];

    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "INSERT INTO chat_db.groups_tbl(group_name, owner) VALUES('%s', '%s')",
             group_name, owner);
    if (mysql_query(conn, query)) {
        fprintf(stderr, "创建群聊失败: %s\n", mysql_error(conn));
        return -1;
    }

    /* 群主也加入成员表 */
    snprintf(query, sizeof(query),
             "INSERT INTO chat_db.group_members(group_name, username) VALUES('%s', '%s')",
             group_name, owner);
    mysql_query(conn, query);

    printf("[DB] 创建群聊: %s, 群主: %s\n", group_name, owner);
    return 0;
}

/* 添加群成员 */
int db_add_group_member(const char *group_name, const char *username) {
    char query[512];

    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "INSERT IGNORE INTO chat_db.group_members(group_name, username) VALUES('%s', '%s')",
             group_name, username);
    if (mysql_query(conn, query)) {
        fprintf(stderr, "添加群成员失败: %s\n", mysql_error(conn));
        return -1;
    }
    return 0;
}

/* 移除群成员 */
int db_remove_group_member(const char *group_name, const char *username) {
    char query[512];

    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "DELETE FROM chat_db.group_members WHERE group_name='%s' AND username='%s'",
             group_name, username);
    if (mysql_query(conn, query)) {
        fprintf(stderr, "移除群成员失败: %s\n", mysql_error(conn));
        return -1;
    }
    return 0;
}

/* 解散群聊 */
int db_disband_group(const char *group_name) {
    char query[256];

    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "DELETE FROM chat_db.group_members WHERE group_name='%s'", group_name);
    mysql_query(conn, query);

    snprintf(query, sizeof(query),
             "DELETE FROM chat_db.groups_tbl WHERE group_name='%s'", group_name);
    if (mysql_query(conn, query)) {
        fprintf(stderr, "解散群聊失败: %s\n", mysql_error(conn));
        return -1;
    }

    printf("[DB] 解散群聊: %s\n", group_name);
    return 0;
}

/* 获取用户所在的群聊列表 */
int db_get_user_groups(const char *username, char *buf, int buf_size) {
    char query[512];
    MYSQL_RES *res;
    MYSQL_ROW row;
    int n, i;
    int first = 1;

    buf[0] = '\0';
    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "SELECT g.group_name, g.owner FROM chat_db.groups_tbl g "
             "JOIN chat_db.group_members gm ON g.group_name = gm.group_name "
             "WHERE gm.username='%s'",
             username);
    if (mysql_query(conn, query)) return -1;

    res = mysql_store_result(conn);
    if (res == NULL) return -1;

    n = mysql_num_rows(res);
    for (i = 0; i < n; i++) {
        row = mysql_fetch_row(res);
        if (!first) strncat(buf, ",", buf_size - strlen(buf) - 1);
        /* 格式: group_name:owner */
        char entry[128];
        snprintf(entry, sizeof(entry), "%s:%s", row[0], row[1]);
        strncat(buf, entry, buf_size - strlen(buf) - 1);
        first = 0;
    }
    mysql_free_result(res);
    return 0;
}

/* 获取群成员列表 */
int db_get_group_members(const char *group_name, char *buf, int buf_size) {
    char query[512];
    MYSQL_RES *res;
    MYSQL_ROW row;
    int n, i;
    int first = 1;

    buf[0] = '\0';
    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "SELECT username FROM chat_db.group_members WHERE group_name='%s'",
             group_name);
    if (mysql_query(conn, query)) return -1;

    res = mysql_store_result(conn);
    if (res == NULL) return -1;

    n = mysql_num_rows(res);
    for (i = 0; i < n; i++) {
        row = mysql_fetch_row(res);
        if (!first) strncat(buf, ",", buf_size - strlen(buf) - 1);
        strncat(buf, row[0], buf_size - strlen(buf) - 1);
        first = 0;
    }
    mysql_free_result(res);
    return 0;
}

/* 获取群主 */
int db_get_group_owner(const char *group_name, char *owner, int len) {
    char query[256];
    MYSQL_RES *res;
    MYSQL_ROW row;

    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "SELECT owner FROM chat_db.groups_tbl WHERE group_name='%s'", group_name);
    if (mysql_query(conn, query)) return -1;

    res = mysql_store_result(conn);
    if (res == NULL || mysql_num_rows(res) == 0) {
        if (res) mysql_free_result(res);
        return -1;
    }

    row = mysql_fetch_row(res);
    strncpy(owner, row[0], len - 1);
    owner[len - 1] = '\0';
    mysql_free_result(res);
    return 0;
}

/* 获取所有群聊 */
int db_get_all_groups(char *buf, int buf_size) {
    char query[256];
    MYSQL_RES *res;
    MYSQL_ROW row;
    int n, i;
    int first = 1;

    buf[0] = '\0';
    if (!conn) return -1;

    snprintf(query, sizeof(query),
             "SELECT group_name, owner FROM chat_db.groups_tbl");
    if (mysql_query(conn, query)) return -1;

    res = mysql_store_result(conn);
    if (res == NULL) return -1;

    n = mysql_num_rows(res);
    for (i = 0; i < n; i++) {
        row = mysql_fetch_row(res);
        if (!first) strncat(buf, ",", buf_size - strlen(buf) - 1);
        char entry[128];
        snprintf(entry, sizeof(entry), "%s:%s", row[0], row[1]);
        strncat(buf, entry, buf_size - strlen(buf) - 1);
        first = 0;
    }
    mysql_free_result(res);
    return 0;
}
