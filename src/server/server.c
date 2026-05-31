/*
 * server.c - 聊天服务器主程序
 * 使用select实现多客户端并发处理
 * 功能: 用户注册、登录、私聊、群聊、离线消息
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <time.h>
#include "../common/protocol.h"
#include "database.h"

/* 全局变量 */
static UserInfo online_users[MAX_USERS];
static int online_count = 0;
static int pending_fds[MAX_USERS];
static int pending_count = 0;
static int server_sockfd;
static int running = 1;

/* 群聊列表 */
static GroupInfo groups[MAX_GROUPS];
static int group_count = 0;

/* 函数声明 */
static void handle_signal(int sig);
static int create_server_socket(int port);
static int find_user_by_fd(int fd);
static int find_user_by_name(const char *name);
static void add_online_user(int fd, const char *username, const char *nickname);
static void remove_online_user(int fd);
static void send_response(int fd, int type, int status, const char *content);
static void broadcast_online_users(void);
static void handle_register(int fd, Message *msg);
static void handle_login(int fd, Message *msg);
static void handle_logout(int fd, Message *msg);
static void handle_chat(int fd, Message *msg);
static void handle_broadcast(int fd, Message *msg);
static void handle_client_message(int fd);
static void send_offline_messages(int fd, const char *username);
static void send_chat_history(int fd, const char *username);
static void send_user_groups(int fd, const char *username);
static GroupInfo* find_group(const char *group_name);
static void handle_create_group(int fd, Message *msg);
static void handle_group_chat(int fd, Message *msg);
static void handle_invite_group(int fd, Message *msg);
static void handle_kick_group(int fd, Message *msg);
static void handle_leave_group(int fd, Message *msg);
static void handle_disband_group(int fd, Message *msg);

/* 信号处理 */
static void handle_signal(int sig) {
    printf("\n[SERVER] 收到信号 %d，正在关闭服务器...\n", sig);
    running = 0;
}

/* 创建服务器socket */
static int create_server_socket(int port) {
    int sockfd;
    int opt = 1;
    struct sockaddr_in addr;

    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0) {
        perror("socket() failed");
        return -1;
    }

    setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind() failed");
        close(sockfd);
        return -1;
    }

    if (listen(sockfd, 10) < 0) {
        perror("listen() failed");
        close(sockfd);
        return -1;
    }

    printf("[SERVER] 服务器启动，监听端口 %d\n", port);
    return sockfd;
}

/* 根据fd查找在线用户 */
static int find_user_by_fd(int fd) {
    int i;
    for (i = 0; i < MAX_USERS; i++) {
        if (online_users[i].is_online && online_users[i].sockfd == fd)
            return i;
    }
    return -1;
}

/* 根据用户名查找在线用户 */
static int find_user_by_name(const char *name) {
    int i;
    for (i = 0; i < MAX_USERS; i++) {
        if (online_users[i].is_online &&
            strcmp(online_users[i].username, name) == 0)
            return i;
    }
    return -1;
}

/* 添加在线用户 */
static void add_online_user(int fd, const char *username, const char *nickname) {
    int i, j;
    for (i = 0; i < MAX_USERS; i++) {
        if (!online_users[i].is_online) {
            online_users[i].sockfd = fd;
            strncpy(online_users[i].username, username, MAX_NAME_LEN - 1);
            strncpy(online_users[i].nickname, nickname, MAX_NAME_LEN - 1);
            online_users[i].is_online = 1;
            online_count++;
            printf("[SERVER] 用户 %s 上线 (fd=%d)，当前在线: %d\n",
                   username, fd, online_count);

            /* 广播上线通知给其他在线用户 */
            Message notify;
            memset(&notify, 0, sizeof(notify));
            notify.type = MSG_USER_ONLINE;
            strncpy(notify.sender, username, MAX_NAME_LEN - 1);
            strncpy(notify.nickname, nickname, MAX_NAME_LEN - 1);
            snprintf(notify.content, MAX_MSG_LEN, "📢 %s(%s) 上线了", nickname, username);
            for (j = 0; j < MAX_USERS; j++) {
                if (online_users[j].is_online && online_users[j].sockfd != fd) {
                    send(online_users[j].sockfd, &notify, sizeof(notify), 0);
                }
            }
            return;
        }
    }
}

