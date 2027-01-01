#include "server.h"

#include <QBuffer>
#include <QColorDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLocale>
#include <QMenuBar>
#include <QPointer>
#include <QSplitter>
#include <QVBoxLayout>

#include "media.h"
#include "prefs.h"
#include "theme.h"

static const QList<std::pair<int, QString>> flags{
    {3, "Administrator"}, {5, "Manage Guild"}, {28, "Manage Roles"}, {4, "Manage Channels"}, {1, "Kick Members"}, {2, "Ban Members"}, {0, "Create Instant Invite"},
    {40, "Time Out Members"}, {26, "Change Nickname"}, {27, "Manage Nicknames"}, {30, "Manage Emojis"}, {29, "Manage Webhooks"}, {7, "View Audit Log"}, {19, "View Guild Insights"},
    {10, "Read Messages"}, {11, "Send Messages"}, {38, "Send Messages in Threads"}, {35, "Use Public Threads"}, {36, "Use Private Threads"}, {34, "Manage Threads"},
    {12, "Send TTS Messages"}, {13, "Manage Messages"}, {14, "Embed Links"}, {15, "Attach Files"}, {16, "Read Message History"}, {17, "Mention Everyone"},
    {18, "Use External Emojis"}, {37, "Use External Stickers"}, {6, "Add Reactions"}, {31, "Use Slash Commands"}, {49, "Send Polls"}, {33, "Manage Events"},
    {20, "Connect"}, {21, "Speak"}, {9, "Go Live (Stream)"}, {22, "Mute Members"}, {23, "Deafen Members"}, {24, "Move Members"}, {25, "Use VAD"}, {8, "Priority Speaker"}, {32, "Request to Speak"}};

static quint64 knownBits()
{
    quint64 all = 0;
    for (const auto &flag : flags)
        all |= 1ull << flag.first;
    return all;
}

RightsTable::RightsTable(bool three, QWidget *parent) : QTreeWidget(parent), three(three)
{
    setRootIsDecorated(false);
    setHeaderLabels(three ? QStringList{"Permission", "Allow", "Deny"} : QStringList{"Permission"});
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (const auto &flag : flags) {
        if (three && (flag.first == 3 || flag.first == 5 || flag.first == 1 || flag.first == 2 || flag.first == 7 || flag.first == 19))
            continue;
        auto *item = new QTreeWidgetItem(this, {flag.second});
        item->setData(0, Qt::UserRole, flag.first);
        for (int column = three ? 1 : 0; column <= (three ? 2 : 0); ++column)
            item->setCheckState(column, Qt::Unchecked);
    }
    connect(this, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
        if (filling)
            return;
        if (this->three && column && item->checkState(column) == Qt::Checked) {
            filling = true;
            item->setCheckState(3 - column, Qt::Unchecked);
            filling = false;
        }
        emit edited();
    });
}

void RightsTable::set(quint64 allow, quint64 deny)
{
    filling = true;
    setProperty("allow", allow & ~knownBits());
    setProperty("deny", deny & ~knownBits());
    for (int n = 0; n < topLevelItemCount(); ++n) {
        auto *item = topLevelItem(n);
        const quint64 bit = 1ull << item->data(0, Qt::UserRole).toInt();
        if (three) {
            item->setCheckState(1, allow & bit ? Qt::Checked : Qt::Unchecked);
            item->setCheckState(2, deny & bit ? Qt::Checked : Qt::Unchecked);
        } else {
            item->setCheckState(0, allow & bit ? Qt::Checked : Qt::Unchecked);
        }
    }
    filling = false;
}

quint64 RightsTable::allow() const
{
    quint64 out = property("allow").toULongLong();
    for (int n = 0; n < topLevelItemCount(); ++n)
        if (topLevelItem(n)->checkState(three ? 1 : 0) == Qt::Checked)
            out |= 1ull << topLevelItem(n)->data(0, Qt::UserRole).toInt();
    return out;
}

quint64 RightsTable::deny() const
{
    quint64 out = property("deny").toULongLong();
    for (int n = 0; three && n < topLevelItemCount(); ++n)
        if (topLevelItem(n)->checkState(2) == Qt::Checked)
            out |= 1ull << topLevelItem(n)->data(0, Qt::UserRole).toInt();
    return out;
}

