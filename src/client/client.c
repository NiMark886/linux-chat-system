/*
 * client.c - 聊天客户端主程序
 * 使用GTK2实现图形界面
 * 功能: 注册、登录、私聊、群聊、在线用户列表
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>
#include <gtk/gtk.h>
#include "../common/protocol.h"

/* 全局变量 */
static int sockfd = -1;
static char my_username[MAX_NAME_LEN] = {0};
static int logged_in = 0;

/* 私聊消息存储: username -> 消息列表 */
typedef struct ChatMessage {
    char text[1024];
    struct ChatMessage *next;
} ChatMessage;

typedef struct {
    char username[MAX_NAME_LEN];
    char nickname[MAX_NAME_LEN];
    ChatMessage *messages;  /* 消息链表 */
    int unread;             /* 未读消息数 */
} ChatSession;

static ChatSession private_chats[MAX_USERS];
static int private_chat_count = 0;

/* 群聊信息 */
typedef struct {
    char group_name[MAX_NAME_LEN];
    char owner[MAX_NAME_LEN];
    char members[MAX_GROUP_MEMBERS][MAX_NAME_LEN];
    int member_count;
    ChatMessage *messages;
    int unread;
    int is_active;
} GroupChatSession;

static GroupChatSession group_chats[MAX_GROUPS];
static int group_chat_count = 0;

/* 当前选中的聊天对象 */
static char current_chat_target[MAX_NAME_LEN] = {0};
static int is_group_chat = 0;  /* 当前是否是群聊 */

/* GTK控件 */
static GtkWidget *login_window;
static GtkWidget *reg_window;
static GtkWidget *chat_window;
static GtkWidget *login_user_entry;
static GtkWidget *login_pass_entry;
static GtkWidget *reg_user_entry;
static GtkWidget *reg_pass_entry;
static GtkWidget *reg_nick_entry;
static GtkWidget *chat_textview;
static GtkWidget *chat_input;
static GtkWidget *user_list_view;
static GtkWidget *send_button;
static GtkTextBuffer *chat_buffer;
static GtkListStore *user_store;
static GtkWidget *chat_target_label;
static GtkWidget *invite_button;
static GtkWidget *kick_button;
static GtkWidget *leave_button;
static GtkWidget *broadcast_button;
static GtkWidget *action_hbox;
static GtkWidget *notebook;
static GtkWidget *group_list_view;
static GtkListStore *group_store;

/* 函数声明 */
static int connect_to_server(const char *ip, int port);
static void *recv_thread_func(void *arg);
static void update_user_list(const char *list_str);
static void send_message_to_server(int type, const char *sender,
                                    const char *receiver, const char *content,
                                    const char *extra);
static ChatSession* find_or_create_chat(const char *username, const char *nickname);
static GroupChatSession* find_or_create_group(const char *group_name);
static void display_current_chat(void);
static void on_user_selected(GtkTreeView *tree_view, GtkTreePath *path,
                              GtkTreeViewColumn *column, gpointer data);
static void show_create_group_dialog(void);
static void show_invite_dialog(void);
static void clear_chat_messages(ChatMessage **head);

/* toggle回调函数 */
static void on_toggle_toggled(GtkCellRendererToggle *toggle, gchar *path_str, gpointer data) {
    GtkListStore *store = GTK_LIST_STORE(data);
    GtkTreePath *path;
    GtkTreeIter iter;
    gboolean active;
    gchar *username;

    path = gtk_tree_path_new_from_string(path_str);
    if (path == NULL) return;

    if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(store), &iter, path)) {
        gtk_tree_path_free(path);
        return;
    }

    gtk_tree_model_get(GTK_TREE_MODEL(store), &iter, 0, &active, 1, &username, -1);

    /* 不允许取消自己 */
    if (username != NULL && strcmp(username, my_username) != 0) {
        gtk_list_store_set(store, &iter, 0, !active, -1);
    }

    if (username) g_free(username);
    gtk_tree_path_free(path);
}

/* 邀请按钮回调 */
static void on_invite_button_clicked(GtkWidget *widget, gpointer data) {
    show_invite_dialog();
}

/* 创建群聊按钮回调 */
static void on_create_group_clicked(GtkWidget *widget, gpointer data) {
    show_create_group_dialog();
}

/* 群聊列表选择回调 */
static void on_group_selected(GtkTreeView *tree_view, GtkTreePath *path,
                               GtkTreeViewColumn *column, gpointer data) {
    GtkTreeModel *model;
    GtkTreeIter iter;
    gchar *display_text;

    model = gtk_tree_view_get_model(tree_view);
    if (gtk_tree_model_get_iter(model, &iter, path)) {
        gtk_tree_model_get(model, &iter, 0, &display_text, -1);

        /* 从 "群名 (群主: xxx)" 格式中提取群名 */
        char *p = strchr(display_text, ' ');
        if (p) {
            strncpy(current_chat_target, display_text, p - display_text);
            current_chat_target[p - display_text] = '\0';
        } else {
            strncpy(current_chat_target, display_text, MAX_NAME_LEN - 1);
        }

        is_group_chat = 1;

        /* 清空旧消息并请求新的聊天记录 */
        GroupChatSession *gsession = find_or_create_group(current_chat_target);
        if (gsession) clear_chat_messages(&gsession->messages);

        display_current_chat();
        send_message_to_server(MSG_HISTORY, my_username, current_chat_target, "", NULL);

        g_free(display_text);
    }
}

/* 更新群聊列表的idle回调 */
static gboolean refresh_group_list_idle(gpointer data) {
    GtkTreeIter iter;
    int i;
    char display[256];

    gtk_list_store_clear(group_store);
    for (i = 0; i < group_chat_count; i++) {
        if (group_chats[i].is_active) {
            snprintf(display, sizeof(display), "%s (群主: %s)",
                     group_chats[i].group_name, group_chats[i].owner);
            gtk_list_store_append(group_store, &iter);
            gtk_list_store_set(group_store, &iter, 0, display, -1);
        }
    }
    return FALSE;
}

/* 更新群聊列表 */
static void refresh_group_list(void) {
    g_idle_add(refresh_group_list_idle, NULL);
}

