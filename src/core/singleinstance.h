#pragma once
#include <QObject>
#include <QStringList>
#include <memory>

class QLocalServer;
class QLockFile;

struct LaunchCommand {
    QString action; // "show", "add", "quick-print", "settings", "about"
    QStringList files;
};

class SingleInstance final : public QObject {
    Q_OBJECT
public:
    explicit SingleInstance(QObject *parent = nullptr);
    ~SingleInstance() override;

    // Parse CLI arguments and normalize file paths / file:// URIs to absolute local paths.
    static LaunchCommand parseArguments(const QStringList &args);

    // Attempt to become the primary instance.
    // Returns true if this process is now the primary instance listening for IPC.
    // Returns false if another primary instance is already running.
    bool startPrimary();

    // Forward a command to the already-running primary instance.
    // Returns true if delivered and acknowledged.
    bool sendToPrimary(const LaunchCommand &cmd, int timeoutMs = 2000) const;

signals:
    void commandReceived(const LaunchCommand &cmd);

private:
    QString serverName() const;
    QString lockFilePath() const;
    void handleConnection();

    std::unique_ptr<QLockFile> lockFile;
    QLocalServer *server = nullptr;
};
