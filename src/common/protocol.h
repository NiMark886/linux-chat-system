/*
 * protocol.h - 通信协议定义
 * 定义客户端和服务器之间的消息格式和类型
 */

#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <time.h>

#define MAX_NAME_LEN    32
#define MAX_PASSWD_LEN  64
#define MAX_MSG_LEN     512
#define MAX_USERS       100
#define MAX_GROUP_MEMBERS 50
#define MAX_GROUPS      20
#define SERVER_PORT     8888
#define SERVER_IP       "127.0.0.1"

/* 消息类型定义 */
enum MsgType {
    MSG_REGISTER = 1,   /* 注册请求 */
    MSG_LOGIN,          /* 登录请求 */
    MSG_LOGOUT,         /* 登出请求 */
    MSG_CHAT,           /* 私聊消息 */
    MSG_BROADCAST,      /* 群发消息 */
    MSG_USER_LIST,      /* 在线用户列表请求 */
    MSG_RESPONSE,       /* 服务器响应 */
    MSG_USER_ONLINE,    /* 用户上线通知 */
    MSG_USER_OFFLINE,   /* 用户下线通知 */
    MSG_HISTORY,        /* 聊天记录 */
    MSG_OFFLINE_MSG,    /* 离线消息 */
    MSG_CREATE_GROUP,   /* 创建群聊 */
    MSG_GROUP_CHAT,     /* 群聊消息 */
    MSG_INVITE_GROUP,   /* 邀请加入群聊 */
    MSG_KICK_GROUP,     /* 踢出群聊 */
    MSG_LEAVE_GROUP,    /* 退出群聊 */
    MSG_DISBAND_GROUP,  /* 解散群聊 */
    MSG_GROUP_LIST,     /* 群聊列表 */
    MSG_GROUP_INFO      /* 群聊信息 */
};

/* 响应状态码 */
enum StatusCode {
    STATUS_OK = 0,          /* 成功 */
    STATUS_ERR_EXIST,       /* 用户已存在 */
    STATUS_ERR_NOTFOUND,    /* 用户不存在 */
    STATUS_ERR_PASSWD,      /* 密码错误 */
    STATUS_ERR_ONLINE,      /* 用户已在线 */
    STATUS_ERR_FULL,        /* 服务器已满 */
    STATUS_ERR_UNKNOWN      /* 未知错误 */
};

/* 消息结构体 */
typedef struct {
    int type;                       /* 消息类型 */
    int status;                     /* 状态码 */
    char sender[MAX_NAME_LEN];      /* 发送者用户名 */
    char receiver[MAX_NAME_LEN];    /* 接收者用户名(或群名) */
    char content[MAX_MSG_LEN];      /* 消息内容 */
    char nickname[MAX_NAME_LEN];    /* 昵称 */
    char extra[MAX_MSG_LEN];        /* 额外数据(成员列表等) */
    time_t timestamp;               /* 时间戳 */
} Message;

/* 在线用户信息 */
typedef struct {
    int sockfd;                     /* socket文件描述符 */
    char username[MAX_NAME_LEN];    /* 用户名 */
    char nickname[MAX_NAME_LEN];    /* 昵称 */
    int is_online;                  /* 是否在线 */
} UserInfo;

/* 群聊信息 */
typedef struct {
    char group_name[MAX_NAME_LEN];         /* 群名 */
    char owner[MAX_NAME_LEN];              /* 群主用户名 */
    char members[MAX_GROUP_MEMBERS][MAX_NAME_LEN]; /* 成员列表 */
    int member_count;                      /* 成员数量 */
    int is_active;                         /* 是否存在 */
} GroupInfo;

#endif /* PROTOCOL_H */