/* 连接到服务器 */
static int connect_to_server(const char *ip, int port) {
    struct sockaddr_in addr;

    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0) {
        perror("socket() failed");
        return -1;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = inet_addr(ip);

    if (connect(sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("connect() failed");
        close(sockfd);
        sockfd = -1;
        return -1;
    }

    printf("[CLIENT] 已连接到服务器 %s:%d\n", ip, port);
    return 0;
}

/* 发送消息到服务器 */
static void send_message_to_server(int type, const char *sender,
                                    const char *receiver, const char *content,
                                    const char *extra) {
    Message msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = type;
    if (sender) strncpy(msg.sender, sender, MAX_NAME_LEN - 1);
    if (receiver) strncpy(msg.receiver, receiver, MAX_NAME_LEN - 1);
    if (content) strncpy(msg.content, content, MAX_MSG_LEN - 1);
    if (extra) strncpy(msg.extra, extra, MAX_MSG_LEN - 1);
    send(sockfd, &msg, sizeof(msg), 0);
}

/* 查找或创建私聊会话 */
static ChatSession* find_or_create_chat(const char *username, const char *nickname) {
    int i;
    for (i = 0; i < private_chat_count; i++) {
        if (strcmp(private_chats[i].username, username) == 0) {
            return &private_chats[i];
        }
    }
    /* 创建新的会话 */
    if (private_chat_count < MAX_USERS) {
        ChatSession *session = &private_chats[private_chat_count];
        strncpy(session->username, username, MAX_NAME_LEN - 1);
        if (nickname) strncpy(session->nickname, nickname, MAX_NAME_LEN - 1);
        else strncpy(session->nickname, username, MAX_NAME_LEN - 1);
        session->messages = NULL;
        session->unread = 0;
        private_chat_count++;
        return session;
    }
    return NULL;
}

/* 查找或创建群聊会话 */
static GroupChatSession* find_or_create_group(const char *group_name) {
    int i;
    for (i = 0; i < group_chat_count; i++) {
        if (strcmp(group_chats[i].group_name, group_name) == 0) {
            return &group_chats[i];
        }
    }
    /* 创建新的群聊会话 */
    if (group_chat_count < MAX_GROUPS) {
        GroupChatSession *session = &group_chats[group_chat_count];
        strncpy(session->group_name, group_name, MAX_NAME_LEN - 1);
        session->messages = NULL;
        session->unread = 0;
        session->is_active = 1;
        group_chat_count++;
        return session;
    }
    return NULL;
}

/* 清空会话消息 */
static void clear_chat_messages(ChatMessage **head) {
    ChatMessage *p = *head;
    while (p) {
        ChatMessage *next = p->next;
        free(p);
        p = next;
    }
    *head = NULL;
}

/* 添加消息到会话 */
static void add_message_to_chat(ChatSession *session, const char *text) {
    ChatMessage *msg = malloc(sizeof(ChatMessage));
    if (msg == NULL) return;
    strncpy(msg->text, text, sizeof(msg->text) - 1);
    msg->next = NULL;

    if (session->messages == NULL) {
        session->messages = msg;
    } else {
        ChatMessage *p = session->messages;
        while (p->next) p = p->next;
        p->next = msg;
    }
}

/* 添加消息到群聊会话 */
static void add_message_to_group(GroupChatSession *session, const char *text) {
    ChatMessage *msg = malloc(sizeof(ChatMessage));
    if (msg == NULL) return;
    strncpy(msg->text, text, sizeof(msg->text) - 1);
    msg->next = NULL;

    if (session->messages == NULL) {
        session->messages = msg;
    } else {
        ChatMessage *p = session->messages;
        while (p->next) p = p->next;
        p->next = msg;
    }
}

/* 显示当前聊天内容 */
static void display_current_chat(void) {
    GtkTextIter start, end;
    ChatMessage *msg;
    char title[256];

    /* 清空聊天区 */
    gtk_text_buffer_get_bounds(chat_buffer, &start, &end);
    gtk_text_buffer_delete(chat_buffer, &start, &end);

    if (current_chat_target[0] == '\0') {
        gtk_label_set_text(GTK_LABEL(chat_target_label), "请选择聊天对象");
        /* 隐藏群聊操作按钮 */
        gtk_widget_hide(action_hbox);
        return;
    }

    if (is_group_chat) {
        /* 群聊 - 显示群聊操作按钮 */
        gtk_widget_show(action_hbox);

        GroupChatSession *session = find_or_create_group(current_chat_target);
        snprintf(title, sizeof(title), "群聊: %s", current_chat_target);
        gtk_label_set_text(GTK_LABEL(chat_target_label), title);

        /* 根据是否是群主显示不同按钮 */
        if (session && strcmp(session->owner, my_username) == 0) {
            /* 群主: 显示邀请、踢人、解散群聊 */
            gtk_widget_show(invite_button);
            gtk_widget_show(kick_button);
            gtk_button_set_label(GTK_BUTTON(leave_button), "解散群聊");
        } else {
            /* 普通成员: 只显示退出群聊 */
            gtk_widget_hide(invite_button);
            gtk_widget_hide(kick_button);
            gtk_button_set_label(GTK_BUTTON(leave_button), "退出群聊");
        }

        if (session) {
            session->unread = 0;
            msg = session->messages;
            while (msg) {
                GtkTextIter iter;
                gtk_text_buffer_get_end_iter(chat_buffer, &iter);
                gtk_text_buffer_insert(chat_buffer, &iter, msg->text, -1);
                msg = msg->next;
            }
        }
    } else {
        /* 私聊/群发 - 隐藏群聊操作按钮 */
        gtk_widget_hide(action_hbox);

        ChatSession *session = find_or_create_chat(current_chat_target, NULL);
        if (strcmp(current_chat_target, "[所有人]") == 0) {
            snprintf(title, sizeof(title), "群发消息: 所有在线用户");
        } else {
            snprintf(title, sizeof(title), "私聊: %s", current_chat_target);
        }
        gtk_label_set_text(GTK_LABEL(chat_target_label), title);

        if (session) {
            session->unread = 0;
            msg = session->messages;
            while (msg) {
                GtkTextIter iter;
                gtk_text_buffer_get_end_iter(chat_buffer, &iter);
                gtk_text_buffer_insert(chat_buffer, &iter, msg->text, -1);
                msg = msg->next;
            }
        }
    }

    /* 滚动到底部 */
    GtkTextIter iter;
    gtk_text_buffer_get_end_iter(chat_buffer, &iter);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(chat_textview), &iter, 0.0, FALSE, 0, 0);
}

/* 追加消息到当前聊天显示 (GTK主线程回调) */
static gboolean append_message_idle(gpointer data) {
    char *line = (char *)data;
    GtkTextIter iter;

    gtk_text_buffer_get_end_iter(chat_buffer, &iter);
    gtk_text_buffer_insert(chat_buffer, &iter, line, -1);

    /* 滚动到底部 */
    gtk_text_buffer_get_end_iter(chat_buffer, &iter);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(chat_textview), &iter, 0.0, FALSE, 0, 0);

    free(line);
    return FALSE;
}

