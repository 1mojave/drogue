#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTreeWidget>

#include "desk.h"

class RightsTable : public QTreeWidget {
    Q_OBJECT

public:
    RightsTable(bool three, QWidget *parent = nullptr);
    void set(quint64 allow, quint64 deny = 0);
    quint64 allow() const;
    quint64 deny() const;

signals:
    void edited();

private:
    const bool three;
    bool filling = false;
};

class ServerSettings : public QDialog {
    Q_OBJECT

public:
    ServerSettings(Desk &desk, Id guild, Id channel);

private:
    QWidget *channelsTab();
    QWidget *rolesTab();
    QWidget *membersTab();
    QWidget *invitesTab();
    QWidget *bansTab();
    QWidget *emojiTab();
    QWidget *auditTab();
    void fillChannels();
    void showChannel();
    void showRule();
    void applyChannel();
    void fillRoles();
    void showRole();
    void applyRole();
    void fillMembers();
    void load(const QString &path, QTreeWidget *tree, std::function<void(const QJsonValue &)> fill);
    QString path(const QString &rest) const;
    bool may(quint64 permission) const;

    Desk &desk;
    Client &client;
    const Id guild;
    Id channel;
    QTreeWidget *channels, *rules, *roles, *members, *invites, *bans, *emojis, *audit;
    QLineEdit *channelName, *roleName, *memberSearch;
    QPlainTextEdit *topic;
    QLabel *topicCount;
    QCheckBox *nsfw, *hoist, *mentionable;
    RightsTable *ruleRights, *roleRights;
    QPushButton *applyChannelButton, *resetChannelButton, *deleteChannelButton, *applyRoleButton, *resetRoleButton, *deleteRoleButton, *colorButton;
    int roleColor = 0;
};