static QPushButton *press(const QString &symbol, const QString &text, QLayout *into)
{
    auto *button = symbol.isEmpty() ? new QPushButton(text) : new QPushButton(icon(symbol), text);
    button->setAutoDefault(false);
    into->addWidget(button);
    return button;
}

static QTreeWidget *table(const QStringList &heads)
{
    auto *tree = new QTreeWidget;
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setHeaderLabels(heads);
    return tree;
}

static Id idIn(const QTreeWidgetItem *item)
{
    return item ? item->data(0, Qt::UserRole).toULongLong() : 0;
}

ServerSettings::ServerSettings(Desk &desk, Id guild, Id channel) : QDialog(desk.window), desk(desk), client(desk.client), guild(guild), channel(channel)
{
    setAttribute(Qt::WA_DeleteOnClose);
    const auto name = client.store.guilds.value(guild).name;
    setWindowTitle(name);
    resize(672, 532);
    auto *column = new QVBoxLayout(this);
    auto *bar = new QMenuBar;
    bar->addMenu("Window")->addAction("Close", QKeySequence("Ctrl+W"), this, &QDialog::close);
    column->setMenuBar(bar);
    auto *title = new QLabel(name);
    title->setTextFormat(Qt::PlainText);
    title->setMargin(6);
    title->setIndent(30);
    column->addWidget(title);
    auto *tabs = new QTabWidget;
    tabs->setIconSize(QSize(16, 16));
    tabs->addTab(channelsTab(), icon("list-ul"), "Channels");
    tabs->addTab(rolesTab(), icon("project-diagram"), "Roles");
    tabs->addTab(membersTab(), icon("users"), "Members");
    tabs->addTab(invitesTab(), icon("calendar-alt"), "Invites");
    tabs->addTab(bansTab(), icon("ban"), "Bans");
    tabs->addTab(emojiTab(), icon("smile"), "Emoji");
    tabs->addTab(auditTab(), icon("file"), "Audit Log");
    column->addWidget(tabs);
    connect(&client, &Client::listsChanged, this, [this] {
        if (!client.store.guilds.contains(this->guild)) {
            close();
            return;
        }
        fillChannels();
        fillRoles();
    });
    connect(tabs, &QTabWidget::currentChanged, this, [this](int at) {
        if (at == 2)
            fillMembers();
        if (at == 3 && !invites->topLevelItemCount())
            load(path("/invites"), invites, [this](const QJsonValue &body) {
                for (const QJsonValue invite : body.toArray())
                    (new QTreeWidgetItem(invites, {invite["code"].toString(), invite["inviter"]["username"].toString(), "#" + invite["channel"]["name"].toString(),
                                                   QString("%1 / %2").arg(invite["uses"].toInt()).arg(invite["max_uses"].toInt() ? QString::number(invite["max_uses"].toInt()) : "unlimited"),
                                                   invite["expires_at"].isString() ? QLocale().toString(QDateTime::fromString(invite["expires_at"].toString(), Qt::ISODate).toLocalTime(), QLocale::ShortFormat) : "Never"}));
            });
        if (at == 4 && !bans->topLevelItemCount())
            load(path("/bans"), bans, [this](const QJsonValue &body) {
                for (const QJsonValue ban : body.toArray()) {
                    const auto user = User::from(ban["user"].toObject());
                    auto *item = new QTreeWidgetItem(bans, {user.tag(), ban["reason"].toString()});
                    item->setData(0, Qt::UserRole, user.id);
                }
            });
        if (at == 5)
            load(path("/emojis"), emojis, [this](const QJsonValue &body) {
                for (const QJsonValue entry : body.toArray()) {
                    const auto emoji = Emoji::from(entry.toObject());
                    auto *item = new QTreeWidgetItem(emojis, {emoji.name, entry["user"]["username"].toString()});
                    item->setData(0, Qt::UserRole, emoji.id);
                    Media::get().fetch(emoji.url(48), emojis, [tree = emojis, id = emoji.id](const QByteArray &bytes) {
                        QPixmap picture;
                        if (!picture.loadFromData(bytes))
                            return;
                        for (int n = 0; n < tree->topLevelItemCount(); ++n)
                            if (idIn(tree->topLevelItem(n)) == id)
                                tree->topLevelItem(n)->setIcon(0, picture);
                    });
                }
            });
        if (at == 6 && !audit->topLevelItemCount())
            load(path("/audit-logs?limit=100"), audit, [this](const QJsonValue &body) {
                static const QHash<int, QString> names{{1, "Update Server"}, {10, "Create Channel"}, {11, "Update Channel"}, {12, "Delete Channel"}, {13, "Create Channel Overwrite"}, {14, "Update Channel Overwrite"}, {15, "Delete Channel Overwrite"}, {20, "Kick Member"}, {21, "Prune Members"}, {22, "Ban Member"}, {23, "Unban Member"}, {24, "Update Member"}, {25, "Update Member Roles"}, {26, "Move Member"}, {27, "Disconnect Member"}, {28, "Add Bot"}, {30, "Create Role"}, {31, "Update Role"}, {32, "Delete Role"}, {40, "Create Invite"}, {41, "Update Invite"}, {42, "Delete Invite"}, {50, "Create Webhook"}, {51, "Update Webhook"}, {52, "Delete Webhook"}, {60, "Create Emoji"}, {61, "Update Emoji"}, {62, "Delete Emoji"}, {72, "Delete Message"}, {73, "Delete Messages"}, {74, "Pin Message"}, {75, "Unpin Message"}};
                QHash<Id, QString> people;
                for (const QJsonValue user : body["users"].toArray())
                    people[idOf(user["id"])] = User::from(user.toObject()).tag();
                for (const QJsonValue entry : body["audit_log_entries"].toArray()) {
                    const int kind = entry["action_type"].toInt();
                    const Id target = idOf(entry["target_id"]);
                    new QTreeWidgetItem(audit, {QLocale().toString(QDateTime::fromMSecsSinceEpoch(millisOf(idOf(entry["id"]))), QLocale::ShortFormat), people.value(idOf(entry["user_id"]), "Unknown"),
                                                names.value(kind, QString("Action %1").arg(kind)), people.contains(target) ? people[target] : client.store.channels.contains(target) ? client.store.title(target) : target ? QString::number(target) : QString(),
                                                entry["reason"].toString()});
                }
            });
    });
    fillChannels();
    fillRoles();
}