/* 更新用户列表的回调函数 */
static gboolean update_user_list_idle(gpointer data) {
    char *list_copy = (char *)data;
    GtkTreeIter iter;

    gtk_list_store_clear(user_store);

    /* 解析格式: nickname(username,0/1),nickname(username,0/1),...
     * 括号内有逗号，按 ')' 定位条目边界
     */
    char *p = list_copy;
    while (p && *p) {
        char *paren_end = strchr(p, ')');
        if (!paren_end) break;

        /* 条目是 p 到 paren_end 之间的内容(包含')') */
        char entry[256] = {0};
        int entry_len = paren_end - p + 1;
        if (entry_len >= (int)sizeof(entry)) entry_len = sizeof(entry) - 1;
        strncpy(entry, p, entry_len);

        /* 解析 nickname(username,status) */
        char *p1 = strchr(entry, '(');
        char *p2 = strchr(entry, ')');
        if (p1 && p2 && p2 > p1) {
            char nickname[64] = {0};
            char username[64] = {0};
            char status_str[8] = {0};
            char display[128] = {0};

            strncpy(nickname, entry, p1 - entry);

            char *inner = p1 + 1;
            char *comma = strchr(inner, ',');
            if (comma && comma < p2) {
                strncpy(username, inner, comma - inner);
                strncpy(status_str, comma + 1, p2 - comma - 1);
            } else {
                strncpy(username, inner, p2 - inner);
                strcpy(status_str, "0");
            }

            int is_online = atoi(status_str);
            if (is_online) {
                snprintf(display, sizeof(display), "[在线] %s(%s)", nickname, username);
            } else {
                snprintf(display, sizeof(display), "[离线] %s(%s)", nickname, username);
            }

            gtk_list_store_append(user_store, &iter);
            gtk_list_store_set(user_store, &iter, 0, display, 1, username,
                               2, is_online, -1);
        }

        p = paren_end + 1;
        if (*p == ',') p++;
    }

    gtk_widget_queue_draw(user_list_view);
    free(list_copy);
    return FALSE;
}

/* 更新在线用户列表 */
static void update_user_list(const char *list_str) {
    char *list_copy;

    if (list_str == NULL || list_str[0] == '\0') return;

    list_copy = strdup(list_str);
    if (list_copy == NULL) return;

    g_idle_add(update_user_list_idle, list_copy);
}

/* 接收消息线程 */
static void *recv_thread_func(void *arg) {
    Message msg;
    int n;

    while (1) {
        n = recv(sockfd, &msg, sizeof(msg), 0);
        if (n <= 0) {
            printf("[CLIENT] 与服务器断开连接\n");
            g_idle_add((GSourceFunc)gtk_main_quit, NULL);
            break;
        }

        switch (msg.type) {
            case MSG_RESPONSE:
                break;

            case MSG_BROADCAST:
                {
                    /* 群发消息 */
                    ChatSession *session = find_or_create_chat("[所有人]", "所有人");
                    if (session) {
                        time_t now;
                        char time_str[32];
                        char line[1024];

                        now = time(NULL);
                        strftime(time_str, sizeof(time_str), "%H:%M:%S", localtime(&now));
                        snprintf(line, sizeof(line), "[%s] [群发] %s: %s\n",
                                 time_str, msg.sender, msg.content);
                        add_message_to_chat(session, line);

                        if (!is_group_chat && strcmp(current_chat_target, "[所有人]") == 0) {
                            session->unread = 0;
                            g_idle_add(append_message_idle, strdup(line));
                        } else {
                            session->unread++;
                        }
                    }
                }
                break;

            case MSG_CHAT:
                {
                    /* 私聊消息 */
                    ChatSession *session = find_or_create_chat(msg.sender, msg.nickname);
                    if (session) {
                        time_t now;
                        char time_str[32];
                        char line[1024];

                        now = time(NULL);
                        strftime(time_str, sizeof(time_str), "%H:%M:%S", localtime(&now));
                        snprintf(line, sizeof(line), "[%s] %s: %s\n", time_str, msg.sender, msg.content);
                        add_message_to_chat(session, line);

                        /* 如果当前正在和这个人聊天，显示消息 */
                        if (!is_group_chat && strcmp(current_chat_target, msg.sender) == 0) {
                            session->unread = 0;
                            g_idle_add(append_message_idle, strdup(line));
                        } else {
                            session->unread++;
                        }
                    }
                }
                break;

            case MSG_GROUP_CHAT:
                {
                    /* 群聊消息 */
                    GroupChatSession *session = find_or_create_group(msg.receiver);
                    if (session) {
                        time_t now;
                        char time_str[32];
                        char line[1024];

                        now = time(NULL);
                        strftime(time_str, sizeof(time_str), "%H:%M:%S", localtime(&now));
                        snprintf(line, sizeof(line), "[%s] %s: %s\n",
                                 time_str, msg.sender, msg.content);
                        add_message_to_group(session, line);

                        /* 如果当前正在看这个群，显示消息 */
                        if (is_group_chat && strcmp(current_chat_target, msg.receiver) == 0) {
                            session->unread = 0;
                            g_idle_add(append_message_idle, strdup(line));
                        } else {
                            session->unread++;
                        }
                    }
                }
                break;

            case MSG_USER_LIST:
                update_user_list(msg.content);
                break;

            case MSG_CREATE_GROUP:
                {
                    /* 群聊创建成功 */
                    GroupChatSession *session = find_or_create_group(msg.receiver);
                    if (session) {
                        strncpy(session->owner, msg.sender, MAX_NAME_LEN - 1);
                        session->is_active = 1;
                        /* 解析成员列表 */
                        session->member_count = 0;
                        char *members_str = strdup(msg.extra);
                        char *token = strtok(members_str, ",");
                        while (token != NULL && session->member_count < MAX_GROUP_MEMBERS) {
                            strncpy(session->members[session->member_count], token, MAX_NAME_LEN - 1);
                            session->member_count++;
                            token = strtok(NULL, ",");
                        }
                        free(members_str);
                        refresh_group_list();
                    }
                }
                break;

            case MSG_INVITE_GROUP:
                {
                    /* 被邀请加入群聊 */
                    GroupChatSession *session = find_or_create_group(msg.receiver);
                    if (session) {
                        session->is_active = 1;
                        strncpy(session->owner, msg.sender, MAX_NAME_LEN - 1);
                        /* 解析成员列表 */
                        session->member_count = 0;
                        char *members_str = strdup(msg.extra);
                        char *token = strtok(members_str, ",");
                        while (token != NULL && session->member_count < MAX_GROUP_MEMBERS) {
                            strncpy(session->members[session->member_count], token, MAX_NAME_LEN - 1);
                            session->member_count++;
                            token = strtok(NULL, ",");
                        }
                        free(members_str);
                        refresh_group_list();
                    }
                }
                break;

            case MSG_GROUP_INFO:
                {
                    /* 群聊信息更新 */
                    GroupChatSession *session = find_or_create_group(msg.receiver);
                    if (session) {
                        strncpy(session->owner, msg.extra, MAX_NAME_LEN - 1);
                        session->is_active = 1;
                    }
                }
                break;

            case MSG_DISBAND_GROUP:
                {
                    /* 群聊被解散 */
                    GroupChatSession *session = find_or_create_group(msg.receiver);
                    if (session) {
                        session->is_active = 0;
                        refresh_group_list();
                        /* 如果当前正在看这个群，切换到无聊天状态 */
                        if (is_group_chat && strcmp(current_chat_target, msg.receiver) == 0) {
                            current_chat_target[0] = '\0';
                            is_group_chat = 0;
                            display_current_chat();
                        }
                    }
                }
                break;

            case MSG_KICK_GROUP:
                {
                    /* 有人被踢出群聊 */
                    GroupChatSession *session = find_or_create_group(msg.receiver);
                    if (session) {
                        /* 检查是否是自己被踢 */
                        if (strcmp(msg.content, my_username) == 0) {
                            /* 自己被踢 */
                            session->is_active = 0;
                            refresh_group_list();
                            if (is_group_chat && strcmp(current_chat_target, msg.receiver) == 0) {
                                current_chat_target[0] = '\0';
                                is_group_chat = 0;
                                display_current_chat();
                            }
                        } else {
                            /* 从成员列表中移除被踢的人 */
                            int i, j;
                            for (i = 0; i < session->member_count; i++) {
                                if (strcmp(session->members[i], msg.content) == 0) {
                                    for (j = i; j < session->member_count - 1; j++) {
                                        strncpy(session->members[j], session->members[j + 1], MAX_NAME_LEN - 1);
                                    }
                                    session->member_count--;
                                    break;
                                }
                            }
                        }
                    }
                }
                break;

            case MSG_USER_ONLINE:
                {
                    /* 上线通知 */
                    time_t now;
                    char time_str[32];
                    char line[1024];

                    now = time(NULL);
                    strftime(time_str, sizeof(time_str), "%H:%M:%S", localtime(&now));
                    snprintf(line, sizeof(line), "[%s] %s\n", time_str, msg.content);
                    g_idle_add(append_message_idle, strdup(line));
                }
                break;

            case MSG_USER_OFFLINE:
                {
                    /* 下线通知 */
                    time_t now;
                    char time_str[32];
                    char line[1024];

                    now = time(NULL);
                    strftime(time_str, sizeof(time_str), "%H:%M:%S", localtime(&now));
                    snprintf(line, sizeof(line), "[%s] %s\n", time_str, msg.content);
                    g_idle_add(append_message_idle, strdup(line));
                }
                break;

            case MSG_OFFLINE_MSG:
                {
                    ChatSession *session = find_or_create_chat(msg.sender, NULL);
                    if (session) {
                        time_t now;
                        char time_str[32];
                        char line[1024];

                        now = time(NULL);
                        strftime(time_str, sizeof(time_str), "%H:%M:%S", localtime(&now));
                        snprintf(line, sizeof(line), "[%s] [离线消息] %s: %s\n",
                                 time_str, msg.sender, msg.content);
                        add_message_to_chat(session, line);

                        if (!is_group_chat && strcmp(current_chat_target, msg.sender) == 0) {
                            session->unread = 0;
                            g_idle_add(append_message_idle, strdup(line));
                        } else {
                            session->unread++;
                        }
                    }
                }
                break;

            case MSG_HISTORY:
                {
                    /* 聊天记录 - 判断是群聊还是私聊 */
                    int is_group_hist = 0;
                    int gi;
                    for (gi = 0; gi < group_chat_count; gi++) {
                        if (group_chats[gi].is_active &&
                            strcmp(group_chats[gi].group_name, msg.receiver) == 0) {
                            is_group_hist = 1;
                            break;
                        }
                    }

                    /* extra字段存储了消息时间 */
                    char time_str[32] = {0};
                    if (msg.extra[0] != '\0') {
                        /* 只取时间部分 "YYYY-MM-DD HH:MM:SS" -> "HH:MM:SS" */
                        char *t = strchr(msg.extra, ' ');
                        if (t) {
                            strncpy(time_str, t + 1, sizeof(time_str) - 1);
                        } else {
                            strncpy(time_str, msg.extra, sizeof(time_str) - 1);
                        }
                    } else {
                        strcpy(time_str, "??:??:??");
                    }

                    char line[1024];
                    if (strcmp(msg.sender, my_username) == 0) {
                        snprintf(line, sizeof(line), "[%s] 我: %s\n", time_str, msg.content);
                    } else {
                        snprintf(line, sizeof(line), "[%s] %s: %s\n",
                                 time_str, msg.sender, msg.content);
                    }

                    if (is_group_hist) {
                        /* 群聊历史 */
                        GroupChatSession *gsession = find_or_create_group(msg.receiver);
                        if (gsession) {
                            add_message_to_group(gsession, line);
                            if (is_group_chat && strcmp(current_chat_target, msg.receiver) == 0) {
                                g_idle_add(append_message_idle, strdup(line));
                            }
                        }
                    } else {
                        /* 私聊历史 */
                        const char *chat_with;
                        if (strcmp(msg.sender, my_username) == 0) {
                            chat_with = msg.receiver;
                        } else {
                            chat_with = msg.sender;
                        }
                        ChatSession *session = find_or_create_chat(chat_with, NULL);
                        if (session) {
                            add_message_to_chat(session, line);
                            if (!is_group_chat && strcmp(current_chat_target, chat_with) == 0) {
                                g_idle_add(append_message_idle, strdup(line));
                            }
                        }
                    }
                }
                break;

            default:
                break;
        }
    }

    return NULL;
}

