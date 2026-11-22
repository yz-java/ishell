#ifndef ABOUTDIALOG_H
#define ABOUTDIALOG_H

class QWidget;

// 显示模态的“关于 ishell”对话框：软件简介、功能概览、技术栈和项目地址。
// 内容以只读富文本展示，外部链接交给系统浏览器打开。
void showAboutDialog(QWidget *parent);

#endif  // ABOUTDIALOG_H