QString ServerSettings::path(const QString &rest) const
{
    return QString("/guilds/%1").arg(guild) + rest;
}

bool ServerSettings::may(quint64 permission) const
{
    return client.store.guildPermissions(guild) & permission;
}

void ServerSettings::load(const QString &where, QTreeWidget *tree, std::function<void(const QJsonValue &)> fill)
{
    client.call("GET", where, {}, [self = QPointer(this), tree, fill](const QJsonValue &body) {
        if (!self)
            return;
        tree->clear();
        fill(body);
    }, [self = QPointer(this), tree](const QString &why) {
        if (!self)
            return;
        tree->clear();
        new QTreeWidgetItem(tree, {why});
    });
}

QWidget *ServerSettings::channelsTab()
{
    auto *tab = new QWidget;
    auto *column = new QVBoxLayout(tab);
    auto *split = new QSplitter;
    channels = new QTreeWidget;
    channels->setHeaderHidden(true);
    channels->setSelectionMode(QAbstractItemView::ExtendedSelection);
    channels->setIconSize(QSize(13, 13));
    split->addWidget(channels);
    auto *sides = new QTabWidget;
    auto *details = new QWidget;
    auto *form = new QVBoxLayout(details);
    form->addWidget(new QLabel("Channel Name"));
    channelName = new QLineEdit;
    channelName->setMaxLength(100);
    form->addWidget(channelName);
    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel("Topic"));
    row->addStretch();
    topicCount = new QLabel("0 / 1024");
    row->addWidget(topicCount);
    form->addLayout(row);
    topic = new QPlainTextEdit;
    topic->setMaximumHeight(90);
    form->addWidget(topic);
    nsfw = new QCheckBox("NSFW");
    form->addWidget(nsfw);
    form->addStretch();
    sides->addTab(details, icon("cog"), "Properties");
    auto *access = new QWidget;
    auto *both = new QVBoxLayout(access);
    rules = new QTreeWidget;
    rules->setHeaderHidden(true);
    rules->setRootIsDecorated(false);
    rules->setMaximumHeight(110);
    both->addWidget(rules);
    ruleRights = new RightsTable(true);
    both->addWidget(ruleRights);
    auto *under = new QHBoxLayout;
    auto *add = press("plus", "Add", under), *gone = press("times", "Delete", under), *keep = press("share-square", "Apply", under);
    both->addLayout(under);
    sides->addTab(access, icon("shield-alt"), "Permissions");
    split->addWidget(sides);
    split->setSizes({310, 310});
    column->addWidget(split);
    auto *bottom = new QHBoxLayout;
    auto *create = press("plus", "Create Channel", bottom);
    auto *menu = new QMenu(create);
    for (const auto &[kind, name] : {std::pair(0, "Text Channel"), std::pair(4, "Category")})
        menu->addAction(name, this, [this, kind, name] {
            bool ok = false;
            const auto title = QInputDialog::getText(this, QString("Create ") + name, "Channel Name", QLineEdit::Normal, {}, &ok).trimmed();
            if (!ok || title.isEmpty())
                return;
            QJsonObject body{{"name", title}, {"type", kind}};
            const auto here = client.store.channels.value(channel);
            const Id parent = here.type == 4 ? here.id : here.parent;
            if (kind != 4 && parent)
                body["parent_id"] = QString::number(parent);
            client.call("POST", path("/channels"), body);
        });
    create->setMenu(menu);
    create->setEnabled(may(Perm::ManageChannels));
    deleteChannelButton = press("times", "Delete Channels", bottom);
    bottom->addStretch();
    resetChannelButton = press("undo", "Reset Changes", bottom);
    applyChannelButton = press("share-square", "Apply", bottom);
    column->addLayout(bottom);

    const auto touched = [this] {
        resetChannelButton->setEnabled(true);
        applyChannelButton->setEnabled(topic->toPlainText().size() <= 1024 && !channelName->text().trimmed().isEmpty());
    };
    connect(channelName, &QLineEdit::textEdited, this, touched);
    connect(nsfw, &QCheckBox::clicked, this, touched);
    connect(topic, &QPlainTextEdit::textChanged, this, [this, touched] {
        topicCount->setText(QString("%1 / 1024").arg(topic->toPlainText().size()));
        if (topic->hasFocus())
            touched();
    });
    connect(channels, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        if (!item)
            return;
        channel = idIn(item);
        showChannel();
    });
    connect(resetChannelButton, &QPushButton::clicked, this, &ServerSettings::showChannel);
    connect(applyChannelButton, &QPushButton::clicked, this, &ServerSettings::applyChannel);
    connect(deleteChannelButton, &QPushButton::clicked, this, [this] {
        const auto picked = channels->selectedItems();
        if (picked.isEmpty() || !desk.confirm("Confirm Channel Deletion", picked.size() == 1 ? QString("Delete %1? This can't be undone.").arg(picked[0]->text(0)) : QString("Delete %1 selected channels? This can't be undone.").arg(picked.size()), "Delete"))
            return;
        for (const auto *item : picked)
            client.call("DELETE", QString("/channels/%1").arg(idIn(item)));
    });
    connect(rules, &QTreeWidget::currentItemChanged, this, &ServerSettings::showRule);
    connect(add, &QPushButton::clicked, this, [this, add] {
        QMenu menu;
        for (const auto &role : client.store.guilds.value(guild).roles) {
            bool known = false;
            for (const auto &rule : client.store.channels.value(channel).overwrites)
                known = known || rule.id == role.id;
            if (known)
                continue;
            const Id id = role.id;
            menu.addAction(QString(role.name).replace('&', "&&"), this, [this, id] {
                client.call("PUT", QString("/channels/%1/permissions/%2").arg(channel).arg(id), QJsonObject{{"id", QString::number(id)}, {"type", 0}, {"allow", "0"}, {"deny", "0"}});
            });
        }
        menu.exec(add->mapToGlobal(QPoint(0, add->height())));
    });
    connect(gone, &QPushButton::clicked, this, [this] {
        if (const auto *item = rules->currentItem(); item && desk.confirm("Confirm Permission Deletion", QString("Delete the permissions for %1?").arg(item->text(0)), "Delete"))
            client.call("DELETE", QString("/channels/%1/permissions/%2").arg(channel).arg(idIn(item)));
    });
    connect(keep, &QPushButton::clicked, this, [this] {
        if (const auto *item = rules->currentItem())
            client.call("PUT", QString("/channels/%1/permissions/%2").arg(channel).arg(idIn(item)),
                        QJsonObject{{"id", QString::number(idIn(item))}, {"type", item->data(0, Qt::UserRole + 1).toInt()}, {"allow", QString::number(ruleRights->allow())}, {"deny", QString::number(ruleRights->deny())}});
    });
    for (auto *button : {add, gone, keep})
        button->setEnabled(may(Perm::ManageRoles));
    return tab;
}