/* ========== GTK回调函数 ========== */

/* 发送聊天消息 */
static void on_send_clicked(GtkWidget *widget, gpointer data) {
    const gchar *text = gtk_entry_get_text(GTK_ENTRY(chat_input));
    if (text == NULL || text[0] == '\0') return;
    if (current_chat_target[0] == '\0') return;

    if (is_group_chat) {
        /* 群聊消息 */
        send_message_to_server(MSG_GROUP_CHAT, my_username, current_chat_target, text, NULL);
    } else if (strcmp(current_chat_target, "[所有人]") == 0) {
        /* 群发消息 */
        send_message_to_server(MSG_BROADCAST, my_username, "[所有人]", text, NULL);
    } else {
        /* 私聊消息 */
        send_message_to_server(MSG_CHAT, my_username, current_chat_target, text, NULL);
    }

    /* 显示自己发送的消息 */
    time_t now;
    char time_str[32];
    char line[1024];

    now = time(NULL);
    strftime(time_str, sizeof(time_str), "%H:%M:%S", localtime(&now));
    snprintf(line, sizeof(line), "[%s] 我: %s\n", time_str, text);

    /* 保存到会话 */
    if (is_group_chat) {
        GroupChatSession *session = find_or_create_group(current_chat_target);
        if (session) add_message_to_group(session, line);
    } else {
        ChatSession *session = find_or_create_chat(current_chat_target, NULL);
        if (session) add_message_to_chat(session, line);
    }

    /* 显示 */
    GtkTextIter iter;
    gtk_text_buffer_get_end_iter(chat_buffer, &iter);
    gtk_text_buffer_insert(chat_buffer, &iter, line, -1);

    /* 滚动到底部 */
    gtk_text_buffer_get_end_iter(chat_buffer, &iter);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(chat_textview), &iter, 0.0, FALSE, 0, 0);

    gtk_entry_set_text(GTK_ENTRY(chat_input), "");
}

/* 输入框回车发送 */
static void on_input_activate(GtkWidget *widget, gpointer data) {
    on_send_clicked(widget, data);
}