/* 移除在线用户 */
static void remove_online_user(int fd) {
    int i, j;
    for (i = 0; i < MAX_USERS; i++) {
        if (online_users[i].is_online && online_users[i].sockfd == fd) {
            printf("[SERVER] 用户 %s 下线 (fd=%d)\n",
                   online_users[i].username, fd);

            /* 广播下线通知给其他在线用户 */
            Message notify;
            memset(&notify, 0, sizeof(notify));
            notify.type = MSG_USER_OFFLINE;
            strncpy(notify.sender, online_users[i].username, MAX_NAME_LEN - 1);
            strncpy(notify.nickname, online_users[i].nickname, MAX_NAME_LEN - 1);
            snprintf(notify.content, MAX_MSG_LEN, "📢 %s(%s) 下线了",
                     online_users[i].nickname, online_users[i].username);

            db_set_user_status(online_users[i].username, 0);
            online_users[i].is_online = 0;
            online_count--;

            for (j = 0; j < MAX_USERS; j++) {
                if (online_users[j].is_online) {
                    send(online_users[j].sockfd, &notify, sizeof(notify), 0);
                }
            }
            return;
        }
    }
}

/* 发送响应消息 */
static void send_response(int fd, int type, int status, const char *content) {
    Message resp;
    memset(&resp, 0, sizeof(resp));
    resp.type = type;
    resp.status = status;
    if (content)
        strncpy(resp.content, content, MAX_MSG_LEN - 1);
    send(fd, &resp, sizeof(resp), 0);
}

/* 广播用户列表给所有用户(包含离线用户) */
static void broadcast_online_users(void) {
    Message msg;
    int i;

    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_USER_LIST;

    /* 从数据库获取所有用户，格式: nickname(username,status),... */
    db_get_all_users(msg.content, MAX_MSG_LEN);

    for (i = 0; i < MAX_USERS; i++) {
        if (online_users[i].is_online) {
            send(online_users[i].sockfd, &msg, sizeof(msg), 0);
        }
    }
}

/* 查找群聊 */
static GroupInfo* find_group(const char *group_name) {
    int i;
    for (i = 0; i < MAX_GROUPS; i++) {
        if (groups[i].is_active && strcmp(groups[i].group_name, group_name) == 0) {
            return &groups[i];
        }
    }
    return NULL;
}

/* 处理注册请求 */
static void handle_register(int fd, Message *msg) {
    int ret = db_register(msg->sender, msg->content, msg->nickname);
    if (ret == 0) {
        send_response(fd, MSG_RESPONSE, STATUS_OK, "注册成功");
        printf("[SERVER] 注册成功: %s\n", msg->sender);
    } else if (ret == -1) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_EXIST, "用户名已存在");
    } else {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_UNKNOWN, "注册失败");
    }
}

/* 处理登录请求 */
static void handle_login(int fd, Message *msg) {
    char nickname[MAX_NAME_LEN] = {0};
    int ret;

    if (find_user_by_name(msg->sender) >= 0) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_ONLINE, "用户已在线");
        return;
    }

    ret = db_login(msg->sender, msg->content);
    if (ret == 0) {
        db_get_nickname(msg->sender, nickname, sizeof(nickname));
        add_online_user(fd, msg->sender, nickname);
        db_set_user_status(msg->sender, 1);
        send_response(fd, MSG_RESPONSE, STATUS_OK, "登录成功");
        broadcast_online_users();
        send_chat_history(fd, msg->sender);
        send_user_groups(fd, msg->sender);
        printf("[SERVER] 登录成功: %s (%s)\n", msg->sender, nickname);
    } else if (ret == -1) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_NOTFOUND, "用户不存在");
    } else {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_PASSWD, "密码错误");
    }
}

/* 处理登出请求 */
static void handle_logout(int fd, Message *msg) {
    int idx = find_user_by_fd(fd);
    if (idx >= 0) {
        db_set_user_status(online_users[idx].username, 0);
        remove_online_user(fd);
        broadcast_online_users();
    }
}