void ServerSettings::fillChannels()
{
    const auto &store = client.store;
    const Id wanted = channel;
    channels->blockSignals(true);
    channels->clear();
    QTreeWidgetItem *chosen = nullptr;
    const auto add = [&](auto *parent, Id id) {
        const auto place = store.channels[id];
        auto *item = new QTreeWidgetItem(parent, {place.type == 4 ? place.name : store.title(id)});
        item->setIcon(0, icon(place.type == 4 ? "folder" : "hashtag"));
        item->setData(0, Qt::UserRole, id);
        if (id == wanted || (!chosen && !wanted && place.isText()))
            chosen = item;
        return item;
    };
    const auto inside = [&](Id category) {
        QList<Id> out;
        for (const auto &place : store.channels) {
            const Id parent = store.channels.contains(place.parent) ? place.parent : 0;
            if (place.guild == guild && !place.isThread() && place.isText() && parent == category && store.can(place.id, Perm::View))
                out << place.id;
        }
        std::sort(out.begin(), out.end(), [&](Id a, Id b) {
            const auto x = store.channels[a], y = store.channels[b];
            return std::pair(x.position, x.id) < std::pair(y.position, y.id);
        });
        return out;
    };
    for (Id id : inside(0))
        add(channels, id);
    for (Id category : store.categories(guild)) {
        auto *head = add(channels, category);
        for (Id id : inside(category))
            add(head, id);
    }
    channels->expandAll();
    channels->blockSignals(false);
    if (chosen)
        channels->setCurrentItem(chosen);
    channel = idIn(chosen);
    showChannel();
}