/* 显示创建群聊对话框 */
static void show_create_group_dialog(void) {
    GtkWidget *dialog;
    GtkWidget *content_area;
    GtkWidget *vbox;
    GtkWidget *label;
    GtkWidget *entry;
    GtkWidget *scroll;
    GtkWidget *check_list;
    GtkListStore *store;
    GtkTreeIter iter;
    GtkCellRenderer *renderer;
    GtkTreeViewColumn *column;
    int result;
    char members[MAX_GROUP_MEMBERS][MAX_NAME_LEN];
    int member_count = 0;

    /* 获取当前在线用户列表 */
    GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(user_list_view));
    GtkTreeIter list_iter;
    gboolean valid;

    /* 收集在线用户名 */
    valid = gtk_tree_model_get_iter_first(model, &list_iter);
    while (valid) {
        gchar *username;
        gtk_tree_model_get(model, &list_iter, 1, &username, -1);
        if (username && member_count < MAX_GROUP_MEMBERS) {
            strncpy(members[member_count], username, MAX_NAME_LEN - 1);
            member_count++;
        }
        g_free(username);
        valid = gtk_tree_model_iter_next(model, &list_iter);
    }

    dialog = gtk_dialog_new_with_buttons("创建群聊",
                                          GTK_WINDOW(chat_window),
                                          GTK_DIALOG_MODAL,
                                          "创建", GTK_RESPONSE_OK,
                                          "取消", GTK_RESPONSE_CANCEL,
                                          NULL);

    gtk_window_set_default_size(GTK_WINDOW(dialog), 300, 400);
    content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));

    vbox = gtk_vbox_new(FALSE, 5);
    gtk_container_add(GTK_CONTAINER(content_area), vbox);

    /* 群名输入 */
    label = gtk_label_new("群聊名称:");
    gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 5);

    entry = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(vbox), entry, FALSE, FALSE, 5);

    /* 成员列表 */
    label = gtk_label_new("选择成员:");
    gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 5);

    store = gtk_list_store_new(2, G_TYPE_BOOLEAN, G_TYPE_STRING);
    check_list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));

    renderer = gtk_cell_renderer_toggle_new();
    /* 立即连接toggle信号 */
    g_signal_connect(renderer, "toggled", G_CALLBACK(on_toggle_toggled), store);
    column = gtk_tree_view_column_new_with_attributes("选择", renderer, "active", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(check_list), column);

    renderer = gtk_cell_renderer_text_new();
    column = gtk_tree_view_column_new_with_attributes("用户", renderer, "text", 1, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(check_list), column);

    /* 添加用户到列表，自己默认选中 */
    int i;
    for (i = 0; i < member_count; i++) {
        gtk_list_store_append(store, &iter);
        gboolean is_self = (strcmp(members[i], my_username) == 0);
        gtk_list_store_set(store, &iter, 0, is_self, 1, members[i], -1);
    }

    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), check_list);
    gtk_widget_set_size_request(scroll, -1, 200);
    gtk_box_pack_start(GTK_BOX(vbox), scroll, TRUE, TRUE, 5);

    gtk_widget_show_all(dialog);

    result = gtk_dialog_run(GTK_DIALOG(dialog));

    if (result == GTK_RESPONSE_OK) {
        const gchar *group_name = gtk_entry_get_text(GTK_ENTRY(entry));
        if (group_name == NULL || group_name[0] == '\0') {
            GtkWidget *err_dialog = gtk_message_dialog_new(GTK_WINDOW(dialog),
                GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
                "请输入群聊名称");
            gtk_dialog_run(GTK_DIALOG(err_dialog));
            gtk_widget_destroy(err_dialog);
            gtk_widget_destroy(dialog);
            return;
        }

        /* 收集选中的成员 */
        char extra[MAX_MSG_LEN] = {0};
        GtkTreeModel *list_model = gtk_tree_view_get_model(GTK_TREE_VIEW(check_list));
        GtkTreeIter list_iter;
        gboolean valid = gtk_tree_model_get_iter_first(list_model, &list_iter);
        int first = 1;

        while (valid) {
            gboolean selected;
            gchar *username;
            gtk_tree_model_get(list_model, &list_iter, 0, &selected, 1, &username, -1);

            if (selected) {
                if (!first) strcat(extra, ",");
                strcat(extra, username);
                first = 0;
            }

            g_free(username);
            valid = gtk_tree_model_iter_next(list_model, &list_iter);
        }

        /* 发送创建群聊请求 */
        send_message_to_server(MSG_CREATE_GROUP, my_username, group_name, "", extra);

        /* 切换到群聊 */
        strncpy(current_chat_target, group_name, MAX_NAME_LEN - 1);
        is_group_chat = 1;
        GroupChatSession *gsession = find_or_create_group(group_name);
        if (gsession) {
            strncpy(gsession->owner, my_username, MAX_NAME_LEN - 1);
            gsession->is_active = 1;
            /* 解析成员列表 */
            gsession->member_count = 0;
            char *mcopy = strdup(extra);
            char *mtok = strtok(mcopy, ",");
            while (mtok && gsession->member_count < MAX_GROUP_MEMBERS) {
                strncpy(gsession->members[gsession->member_count], mtok, MAX_NAME_LEN - 1);
                gsession->member_count++;
                mtok = strtok(NULL, ",");
            }
            free(mcopy);
        }
        display_current_chat();
    }

    gtk_widget_destroy(dialog);
}

/* 显示邀请成员对话框 */
static void show_invite_dialog(void) {
    GtkWidget *dialog;
    GtkWidget *content_area;
    GtkWidget *vbox;
    GtkWidget *label;
    GtkWidget *scroll;
    GtkWidget *check_list;
    GtkListStore *store;
    GtkTreeIter iter;
    GtkCellRenderer *renderer;
    GtkTreeViewColumn *column;

    /* 获取当前在线用户列表 */
    char members[MAX_USERS][MAX_NAME_LEN];
    int member_count = 0;

    GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(user_list_view));
    GtkTreeIter list_iter;
    gboolean valid = gtk_tree_model_get_iter_first(model, &list_iter);

    while (valid) {
        gchar *username;
        gtk_tree_model_get(model, &list_iter, 1, &username, -1);
        if (username && member_count < MAX_USERS) {
            strncpy(members[member_count], username, MAX_NAME_LEN - 1);
            member_count++;
        }
        g_free(username);
        valid = gtk_tree_model_iter_next(model, &list_iter);
    }

    dialog = gtk_dialog_new_with_buttons("邀请成员",
                                          GTK_WINDOW(chat_window),
                                          GTK_DIALOG_MODAL,
                                          "邀请", GTK_RESPONSE_OK,
                                          "取消", GTK_RESPONSE_CANCEL,
                                          NULL);

    gtk_window_set_default_size(GTK_WINDOW(dialog), 300, 300);
    content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));

    vbox = gtk_vbox_new(FALSE, 5);
    gtk_container_add(GTK_CONTAINER(content_area), vbox);

    label = gtk_label_new("选择要邀请的用户:");
    gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 5);

    store = gtk_list_store_new(2, G_TYPE_BOOLEAN, G_TYPE_STRING);
    check_list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));

    renderer = gtk_cell_renderer_toggle_new();
    g_signal_connect(renderer, "toggled", G_CALLBACK(on_toggle_toggled), store);
    column = gtk_tree_view_column_new_with_attributes("选择", renderer, "active", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(check_list), column);

    renderer = gtk_cell_renderer_text_new();
    column = gtk_tree_view_column_new_with_attributes("用户", renderer, "text", 1, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(check_list), column);

    int i;
    for (i = 0; i < member_count; i++) {
        gtk_list_store_append(store, &iter);
        gtk_list_store_set(store, &iter, 0, FALSE, 1, members[i], -1);
    }

    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), check_list);
    gtk_widget_set_size_request(scroll, -1, 200);
    gtk_box_pack_start(GTK_BOX(vbox), scroll, TRUE, TRUE, 5);

    gtk_widget_show_all(dialog);

    int result = gtk_dialog_run(GTK_DIALOG(dialog));

    if (result == GTK_RESPONSE_OK) {
        char extra[MAX_MSG_LEN] = {0};
        GtkTreeModel *list_model = gtk_tree_view_get_model(GTK_TREE_VIEW(check_list));
        GtkTreeIter list_iter;
        gboolean valid = gtk_tree_model_get_iter_first(list_model, &list_iter);
        int first = 1;

        while (valid) {
            gboolean selected;
            gchar *username;
            gtk_tree_model_get(list_model, &list_iter, 0, &selected, 1, &username, -1);

            if (selected) {
                if (!first) strcat(extra, ",");
                strcat(extra, username);
                first = 0;
            }

            g_free(username);
            valid = gtk_tree_model_iter_next(list_model, &list_iter);
        }

        if (extra[0] != '\0') {
            send_message_to_server(MSG_INVITE_GROUP, my_username, current_chat_target, "", extra);
        }
    }

    gtk_widget_destroy(dialog);
}