/* 处理私聊消息 */
static void handle_chat(int fd, Message *msg) {
    int sender_idx = find_user_by_fd(fd);
    if (sender_idx < 0) return;

    strncpy(msg->sender, online_users[sender_idx].username, MAX_NAME_LEN - 1);
    strncpy(msg->nickname, online_users[sender_idx].nickname, MAX_NAME_LEN - 1);

    /* 存储聊天记录 */
    db_store_chat_msg(msg->sender, msg->receiver, msg->content, 0);

    int recv_idx = find_user_by_name(msg->receiver);
    if (recv_idx >= 0) {
        send(online_users[recv_idx].sockfd, msg, sizeof(Message), 0);
        printf("[SERVER] 消息转发: %s -> %s\n", msg->sender, msg->receiver);
    } else {
        db_store_offline_msg(msg->sender, msg->receiver, msg->content);
        send_response(fd, MSG_RESPONSE, STATUS_OK, "对方不在线，消息已保存");
        printf("[SERVER] 离线消息存储: %s -> %s\n", msg->sender, msg->receiver);
    }
}

/* 处理群发消息 */
static void handle_broadcast(int fd, Message *msg) {
    int i;
    int sender_idx = find_user_by_fd(fd);
    if (sender_idx < 0) return;

    strncpy(msg->sender, online_users[sender_idx].username, MAX_NAME_LEN - 1);
    strncpy(msg->nickname, online_users[sender_idx].nickname, MAX_NAME_LEN - 1);

    /* 存储聊天记录 */
    db_store_chat_msg(msg->sender, "[所有人]", msg->content, 0);

    /* 发送给所有在线用户(除了发送者) */
    for (i = 0; i < MAX_USERS; i++) {
        if (online_users[i].is_online && online_users[i].sockfd != fd) {
            send(online_users[i].sockfd, msg, sizeof(Message), 0);
        }
    }
    printf("[SERVER] 群发消息: %s -> 所有人\n", msg->sender);
}

/* 处理创建群聊 */
static void handle_create_group(int fd, Message *msg) {
    int i;
    int sender_idx = find_user_by_fd(fd);
    if (sender_idx < 0) return;

    /* 检查群名是否已存在 */
    if (find_group(msg->receiver) != NULL) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_EXIST, "群名已存在");
        return;
    }

    /* 创建新群聊 */
    GroupInfo *group = NULL;
    for (i = 0; i < MAX_GROUPS; i++) {
        if (!groups[i].is_active) {
            group = &groups[i];
            break;
        }
    }

    if (group == NULL) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_FULL, "群聊数量已满");
        return;
    }

    strncpy(group->group_name, msg->receiver, MAX_NAME_LEN - 1);
    strncpy(group->owner, online_users[sender_idx].username, MAX_NAME_LEN - 1);
    group->member_count = 0;
    group->is_active = 1;

    /* 保存到数据库 */
    db_create_group(msg->receiver, online_users[sender_idx].username);

    /* 解析成员列表 (extra字段) */
    char *members_str = strdup(msg->extra);
    char *token = strtok(members_str, ",");
    while (token != NULL && group->member_count < MAX_GROUP_MEMBERS) {
        strncpy(group->members[group->member_count], token, MAX_NAME_LEN - 1);
        group->member_count++;
        /* 保存成员到数据库(群主已在db_create_group中添加) */
        if (strcmp(token, online_users[sender_idx].username) != 0) {
            db_add_group_member(msg->receiver, token);
        }
        token = strtok(NULL, ",");
    }
    free(members_str);

    group_count++;
    printf("[SERVER] 创建群聊: %s, 群主: %s, 成员数: %d\n",
           group->group_name, group->owner, group->member_count);

    /* 通知所有成员 */
    Message notify;
    memset(&notify, 0, sizeof(notify));
    notify.type = MSG_CREATE_GROUP;
    strncpy(notify.receiver, group->group_name, MAX_NAME_LEN - 1);
    strncpy(notify.sender, group->owner, MAX_NAME_LEN - 1);
    /* 构建成员列表放入extra */
    notify.extra[0] = '\0';
    for (i = 0; i < group->member_count; i++) {
        if (i > 0) strcat(notify.extra, ",");
        strcat(notify.extra, group->members[i]);
    }

    for (i = 0; i < group->member_count; i++) {
        int idx = find_user_by_name(group->members[i]);
        if (idx >= 0) {
            send(online_users[idx].sockfd, &notify, sizeof(Message), 0);
        }
    }

    send_response(fd, MSG_RESPONSE, STATUS_OK, "群聊创建成功");
}