void ServerSettings::showChannel()
{
    const auto place = client.store.channels.value(channel);
    const bool change = place.id && client.store.can(channel, Perm::ManageChannels);
    channelName->setText(place.name);
    topic->setPlainText(place.topic);
    nsfw->setChecked(place.nsfw);
    channelName->setEnabled(change);
    topic->setEnabled(change && place.type != 4);
    nsfw->setEnabled(change && place.type != 4);
    resetChannelButton->setEnabled(false);
    applyChannelButton->setEnabled(false);
    deleteChannelButton->setEnabled(change);
    rules->clear();
    const auto server = client.store.guilds.value(guild);
    for (const auto &rule : place.overwrites) {
        QString name = client.store.name(guild, rule.id);
        for (const auto &role : server.roles)
            if (role.id == rule.id)
                name = role.name;
        auto *item = new QTreeWidgetItem(rules, {name});
        item->setData(0, Qt::UserRole, rule.id);
        item->setData(0, Qt::UserRole + 1, rule.type);
    }
    rules->setCurrentItem(rules->topLevelItem(0));
    showRule();
}

void ServerSettings::showRule()
{
    const Id id = idIn(rules->currentItem());
    ruleRights->set(0, 0);
    for (const auto &rule : client.store.channels.value(channel).overwrites)
        if (rule.id == id)
            ruleRights->set(rule.allow, rule.deny);
    ruleRights->setEnabled(id && may(Perm::ManageRoles));
}