/* 群发按钮点击 */
static void on_broadcast_clicked(GtkWidget *widget, gpointer data) {
    strncpy(current_chat_target, "[所有人]", MAX_NAME_LEN - 1);
    is_group_chat = 0;
    ChatSession *session = find_or_create_chat("[所有人]", "所有人");
    if (session) clear_chat_messages(&session->messages);
    display_current_chat();
}

/* 用户列表选择变化 */
static void on_user_selected(GtkTreeView *tree_view, GtkTreePath *path,
                              GtkTreeViewColumn *column, gpointer data) {
    GtkTreeModel *model;
    GtkTreeIter iter;
    gchar *username;

    model = gtk_tree_view_get_model(tree_view);
    if (gtk_tree_model_get_iter(model, &iter, path)) {
        gtk_tree_model_get(model, &iter, 1, &username, -1);

        /* 私聊 */
        strncpy(current_chat_target, username, MAX_NAME_LEN - 1);
        is_group_chat = 0;

        /* 清空旧消息并请求新的聊天记录 */
        ChatSession *session = find_or_create_chat(current_chat_target, NULL);
        if (session) clear_chat_messages(&session->messages);

        display_current_chat();
        send_message_to_server(MSG_HISTORY, my_username, current_chat_target, "", NULL);

        g_free(username);
    }
}

/* 登录按钮点击 */
static void on_login_clicked(GtkWidget *widget, gpointer data) {
    const gchar *username = gtk_entry_get_text(GTK_ENTRY(login_user_entry));
    const gchar *password = gtk_entry_get_text(GTK_ENTRY(login_pass_entry));
    Message msg, resp;
    int n;

    if (username[0] == '\0' || password[0] == '\0') {
        GtkWidget *dialog = gtk_message_dialog_new(
            GTK_WINDOW(login_window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
            "请输入用户名和密码");
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        return;
    }

    if (sockfd < 0) {
        if (connect_to_server(SERVER_IP, SERVER_PORT) < 0) {
            GtkWidget *dialog = gtk_message_dialog_new(
                GTK_WINDOW(login_window), GTK_DIALOG_MODAL,
                GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
                "无法连接到服务器");
            gtk_dialog_run(GTK_DIALOG(dialog));
            gtk_widget_destroy(dialog);
            return;
        }
    }

    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_LOGIN;
    strncpy(msg.sender, username, MAX_NAME_LEN - 1);
    strncpy(msg.content, password, MAX_MSG_LEN - 1);
    send(sockfd, &msg, sizeof(msg), 0);

    n = recv(sockfd, &resp, sizeof(resp), 0);
    if (n <= 0) {
        GtkWidget *dialog = gtk_message_dialog_new(
            GTK_WINDOW(login_window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
            "服务器无响应");
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        close(sockfd);
        sockfd = -1;
        return;
    }

    if (resp.type == MSG_RESPONSE && resp.status == STATUS_OK) {
        char title[128];
        strncpy(my_username, username, MAX_NAME_LEN - 1);
        logged_in = 1;

        snprintf(title, sizeof(title), "Linux网络聊天系统 - 当前用户: %s", my_username);
        gtk_window_set_title(GTK_WINDOW(chat_window), title);

        gtk_widget_hide(login_window);
        gtk_widget_show_all(chat_window);
        /* 隐藏群聊操作按钮(显示全部后需要重新隐藏) */
        gtk_widget_hide(action_hbox);

        pthread_t tid;
        pthread_create(&tid, NULL, recv_thread_func, NULL);
        pthread_detach(tid);
    } else {
        GtkWidget *dialog = gtk_message_dialog_new(
            GTK_WINDOW(login_window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
            "登录失败: %s", resp.content);
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
    }
}

/* 注册按钮点击 */
static void on_register_clicked(GtkWidget *widget, gpointer data) {
    gtk_widget_hide(login_window);
    gtk_widget_show_all(reg_window);
}

/* 注册确认按钮 */
static void on_reg_confirm_clicked(GtkWidget *widget, gpointer data) {
    const gchar *username = gtk_entry_get_text(GTK_ENTRY(reg_user_entry));
    const gchar *password = gtk_entry_get_text(GTK_ENTRY(reg_pass_entry));
    const gchar *nickname = gtk_entry_get_text(GTK_ENTRY(reg_nick_entry));
    Message msg, resp;
    int n;

    if (username[0] == '\0' || password[0] == '\0' || nickname[0] == '\0') {
        GtkWidget *dialog = gtk_message_dialog_new(
            GTK_WINDOW(reg_window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
            "请填写所有字段");
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        return;
    }

    if (sockfd < 0) {
        if (connect_to_server(SERVER_IP, SERVER_PORT) < 0) {
            GtkWidget *dialog = gtk_message_dialog_new(
                GTK_WINDOW(reg_window), GTK_DIALOG_MODAL,
                GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
                "无法连接到服务器");
            gtk_dialog_run(GTK_DIALOG(dialog));
            gtk_widget_destroy(dialog);
            return;
        }
    }

    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_REGISTER;
    strncpy(msg.sender, username, MAX_NAME_LEN - 1);
    strncpy(msg.content, password, MAX_MSG_LEN - 1);
    strncpy(msg.nickname, nickname, MAX_NAME_LEN - 1);
    send(sockfd, &msg, sizeof(msg), 0);

    n = recv(sockfd, &resp, sizeof(resp), 0);
    if (n <= 0) {
        GtkWidget *dialog = gtk_message_dialog_new(
            GTK_WINDOW(reg_window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
            "服务器无响应");
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        close(sockfd);
        sockfd = -1;
        return;
    }

    if (resp.type == MSG_RESPONSE && resp.status == STATUS_OK) {
        GtkWidget *dialog = gtk_message_dialog_new(
            GTK_WINDOW(reg_window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
            "注册成功，请登录");
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);

        close(sockfd);
        sockfd = -1;
        gtk_widget_hide(reg_window);
        gtk_widget_show_all(login_window);
    } else {
        GtkWidget *dialog = gtk_message_dialog_new(
            GTK_WINDOW(reg_window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
            "注册失败: %s", resp.content);
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
    }
}

/* 返回登录窗口 */
static void on_reg_back_clicked(GtkWidget *widget, gpointer data) {
    if (sockfd >= 0) {
        close(sockfd);
        sockfd = -1;
    }
    gtk_widget_hide(reg_window);
    gtk_widget_show_all(login_window);
}

/* 踢人按钮 */
static void on_kick_clicked(GtkWidget *widget, gpointer data) {
    if (!is_group_chat || current_chat_target[0] == '\0') return;

    GroupChatSession *session = find_or_create_group(current_chat_target);
    if (session == NULL || session->member_count == 0) {
        GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(chat_window),
            GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
            "没有可踢出的成员");
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        return;
    }

    GtkWidget *dialog;
    GtkWidget *content_area;
    GtkWidget *vbox;
    GtkWidget *label;
    GtkWidget *scroll;
    GtkWidget *list_view;
    GtkListStore *store;
    GtkTreeIter iter;
    GtkCellRenderer *renderer;
    GtkTreeViewColumn *column;

    dialog = gtk_dialog_new_with_buttons("踢出成员",
                                          GTK_WINDOW(chat_window),
                                          GTK_DIALOG_MODAL,
                                          "踢出", GTK_RESPONSE_OK,
                                          "取消", GTK_RESPONSE_CANCEL,
                                          NULL);

    gtk_window_set_default_size(GTK_WINDOW(dialog), 250, 300);
    content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    vbox = gtk_vbox_new(FALSE, 5);
    gtk_container_add(GTK_CONTAINER(content_area), vbox);

    label = gtk_label_new("选择要踢出的成员:");
    gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 5);

    /* 成员列表 */
    store = gtk_list_store_new(1, G_TYPE_STRING);
    list_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);

    renderer = gtk_cell_renderer_text_new();
    column = gtk_tree_view_column_new_with_attributes("成员", renderer, "text", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(list_view), column);

    /* 添加成员（排除群主自己） */
    int i;
    for (i = 0; i < session->member_count; i++) {
        if (strcmp(session->members[i], my_username) != 0) {
            gtk_list_store_append(store, &iter);
            gtk_list_store_set(store, &iter, 0, session->members[i], -1);
        }
    }

    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), list_view);
    gtk_widget_set_size_request(scroll, -1, 200);
    gtk_box_pack_start(GTK_BOX(vbox), scroll, TRUE, TRUE, 5);

    gtk_widget_show_all(dialog);

    int result = gtk_dialog_run(GTK_DIALOG(dialog));
    if (result == GTK_RESPONSE_OK) {
        GtkTreeSelection *selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(list_view));
        GtkTreeModel *model;
        if (gtk_tree_selection_get_selected(selection, &model, &iter)) {
            gchar *username;
            gtk_tree_model_get(model, &iter, 0, &username, -1);
            send_message_to_server(MSG_KICK_GROUP, my_username, current_chat_target, username, NULL);
            g_free(username);
        }
    }

    gtk_widget_destroy(dialog);
}