/* 处理群聊消息 */
static void handle_group_chat(int fd, Message *msg) {
    int i;
    int sender_idx = find_user_by_fd(fd);
    if (sender_idx < 0) return;

    GroupInfo *group = find_group(msg->receiver);
    if (group == NULL) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_NOTFOUND, "群聊不存在");
        return;
    }

    /* 检查是否是群成员 */
    int is_member = 0;
    for (i = 0; i < group->member_count; i++) {
        if (strcmp(group->members[i], online_users[sender_idx].username) == 0) {
            is_member = 1;
            break;
        }
    }

    if (!is_member) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_UNKNOWN, "你不是群成员");
        return;
    }

    strncpy(msg->sender, online_users[sender_idx].username, MAX_NAME_LEN - 1);
    strncpy(msg->nickname, online_users[sender_idx].nickname, MAX_NAME_LEN - 1);

    /* 存储聊天记录 */
    db_store_chat_msg(msg->sender, msg->receiver, msg->content, 1);

    /* 转发给所有群成员(除了发送者) */
    for (i = 0; i < group->member_count; i++) {
        int idx = find_user_by_name(group->members[i]);
        if (idx >= 0 && online_users[idx].sockfd != fd) {
            send(online_users[idx].sockfd, msg, sizeof(Message), 0);
        }
    }

    printf("[SERVER] 群聊消息: [%s] %s\n", msg->receiver, msg->sender);
}

/* 处理邀请加入群聊 */
static void handle_invite_group(int fd, Message *msg) {
    int i;
    int sender_idx = find_user_by_fd(fd);
    if (sender_idx < 0) return;

    GroupInfo *group = find_group(msg->receiver);
    if (group == NULL) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_NOTFOUND, "群聊不存在");
        return;
    }

    /* 检查是否是群主 */
    if (strcmp(group->owner, online_users[sender_idx].username) != 0) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_UNKNOWN, "只有群主可以邀请成员");
        return;
    }

    /* 解析要邀请的成员 */
    char *invite_str = strdup(msg->extra);
    char *token = strtok(invite_str, ",");
    while (token != NULL) {
        /* 检查是否已在群中 */
        int already_in = 0;
        for (i = 0; i < group->member_count; i++) {
            if (strcmp(group->members[i], token) == 0) {
                already_in = 1;
                break;
            }
        }

        if (!already_in && group->member_count < MAX_GROUP_MEMBERS) {
            strncpy(group->members[group->member_count], token, MAX_NAME_LEN - 1);
            group->member_count++;
            db_add_group_member(group->group_name, token);
            printf("[SERVER] %s 被邀请加入群聊 %s\n", token, group->group_name);
        }

        token = strtok(NULL, ",");
    }
    free(invite_str);

    /* 通知所有成员(包括新成员) */
    Message notify;
    memset(&notify, 0, sizeof(notify));
    notify.type = MSG_INVITE_GROUP;
    strncpy(notify.receiver, group->group_name, MAX_NAME_LEN - 1);
    strncpy(notify.sender, online_users[sender_idx].username, MAX_NAME_LEN - 1);
    /* 构建成员列表放入extra */
    notify.extra[0] = '\0';
    for (i = 0; i < group->member_count; i++) {
        if (i > 0) strcat(notify.extra, ",");
        strcat(notify.extra, group->members[i]);
    }

    for (i = 0; i < group->member_count; i++) {
        int idx = find_user_by_name(group->members[i]);
        if (idx >= 0) {
            send(online_users[idx].sockfd, &notify, sizeof(Message), 0);
        }
    }

    send_response(fd, MSG_RESPONSE, STATUS_OK, "邀请成功");
}