void ServerSettings::applyChannel()
{
    const auto place = client.store.channels.value(channel);
    QJsonObject body{{"name", channelName->text().trimmed()}};
    if (place.type != 4)
        body["nsfw"] = nsfw->isChecked();
    if (place.type != 4)
        body["topic"] = topic->toPlainText();
    client.call("PATCH", QString("/channels/%1").arg(channel), body);
    applyChannelButton->setEnabled(false);
    resetChannelButton->setEnabled(false);
}

QWidget *ServerSettings::rolesTab()
{
    auto *tab = new QWidget;
    auto *column = new QVBoxLayout(tab);
    auto *split = new QSplitter;
    roles = new QTreeWidget;
    roles->setHeaderHidden(true);
    roles->setRootIsDecorated(false);
    split->addWidget(roles);
    auto *side = new QWidget;
    auto *form = new QVBoxLayout(side);
    form->setContentsMargins(4, 0, 0, 0);
    auto *row = new QHBoxLayout;
    roleName = new QLineEdit;
    row->addWidget(roleName);
    colorButton = press({}, "Color", row);
    form->addLayout(row);
    hoist = new QCheckBox("Display role members separately");
    mentionable = new QCheckBox("Allow anyone to @mention this role");
    form->addWidget(hoist);
    form->addWidget(mentionable);
    roleRights = new RightsTable(false);
    form->addWidget(roleRights);
    split->addWidget(side);
    split->setSizes({230, 390});
    column->addWidget(split);
    auto *bottom = new QHBoxLayout;
    auto *create = press("plus", "Create Role", bottom);
    create->setEnabled(may(Perm::ManageRoles));
    deleteRoleButton = press("times", "Delete Role", bottom);
    bottom->addStretch();
    resetRoleButton = press("undo", "Reset Changes", bottom);
    applyRoleButton = press("share-square", "Apply", bottom);
    column->addLayout(bottom);
    const auto touched = [this] {
        applyRoleButton->setEnabled(true);
        resetRoleButton->setEnabled(true);
    };
    connect(roleName, &QLineEdit::textEdited, this, touched);
    connect(hoist, &QCheckBox::clicked, this, touched);
    connect(mentionable, &QCheckBox::clicked, this, touched);
    connect(roleRights, &RightsTable::edited, this, touched);
    connect(colorButton, &QPushButton::clicked, this, [this, touched] {
        const auto color = QColorDialog::getColor(QColor(QRgb(roleColor)), this, "Role Color");
        if (!color.isValid())
            return;
        roleColor = int(color.rgb() & 0xffffff);
        colorButton->setText(color.name());
        touched();
    });
    connect(roles, &QTreeWidget::currentItemChanged, this, &ServerSettings::showRole);
    connect(resetRoleButton, &QPushButton::clicked, this, &ServerSettings::showRole);
    connect(applyRoleButton, &QPushButton::clicked, this, &ServerSettings::applyRole);
    connect(create, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const auto name = QInputDialog::getText(this, "Create Role", "Role name", QLineEdit::Normal, {}, &ok).trimmed();
        if (ok && !name.isEmpty())
            client.call("POST", path("/roles"), QJsonObject{{"name", name}, {"permissions", "0"}});
    });
    connect(deleteRoleButton, &QPushButton::clicked, this, [this] {
        if (const auto *item = roles->currentItem(); item && desk.confirm("Delete Role", QString("Delete %1? This can't be undone.").arg(item->text(0)), "Delete"))
            client.call("DELETE", path(QString("/roles/%1").arg(idIn(item))));
    });
    return tab;
}

void ServerSettings::fillRoles()
{
    const Id wanted = idIn(roles->currentItem());
    roles->blockSignals(true);
    roles->clear();
    auto all = client.store.guilds.value(guild).roles;
    std::sort(all.begin(), all.end(), [](const Role &a, const Role &b) { return std::pair(-a.position, a.id) < std::pair(-b.position, b.id); });
    for (const auto &role : all) {
        auto *item = new QTreeWidgetItem(roles, {role.name});
        item->setData(0, Qt::UserRole, role.id);
        if (role.color)
            item->setForeground(0, readable(role.color));
        if (role.id == wanted)
            roles->setCurrentItem(item);
    }
    if (!roles->currentItem())
        roles->setCurrentItem(roles->topLevelItem(0));
    roles->blockSignals(false);
    showRole();
}