/* 退群/解散群聊按钮 */
static void on_leave_group_clicked(GtkWidget *widget, gpointer data) {
    if (!is_group_chat || current_chat_target[0] == '\0') return;

    GroupChatSession *session = find_or_create_group(current_chat_target);
    if (session && strcmp(session->owner, my_username) == 0) {
        /* 群主: 解散群聊 */
        send_message_to_server(MSG_DISBAND_GROUP, my_username, current_chat_target, "", NULL);
        /* 标记群聊为非活跃并更新列表 */
        session->is_active = 0;
        refresh_group_list();
    } else {
        /* 普通成员: 退出群聊 */
        send_message_to_server(MSG_LEAVE_GROUP, my_username, current_chat_target, "", NULL);
        /* 标记群聊为非活跃并更新列表 */
        if (session) {
            session->is_active = 0;
            refresh_group_list();
        }
    }

    /* 切换到无聊天状态 */
    current_chat_target[0] = '\0';
    is_group_chat = 0;
    display_current_chat();
}

/* 窗口关闭 */
static void on_window_destroy(GtkWidget *widget, gpointer data) {
    if (sockfd >= 0) {
        send_message_to_server(MSG_LOGOUT, my_username, NULL, NULL, NULL);
        close(sockfd);
    }
    gtk_main_quit();
}

/* ========== 创建UI ========== */

