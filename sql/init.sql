-- init.sql - 聊天系统数据库初始化脚本
-- 使用方法: mysql -u root -p < sql/init.sql

-- 创建数据库
CREATE DATABASE IF NOT EXISTS chat_db
    DEFAULT CHARACTER SET utf8mb4
    DEFAULT COLLATE utf8mb4_unicode_ci;

USE chat_db;

-- 用户表
CREATE TABLE IF NOT EXISTS users (
    id INT AUTO_INCREMENT PRIMARY KEY,
    username VARCHAR(32) NOT NULL UNIQUE COMMENT '用户名',
    password VARCHAR(64) NOT NULL COMMENT '密码',
    nickname VARCHAR(32) NOT NULL COMMENT '昵称',
    status INT DEFAULT 0 COMMENT '状态: 0-离线, 1-在线',
    created_at DATETIME DEFAULT CURRENT_TIMESTAMP COMMENT '注册时间',
    INDEX idx_username (username),
    INDEX idx_status (status)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='用户信息表';

-- 离线消息表
CREATE TABLE IF NOT EXISTS messages (
    id INT AUTO_INCREMENT PRIMARY KEY,
    sender VARCHAR(32) NOT NULL COMMENT '发送者',
    receiver VARCHAR(32) NOT NULL COMMENT '接收者',
    content TEXT NOT NULL COMMENT '消息内容',
    sent_at DATETIME DEFAULT CURRENT_TIMESTAMP COMMENT '发送时间',
    delivered INT DEFAULT 0 COMMENT '投递状态: 0-未送达, 1-已送达',
    INDEX idx_receiver (receiver),
    INDEX idx_delivered (delivered)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='离线消息表';

-- 聊天记录表
CREATE TABLE IF NOT EXISTS chat_history (
    id INT AUTO_INCREMENT PRIMARY KEY,
    sender VARCHAR(32) NOT NULL COMMENT '发送者',
    receiver VARCHAR(32) NOT NULL COMMENT '接收者',
    content TEXT NOT NULL COMMENT '消息内容',
    is_group INT DEFAULT 0 COMMENT '是否群聊: 0-否, 1-是',
    sent_at DATETIME DEFAULT CURRENT_TIMESTAMP COMMENT '发送时间',
    INDEX idx_sender (sender),
    INDEX idx_receiver (receiver)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='聊天记录表';

-- 群聊表
CREATE TABLE IF NOT EXISTS groups_tbl (
    id INT AUTO_INCREMENT PRIMARY KEY,
    group_name VARCHAR(32) NOT NULL UNIQUE COMMENT '群名',
    owner VARCHAR(32) NOT NULL COMMENT '群主',
    created_at DATETIME DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    INDEX idx_group_name (group_name)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='群聊信息表';

-- 群成员表
CREATE TABLE IF NOT EXISTS group_members (
    id INT AUTO_INCREMENT PRIMARY KEY,
    group_name VARCHAR(32) NOT NULL COMMENT '群名',
    username VARCHAR(32) NOT NULL COMMENT '用户名',
    UNIQUE KEY uk_member (group_name, username),
    INDEX idx_group (group_name),
    INDEX idx_user (username)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='群成员表';

-- 插入测试数据(可选)
INSERT INTO users(username, password, nickname) VALUES
    ('admin', 'admin123', '管理员'),
    ('zhangsan', '123456', '张三'),
    ('lisi', '123456', '李四')
ON DUPLICATE KEY UPDATE username=username;

SELECT '数据库初始化完成' AS result;