void ServerSettings::showRole()
{
    Role shown;
    for (const auto &role : client.store.guilds.value(guild).roles)
        if (role.id == idIn(roles->currentItem()))
            shown = role;
    const bool change = shown.id && may(Perm::ManageRoles), everyone = shown.id == guild;
    roleName->setText(shown.name);
    roleColor = shown.color;
    colorButton->setText(shown.color ? QColor(QRgb(shown.color)).name() : QString("Color"));
    hoist->setChecked(shown.hoist);
    mentionable->setChecked(shown.mentionable);
    roleRights->set(shown.permissions);
    for (QWidget *widget : std::initializer_list<QWidget *>{roleName, colorButton, hoist, mentionable, deleteRoleButton})
        widget->setEnabled(change && !everyone);
    roleRights->setEnabled(change);
    applyRoleButton->setEnabled(false);
    resetRoleButton->setEnabled(false);
}

void ServerSettings::applyRole()
{
    const Id id = idIn(roles->currentItem());
    if (!id)
        return;
    QJsonObject body{{"permissions", QString::number(roleRights->allow())}};
    if (id != guild) {
        body["name"] = roleName->text().trimmed();
        body["color"] = roleColor;
        body["hoist"] = hoist->isChecked();
        body["mentionable"] = mentionable->isChecked();
    }
    client.call("PATCH", path(QString("/roles/%1").arg(id)), body);
    applyRoleButton->setEnabled(false);
    resetRoleButton->setEnabled(false);
}

QWidget *ServerSettings::membersTab()
{
    auto *tab = new QWidget;
    auto *column = new QVBoxLayout(tab);
    memberSearch = new QLineEdit;
    memberSearch->setPlaceholderText("Search");
    column->addWidget(memberSearch);
    members = table({"Name", "Tag", "Roles"});
    members->setContextMenuPolicy(Qt::CustomContextMenu);
    members->setColumnWidth(0, 170);
    members->setColumnWidth(1, 150);
    column->addWidget(members);
    connect(memberSearch, &QLineEdit::textChanged, this, &ServerSettings::fillMembers);
    connect(members, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &at) {
        if (const Id id = idIn(members->itemAt(at)))
            desk.userMenu(id, guild, 0, members->viewport()->mapToGlobal(at));
    });
    return tab;
}

void ServerSettings::fillMembers()
{
    members->clear();
    const auto words = memberSearch->text().trimmed();
    const auto all = client.store.guilds.value(guild).roles;
    for (auto member = client.store.members.begin(); member != client.store.members.end(); ++member) {
        if (member.key().first != guild)
            continue;
        const Id id = member.key().second;
        const auto name = client.store.name(guild, id), tag = client.store.users.value(id).tag();
        if (!words.isEmpty() && !name.contains(words, Qt::CaseInsensitive) && !tag.contains(words, Qt::CaseInsensitive))
            continue;
        QStringList held;
        for (const auto &role : all)
            if (member->roles.contains(role.id))
                held << role.name;
        auto *item = new QTreeWidgetItem(members, {name, tag, held.join(", ")});
        item->setData(0, Qt::UserRole, id);
    }
    members->sortItems(0, Qt::AscendingOrder);
}

QWidget *ServerSettings::invitesTab()
{
    auto *tab = new QWidget;
    auto *column = new QVBoxLayout(tab);
    invites = table({"Code", "Created by", "Channel", "Uses", "Expires"});
    column->addWidget(invites);
    auto *bottom = new QHBoxLayout;
    auto *revoke = press("times", "Revoke", bottom);
    bottom->addStretch();
    column->addLayout(bottom);
    connect(revoke, &QPushButton::clicked, this, [this] {
        auto *item = invites->currentItem();
        if (!item || !desk.confirm("Revoke", QString("Revoke the invite %1?").arg(item->text(0)), "Revoke"))
            return;
        client.call("DELETE", "/invites/" + item->text(0), {}, [tree = QPointer(invites), code = item->text(0)](const QJsonValue &) {
            if (tree)
                qDeleteAll(tree->findItems(code, Qt::MatchExactly));
        });
    });
    return tab;
}

