#pragma once

#include <QObject>
#include <memory>

class ExtensionPackage final : public QObject {
    Q_OBJECT
public:
    enum class Kind { Player, Codex, Ssh };
    explicit ExtensionPackage(Kind kind, QObject *parent);
    ~ExtensionPackage() override;

    static QString directory(Kind kind);
    static QString codexExecutable();
    bool ready() const;
    bool busy() const;
    QString message() const;
    void start();
    void cancel();

signals:
    void changed();

private:
    struct Download;
    const Kind kind;
    const std::unique_ptr<Download> download;
};