/* 处理踢出群聊 */
static void handle_kick_group(int fd, Message *msg) {
    int i, j;
    int sender_idx = find_user_by_fd(fd);
    if (sender_idx < 0) return;

    GroupInfo *group = find_group(msg->receiver);
    if (group == NULL) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_NOTFOUND, "群聊不存在");
        return;
    }

    /* 检查是否是群主 */
    if (strcmp(group->owner, online_users[sender_idx].username) != 0) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_UNKNOWN, "只有群主可以踢人");
        return;
    }

    /* 不能踢自己 */
    if (strcmp(msg->content, group->owner) == 0) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_UNKNOWN, "群主不能踢自己");
        return;
    }

    /* 找到并移除成员 */
    for (i = 0; i < group->member_count; i++) {
        if (strcmp(group->members[i], msg->content) == 0) {
            /* 移除成员 */
            for (j = i; j < group->member_count - 1; j++) {
                strncpy(group->members[j], group->members[j + 1], MAX_NAME_LEN - 1);
            }
            group->member_count--;
            db_remove_group_member(group->group_name, msg->content);
            printf("[SERVER] %s 被踢出群聊 %s\n", msg->content, group->group_name);
            break;
        }
    }

    /* 通知所有成员（包括被踢的人） */
    Message notify;
    memset(&notify, 0, sizeof(notify));
    notify.type = MSG_KICK_GROUP;
    strncpy(notify.receiver, group->group_name, MAX_NAME_LEN - 1);
    strncpy(notify.sender, group->owner, MAX_NAME_LEN - 1);
    strncpy(notify.content, msg->content, MAX_NAME_LEN - 1);  /* 被踢的用户名 */

    /* 通知被踢的人 */
    int kicked_idx = find_user_by_name(msg->content);
    if (kicked_idx >= 0) {
        send(online_users[kicked_idx].sockfd, &notify, sizeof(Message), 0);
    }

    /* 通知群主 */
    int owner_idx = find_user_by_name(group->owner);
    if (owner_idx >= 0 && owner_idx != kicked_idx) {
        send(online_users[owner_idx].sockfd, &notify, sizeof(Message), 0);
    }

    send_response(fd, MSG_RESPONSE, STATUS_OK, "踢出成功");
}

/* 处理退出群聊 */
static void handle_leave_group(int fd, Message *msg) {
    int i, j;
    int sender_idx = find_user_by_fd(fd);
    if (sender_idx < 0) return;

    GroupInfo *group = find_group(msg->receiver);
    if (group == NULL) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_NOTFOUND, "群聊不存在");
        return;
    }

    /* 群主不能退群 */
    if (strcmp(group->owner, online_users[sender_idx].username) == 0) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_UNKNOWN, "群主不能退出群聊，请先转让群主");
        return;
    }

    /* 找到并移除自己 */
    for (i = 0; i < group->member_count; i++) {
        if (strcmp(group->members[i], online_users[sender_idx].username) == 0) {
            for (j = i; j < group->member_count - 1; j++) {
                strncpy(group->members[j], group->members[j + 1], MAX_NAME_LEN - 1);
            }
            group->member_count--;
            db_remove_group_member(group->group_name, online_users[sender_idx].username);
            printf("[SERVER] %s 退出群聊 %s\n", online_users[sender_idx].username, group->group_name);
            break;
        }
    }

    send_response(fd, MSG_RESPONSE, STATUS_OK, "退出成功");
}