QWidget *ServerSettings::bansTab()
{
    auto *tab = new QWidget;
    auto *column = new QVBoxLayout(tab);
    bans = table({"User", "Reason"});
    bans->setColumnWidth(0, 200);
    column->addWidget(bans);
    auto *bottom = new QHBoxLayout;
    auto *undo = press({}, "Unban", bottom);
    bottom->addStretch();
    column->addLayout(bottom);
    connect(undo, &QPushButton::clicked, this, [this] {
        auto *item = bans->currentItem();
        if (!idIn(item) || !desk.confirm("Unban", QString("Unban %1?").arg(item->text(0)), "Unban"))
            return;
        client.call("DELETE", path(QString("/bans/%1").arg(idIn(item))), {}, [tree = QPointer(bans), name = item->text(0)](const QJsonValue &) {
            if (tree)
                qDeleteAll(tree->findItems(name, Qt::MatchExactly));
        });
    });
    return tab;
}

QWidget *ServerSettings::emojiTab()
{
    auto *tab = new QWidget;
    auto *column = new QVBoxLayout(tab);
    emojis = table({"Name", "Added by"});
    emojis->setIconSize(QSize(24, 24));
    emojis->setColumnWidth(0, 300);
    column->addWidget(emojis);
    auto *bottom = new QHBoxLayout;
    auto *add = press("plus", "Add Emoji", bottom), *rename = press("edit", "Rename", bottom), *gone = press("times", "Delete", bottom);
    bottom->addStretch();
    column->addLayout(bottom);
    for (auto *button : {add, rename, gone})
        button->setEnabled(may(1ull << 30));
    connect(add, &QPushButton::clicked, this, [this] {
        const auto file = QFileDialog::getOpenFileName(this, "Choose Emoji Image", {}, "Images (*.png *.gif *.jpg *.jpeg *.webp)");
        QFile image(file);
        if (file.isEmpty() || !image.open(QIODevice::ReadOnly))
            return;
        if (image.size() > 256 << 10) {
            emit client.notice("Emoji images can be at most 256 KB.");
            return;
        }
        bool ok = false;
        const auto name = QInputDialog::getText(this, "Add Emoji", "Name", QLineEdit::Normal, QFileInfo(file).baseName(), &ok).trimmed();
        const auto kind = QFileInfo(file).suffix().toLower().replace("jpg", "jpeg");
        if (ok && !name.isEmpty())
            client.call("POST", path("/emojis"), QJsonObject{{"name", name}, {"image", "data:image/" + kind + ";base64," + QString::fromLatin1(image.readAll().toBase64())}}, [tree = QPointer(emojis), name](const QJsonValue &) {
                if (tree)
                    new QTreeWidgetItem(tree, {name});
            });
    });
    connect(rename, &QPushButton::clicked, this, [this] {
        auto *item = emojis->currentItem();
        bool ok = false;
        const auto name = idIn(item) ? QInputDialog::getText(this, "Rename", "Name", QLineEdit::Normal, item->text(0), &ok).trimmed() : QString();
        if (!ok || name.isEmpty())
            return;
        item->setText(0, name);
        client.call("PATCH", path(QString("/emojis/%1").arg(idIn(item))), QJsonObject{{"name", name}});
    });
    connect(gone, &QPushButton::clicked, this, [this] {
        auto *item = emojis->currentItem();
        if (!idIn(item) || !desk.confirm("Delete", QString("Delete the emoji %1? This can't be undone.").arg(item->text(0)), "Delete"))
            return;
        client.call("DELETE", path(QString("/emojis/%1").arg(idIn(item))));
        delete item;
    });
    return tab;
}

QWidget *ServerSettings::auditTab()
{
    audit = table({"Time", "User", "Action", "Target", "Reason"});
    audit->setColumnWidth(0, 130);
    audit->setColumnWidth(2, 150);
    return audit;
}
