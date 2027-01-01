#pragma once

#include <QDialog>

#include "client.h"

class Preferences : public QDialog {
    Q_OBJECT

public:
    Preferences(Client &client, QWidget *parent);

signals:
    void testWanted();

private:
    void apply();
    QList<std::function<void()>> savers;
    Client &client;
};