/* 处理解散群聊 */
static void handle_disband_group(int fd, Message *msg) {
    int i;
    int sender_idx = find_user_by_fd(fd);
    if (sender_idx < 0) return;

    GroupInfo *group = find_group(msg->receiver);
    if (group == NULL) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_NOTFOUND, "群聊不存在");
        return;
    }

    /* 只有群主可以解散群聊 */
    if (strcmp(group->owner, online_users[sender_idx].username) != 0) {
        send_response(fd, MSG_RESPONSE, STATUS_ERR_UNKNOWN, "只有群主可以解散群聊");
        return;
    }

    /* 通知所有成员群聊已解散 */
    Message notify;
    memset(&notify, 0, sizeof(notify));
    notify.type = MSG_DISBAND_GROUP;
    strncpy(notify.receiver, group->group_name, MAX_NAME_LEN - 1);
    strncpy(notify.sender, group->owner, MAX_NAME_LEN - 1);

    for (i = 0; i < group->member_count; i++) {
        int idx = find_user_by_name(group->members[i]);
        if (idx >= 0 && online_users[idx].sockfd != fd) {
            send(online_users[idx].sockfd, &notify, sizeof(Message), 0);
        }
    }

    /* 标记群聊为非活跃 */
    group->is_active = 0;
    group_count--;
    db_disband_group(group->group_name);

    printf("[SERVER] 群聊 %s 已解散 by %s\n", group->group_name, group->owner);
    send_response(fd, MSG_RESPONSE, STATUS_OK, "群聊已解散");
}

/* 发送离线消息 */
static void send_offline_messages(int fd, const char *username) {
    Message *msgs;
    int count, i;

    msgs = db_get_offline_msgs(username, &count);
    if (msgs == NULL || count == 0) return;

    for (i = 0; i < count; i++) {
        send(fd, &msgs[i], sizeof(Message), 0);
    }

    printf("[SERVER] 发送 %d 条离线消息给 %s\n", count, username);
    free(msgs);
}

/* 发送聊天记录给用户 */
static void send_chat_history(int fd, const char *username) {
    Message *msgs;
    int count, i;

    msgs = db_get_chat_history(username, NULL, &count);
    if (msgs == NULL || count == 0) return;

    /* 从后往前发送(因为查询是DESC) */
    for (i = count - 1; i >= 0; i--) {
        send(fd, &msgs[i], sizeof(Message), 0);
    }

    printf("[SERVER] 发送 %d 条聊天记录给 %s\n", count, username);
    free(msgs);
}

/* 发送用户的群聊列表 */
static void send_user_groups(int fd, const char *username) {
    char buf[MAX_MSG_LEN] = {0};
    db_get_user_groups(username, buf, sizeof(buf));
    if (buf[0] == '\0') return;

    /* 格式: group_name:owner,group_name:owner,... */
    char *copy = strdup(buf);
    char *token = strtok(copy, ",");
    while (token != NULL) {
        char *colon = strchr(token, ':');
        if (colon) {
            char group_name[MAX_NAME_LEN] = {0};
            char owner[MAX_NAME_LEN] = {0};
            strncpy(group_name, token, colon - token);
            strncpy(owner, colon + 1, MAX_NAME_LEN - 1);

            /* 同步到内存 */
            GroupInfo *g = find_group(group_name);
            if (g == NULL && group_count < MAX_GROUPS) {
                g = &groups[group_count];
                strncpy(g->group_name, group_name, MAX_NAME_LEN - 1);
                strncpy(g->owner, owner, MAX_NAME_LEN - 1);
                g->is_active = 1;
                /* 从DB加载成员 */
                char members_buf[MAX_MSG_LEN] = {0};
                db_get_group_members(group_name, members_buf, sizeof(members_buf));
                g->member_count = 0;
                char *mcopy = strdup(members_buf);
                char *mtok = strtok(mcopy, ",");
                while (mtok && g->member_count < MAX_GROUP_MEMBERS) {
                    strncpy(g->members[g->member_count], mtok, MAX_NAME_LEN - 1);
                    g->member_count++;
                    mtok = strtok(NULL, ",");
                }
                free(mcopy);
                group_count++;
            }

            /* 发送给客户端 */
            Message notify;
            memset(&notify, 0, sizeof(notify));
            notify.type = MSG_CREATE_GROUP;
            strncpy(notify.receiver, group_name, MAX_NAME_LEN - 1);
            strncpy(notify.sender, owner, MAX_NAME_LEN - 1);
            /* 把成员列表放入extra */
            if (g) {
                notify.extra[0] = '\0';
                int fi;
                for (fi = 0; fi < g->member_count; fi++) {
                    if (fi > 0) strcat(notify.extra, ",");
                    strcat(notify.extra, g->members[fi]);
                }
            }
            send(fd, &notify, sizeof(notify), 0);
        }
        token = strtok(NULL, ",");
    }
    free(copy);

    printf("[SERVER] 发送群聊列表给 %s\n", username);
}

