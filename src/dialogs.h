#pragma once

#include <QDialog>

#include <functional>

class Preferences : public QDialog {
    Q_OBJECT

public:
    explicit Preferences(QWidget *parent);

signals:
    void testWanted();

private:
    void apply();
    QList<std::function<void()>> savers;
};