/* 创建登录窗口 */
static GtkWidget *create_login_window(void) {
    GtkWidget *window;
    GtkWidget *vbox, *hbox;
    GtkWidget *label, *button;

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "聊天系统 - 登录");
    gtk_window_set_default_size(GTK_WINDOW(window), 350, 250);
    gtk_window_set_position(GTK_WINDOW(window), GTK_WIN_POS_CENTER);
    gtk_container_set_border_width(GTK_CONTAINER(window), 20);

    vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(window), vbox);

    label = gtk_label_new("Linux网络聊天系统");
    gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 10);

    hbox = gtk_hbox_new(FALSE, 5);
    label = gtk_label_new("用户名:");
    gtk_widget_set_size_request(label, 60, -1);
    login_user_entry = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(hbox), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hbox), login_user_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

    hbox = gtk_hbox_new(FALSE, 5);
    label = gtk_label_new("密  码:");
    gtk_widget_set_size_request(label, 60, -1);
    login_pass_entry = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(login_pass_entry), FALSE);
    gtk_box_pack_start(GTK_BOX(hbox), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hbox), login_pass_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

    hbox = gtk_hbox_new(TRUE, 10);
    button = gtk_button_new_with_label("登 录");
    g_signal_connect(button, "clicked", G_CALLBACK(on_login_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(hbox), button, TRUE, TRUE, 0);

    button = gtk_button_new_with_label("注 册");
    g_signal_connect(button, "clicked", G_CALLBACK(on_register_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(hbox), button, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 10);

    g_signal_connect(window, "destroy", G_CALLBACK(on_window_destroy), NULL);

    return window;
}

/* 创建注册窗口 */
static GtkWidget *create_reg_window(void) {
    GtkWidget *window;
    GtkWidget *vbox, *hbox;
    GtkWidget *label, *button;

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "聊天系统 - 注册");
    gtk_window_set_default_size(GTK_WINDOW(window), 350, 300);
    gtk_window_set_position(GTK_WINDOW(window), GTK_WIN_POS_CENTER);
    gtk_container_set_border_width(GTK_CONTAINER(window), 20);
    g_signal_connect(window, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);

    vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(window), vbox);

    label = gtk_label_new("用户注册");
    gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 10);

    hbox = gtk_hbox_new(FALSE, 5);
    label = gtk_label_new("用户名:");
    gtk_widget_set_size_request(label, 60, -1);
    reg_user_entry = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(hbox), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hbox), reg_user_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

    hbox = gtk_hbox_new(FALSE, 5);
    label = gtk_label_new("密  码:");
    gtk_widget_set_size_request(label, 60, -1);
    reg_pass_entry = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(reg_pass_entry), FALSE);
    gtk_box_pack_start(GTK_BOX(hbox), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hbox), reg_pass_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

    hbox = gtk_hbox_new(FALSE, 5);
    label = gtk_label_new("昵  称:");
    gtk_widget_set_size_request(label, 60, -1);
    reg_nick_entry = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(hbox), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hbox), reg_nick_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

    hbox = gtk_hbox_new(TRUE, 10);
    button = gtk_button_new_with_label("确认注册");
    g_signal_connect(button, "clicked", G_CALLBACK(on_reg_confirm_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(hbox), button, TRUE, TRUE, 0);

    button = gtk_button_new_with_label("返 回");
    g_signal_connect(button, "clicked", G_CALLBACK(on_reg_back_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(hbox), button, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 10);

    return window;
}

/* 创建聊天窗口 */
static GtkWidget *create_chat_window(void) {
    GtkWidget *window;
    GtkWidget *hpaned, *vbox_left, *vbox_right;
    GtkWidget *scrollwin, *button, *hbox;
    GtkCellRenderer *renderer;
    GtkTreeViewColumn *column;

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Linux网络聊天系统");
    gtk_window_set_default_size(GTK_WINDOW(window), 800, 600);
    gtk_window_set_position(GTK_WINDOW(window), GTK_WIN_POS_CENTER);
    gtk_container_set_border_width(GTK_CONTAINER(window), 5);
    g_signal_connect(window, "destroy", G_CALLBACK(on_window_destroy), NULL);

    /* 水平分割面板 */
    hpaned = gtk_hpaned_new();
    gtk_container_add(GTK_CONTAINER(window), hpaned);

    /* 左侧: 标签页(私聊/群聊) */
    vbox_left = gtk_vbox_new(FALSE, 5);
    gtk_widget_set_size_request(vbox_left, 200, -1);

    notebook = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(vbox_left), notebook, TRUE, TRUE, 0);

    /* 私聊标签页 */
    user_store = gtk_list_store_new(3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    user_list_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(user_store));
    /* 不 unref user_store，保持引用 */

    renderer = gtk_cell_renderer_text_new();
    column = gtk_tree_view_column_new_with_attributes(
        "所有用户", renderer, "text", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(user_list_view), column);

    g_signal_connect(user_list_view, "row-activated",
                     G_CALLBACK(on_user_selected), NULL);

    scrollwin = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scrollwin), user_list_view);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), scrollwin,
                             gtk_label_new("私聊"));

    /* 群聊标签页 */
    group_store = gtk_list_store_new(1, G_TYPE_STRING);
    group_list_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(group_store));

    renderer = gtk_cell_renderer_text_new();
    column = gtk_tree_view_column_new_with_attributes(
        "我的群聊", renderer, "text", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(group_list_view), column);

    g_signal_connect(group_list_view, "row-activated",
                     G_CALLBACK(on_group_selected), NULL);

    scrollwin = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scrollwin), group_list_view);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), scrollwin,
                             gtk_label_new("群聊"));

    /* 创建群聊按钮 */
    GtkWidget *create_group_btn = gtk_button_new_with_label("创建新群聊");
    g_signal_connect(create_group_btn, "clicked",
                     G_CALLBACK(on_create_group_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(vbox_left), create_group_btn, FALSE, FALSE, 5);

    /* 群发消息按钮 */
    broadcast_button = gtk_button_new_with_label("群发消息");
    g_signal_connect(broadcast_button, "clicked",
                     G_CALLBACK(on_broadcast_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(vbox_left), broadcast_button, FALSE, FALSE, 5);

    gtk_paned_add1(GTK_PANED(hpaned), vbox_left);

    /* 右侧: 聊天区域 */
    vbox_right = gtk_vbox_new(FALSE, 5);

    /* 聊天对象标签 */
    chat_target_label = gtk_label_new("请选择聊天对象");
    gtk_box_pack_start(GTK_BOX(vbox_right), chat_target_label, FALSE, FALSE, 5);

    /* 操作按钮栏 (群聊时显示) */
    action_hbox = gtk_hbox_new(TRUE, 5);

    invite_button = gtk_button_new_with_label("邀请成员");
    g_signal_connect(invite_button, "clicked", G_CALLBACK(on_invite_button_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(action_hbox), invite_button, TRUE, TRUE, 0);

    kick_button = gtk_button_new_with_label("踢出成员");
    g_signal_connect(kick_button, "clicked", G_CALLBACK(on_kick_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(action_hbox), kick_button, TRUE, TRUE, 0);

    leave_button = gtk_button_new_with_label("退出群聊");
    g_signal_connect(leave_button, "clicked", G_CALLBACK(on_leave_group_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(action_hbox), leave_button, TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(vbox_right), action_hbox, FALSE, FALSE, 0);
    /* 初始隐藏 */
    gtk_widget_hide(action_hbox);

    /* 聊天消息显示区 */
    scrollwin = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrollwin),
                                    GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    chat_textview = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(chat_textview), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(chat_textview), GTK_WRAP_WORD_CHAR);
    chat_buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(chat_textview));
    gtk_container_add(GTK_CONTAINER(scrollwin), chat_textview);
    gtk_box_pack_start(GTK_BOX(vbox_right), scrollwin, TRUE, TRUE, 0);

    /* 输入区域 */
    hbox = gtk_hbox_new(FALSE, 5);
    chat_input = gtk_entry_new();
    g_signal_connect(chat_input, "activate", G_CALLBACK(on_input_activate), NULL);
    gtk_box_pack_start(GTK_BOX(hbox), chat_input, TRUE, TRUE, 0);

    send_button = gtk_button_new_with_label("发 送");
    g_signal_connect(send_button, "clicked", G_CALLBACK(on_send_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(hbox), send_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox_right), hbox, FALSE, FALSE, 5);

    gtk_paned_add2(GTK_PANED(hpaned), vbox_right);

    return window;
}

int main(int argc, char *argv[]) {
    /* 设置中文输入法环境变量 */
    /* 中文输入法支持 */
    setenv("GTK_IM_MODULE", "fcitx5", 1);
    setenv("QT_IM_MODULE", "fcitx5", 1);
    setenv("XMODIFIERS", "@im=fcitx5", 1);

    gtk_init(&argc, &argv);

    login_window = create_login_window();
    reg_window = create_reg_window();
    chat_window = create_chat_window();

    gtk_widget_show_all(login_window);
    gtk_main();

    return 0;
}