/* 从数据库加载所有群聊到内存 */
static void load_groups_from_db(void) {
    char buf[MAX_MSG_LEN] = {0};
    db_get_all_groups(buf, sizeof(buf));
    if (buf[0] == '\0') return;

    char *copy = strdup(buf);
    char *token = strtok(copy, ",");
    while (token != NULL && group_count < MAX_GROUPS) {
        char *colon = strchr(token, ':');
        if (colon) {
            char group_name[MAX_NAME_LEN] = {0};
            char owner[MAX_NAME_LEN] = {0};
            strncpy(group_name, token, colon - token);
            strncpy(owner, colon + 1, MAX_NAME_LEN - 1);

            GroupInfo *g = &groups[group_count];
            strncpy(g->group_name, group_name, MAX_NAME_LEN - 1);
            strncpy(g->owner, owner, MAX_NAME_LEN - 1);
            g->is_active = 1;

            /* 加载成员 */
            char members_buf[MAX_MSG_LEN] = {0};
            db_get_group_members(group_name, members_buf, sizeof(members_buf));
            g->member_count = 0;
            char *mcopy = strdup(members_buf);
            char *mtok = strtok(mcopy, ",");
            while (mtok && g->member_count < MAX_GROUP_MEMBERS) {
                strncpy(g->members[g->member_count], mtok, MAX_NAME_LEN - 1);
                g->member_count++;
                mtok = strtok(NULL, ",");
            }
            free(mcopy);
            group_count++;
        }
        token = strtok(NULL, ",");
    }
    free(copy);
    printf("[SERVER] 从数据库加载了 %d 个群聊\n", group_count);
}

/* 处理客户端消息 */
static void handle_client_message(int fd) {
    Message msg;
    int n;

    n = recv(fd, &msg, sizeof(msg), 0);
    if (n <= 0) {
        int idx = find_user_by_fd(fd);
        if (idx >= 0) {
            printf("[SERVER] 用户 %s 断开连接\n", online_users[idx].username);
            db_set_user_status(online_users[idx].username, 0);
            remove_online_user(fd);
            broadcast_online_users();
        }
        for (int j = 0; j < MAX_USERS; j++) {
            if (pending_fds[j] == fd) {
                pending_fds[j] = -1;
                pending_count--;
                break;
            }
        }
        close(fd);
        return;
    }

    switch (msg.type) {
        case MSG_REGISTER:
            handle_register(fd, &msg);
            break;
        case MSG_LOGIN:
            handle_login(fd, &msg);
            break;
        case MSG_LOGOUT:
            handle_logout(fd, &msg);
            close(fd);
            break;
        case MSG_CHAT:
            handle_chat(fd, &msg);
            break;
        case MSG_BROADCAST:
            handle_broadcast(fd, &msg);
            break;
        case MSG_CREATE_GROUP:
            handle_create_group(fd, &msg);
            break;
        case MSG_GROUP_CHAT:
            handle_group_chat(fd, &msg);
            break;
        case MSG_INVITE_GROUP:
            handle_invite_group(fd, &msg);
            break;
        case MSG_KICK_GROUP:
            handle_kick_group(fd, &msg);
            break;
        case MSG_LEAVE_GROUP:
            handle_leave_group(fd, &msg);
            break;
        case MSG_DISBAND_GROUP:
            handle_disband_group(fd, &msg);
            break;
        case MSG_HISTORY:
            {
                /* 客户端请求聊天记录 */
                int sender_idx = find_user_by_fd(fd);
                if (sender_idx >= 0) {
                    Message *hist;
                    int count, i;

                    /* 判断是群聊还是私聊 */
                    if (find_group(msg.receiver) != NULL) {
                        /* 群聊记录 */
                        hist = db_get_group_history(msg.receiver, &count);
                    } else {
                        /* 私聊记录 */
                        hist = db_get_chat_history(online_users[sender_idx].username,
                                                   msg.receiver, &count);
                    }
                    if (hist && count > 0) {
                        for (i = count - 1; i >= 0; i--) {
                            send(fd, &hist[i], sizeof(Message), 0);
                        }
                        printf("[SERVER] 发送 %d 条聊天记录给 %s (对方: %s)\n",
                               count, online_users[sender_idx].username, msg.receiver);
                        free(hist);
                    }
                }
            }
            break;
        case MSG_USER_LIST:
            break;
        default:
            printf("[SERVER] 未知消息类型: %d\n", msg.type);
            break;
    }
}

