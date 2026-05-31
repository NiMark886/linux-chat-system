/*
 * database.h - 数据库操作模块头文件
 * 封装MySQL数据库的增删改查操作
 */

#ifndef DATABASE_H
#define DATABASE_H

#include <mysql/mysql.h>
#include "../common/protocol.h"

/* 数据库连接信息 */
#define DB_HOST     "localhost"
#define DB_USER     "root"
#define DB_PASSWD   "123456"
#define DB_NAME     "chat_db"
#define DB_PORT     3306

/* 初始化数据库连接 */
int db_init(void);

/* 关闭数据库连接 */
void db_close(void);

/* 创建数据库和表 */
int db_create_tables(void);

/* 用户注册 - 返回0成功, -1用户已存在, -2其他错误 */
int db_register(const char *username, const char *password, const char *nickname);

/* 用户登录验证 - 返回0成功, -1用户不存在, -2密码错误 */
int db_login(const char *username, const char *password);

/* 获取用户昵称 */
int db_get_nickname(const char *username, char *nickname, int len);

/* 更新用户在线状态 */
int db_set_user_status(const char *username, int status);

/* 存储离线消息 */
int db_store_offline_msg(const char *sender, const char *receiver, const char *content);

/* 获取离线消息数量 */
int db_get_offline_count(const char *username);

/* 获取并删除离线消息 - 调用者需要释放返回的Message数组 */
Message* db_get_offline_msgs(const char *username, int *count);

/* 存储聊天记录(所有消息) */
int db_store_chat_msg(const char *sender, const char *receiver, const char *content, int is_group);

/* 获取聊天记录 - 调用者需要释放返回的Message数组 */
Message* db_get_chat_history(const char *user1, const char *user2, int *count);

/* 获取群聊记录 - 调用者需要释放返回的Message数组 */
Message* db_get_group_history(const char *group_name, int *count);

/* 获取所有注册用户 - 写入buf，格式: "nickname(username,status),..." */
int db_get_all_users(char *buf, int buf_size);

/* 创建群聊 */
int db_create_group(const char *group_name, const char *owner);

/* 添加群成员 */
int db_add_group_member(const char *group_name, const char *username);

/* 移除群成员 */
int db_remove_group_member(const char *group_name, const char *username);

/* 解散群聊 */
int db_disband_group(const char *group_name);

/* 获取用户所在的群聊列表 - 写入buf，格式: "group1,group2,..." */
int db_get_user_groups(const char *username, char *buf, int buf_size);

/* 获取群成员列表 - 写入buf，格式: "user1,user2,..." */
int db_get_group_members(const char *group_name, char *buf, int buf_size);

/* 获取群主 */
int db_get_group_owner(const char *group_name, char *owner, int len);

/* 获取所有群聊 - 写入buf，格式: "group_name:owner,..." */
int db_get_all_groups(char *buf, int buf_size);

#endif /* DATABASE_H */