int main(int argc, char *argv[]) {
    fd_set read_fds;
    int max_fd, i, new_fd;
    struct sockaddr_in client_addr;
    socklen_t addr_len;
    int port = SERVER_PORT;

    if (argc > 1)
        port = atoi(argv[1]);

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    if (db_create_tables() < 0) {
        fprintf(stderr, "创建数据库表失败\n");
        return 1;
    }
    if (db_init() < 0) {
        fprintf(stderr, "数据库连接失败\n");
        return 1;
    }

    memset(online_users, 0, sizeof(online_users));
    memset(pending_fds, -1, sizeof(pending_fds));
    memset(groups, 0, sizeof(groups));
    load_groups_from_db();

    server_sockfd = create_server_socket(port);
    if (server_sockfd < 0) {
        db_close();
        return 1;
    }

    printf("[SERVER] 服务器运行中... (按Ctrl+C退出)\n");

    while (running) {
        FD_ZERO(&read_fds);
        FD_SET(server_sockfd, &read_fds);
        max_fd = server_sockfd;

        for (i = 0; i < MAX_USERS; i++) {
            if (online_users[i].is_online) {
                FD_SET(online_users[i].sockfd, &read_fds);
                if (online_users[i].sockfd > max_fd)
                    max_fd = online_users[i].sockfd;
            }
        }

        for (i = 0; i < MAX_USERS; i++) {
            if (pending_fds[i] >= 0) {
                FD_SET(pending_fds[i], &read_fds);
                if (pending_fds[i] > max_fd)
                    max_fd = pending_fds[i];
            }
        }

        if (select(max_fd + 1, &read_fds, NULL, NULL, NULL) < 0) {
            if (errno == EINTR) continue;
            perror("select() failed");
            break;
        }

        if (FD_ISSET(server_sockfd, &read_fds)) {
            addr_len = sizeof(client_addr);
            new_fd = accept(server_sockfd, (struct sockaddr *)&client_addr, &addr_len);
            if (new_fd < 0) {
                perror("accept() failed");
                continue;
            }

            if (online_count >= MAX_USERS) {
                send_response(new_fd, MSG_RESPONSE, STATUS_ERR_FULL, "服务器已满");
                close(new_fd);
            } else {
                for (i = 0; i < MAX_USERS; i++) {
                    if (pending_fds[i] < 0) {
                        pending_fds[i] = new_fd;
                        pending_count++;
                        printf("[SERVER] 新连接: %s (fd=%d)\n",
                               inet_ntoa(client_addr.sin_addr), new_fd);
                        break;
                    }
                }
            }
        }

        for (i = 0; i < MAX_USERS; i++) {
            if (online_users[i].is_online &&
                FD_ISSET(online_users[i].sockfd, &read_fds)) {
                handle_client_message(online_users[i].sockfd);
            }
        }

        for (i = 0; i < MAX_USERS; i++) {
            if (pending_fds[i] >= 0 && FD_ISSET(pending_fds[i], &read_fds)) {
                handle_client_message(pending_fds[i]);
                if (find_user_by_fd(pending_fds[i]) >= 0) {
                    pending_fds[i] = -1;
                    pending_count--;
                }
            }
        }
    }

    for (i = 0; i < MAX_USERS; i++) {
        if (online_users[i].is_online) {
            db_set_user_status(online_users[i].username, 0);
            close(online_users[i].sockfd);
        }
    }
    close(server_sockfd);
    db_close();
    printf("[SERVER] 服务器已关闭\n");

    return 0;
}
